/*
  PULSERA DE GESTOS - TP Final IoT

  INDICE
  1. Librerias
  2. Configuracion general
  3. Conexion a internet
  4. Conexion MQTT y estado
  5. Configuracion del sensor
  6. Confirmacion del gesto
  7. Deteccion de gestos
  8. Envio de gestos
  9. Manejo de fallas
  10. Inicio
  11. Funcionamiento continuo
*/

// 1. LIBRERIAS
// Cargo las librerias del sensor, del WiFi y de MQTT.
#include <Wire.h>
#include <Adafruit_MPU6050.h>
#include <Adafruit_Sensor.h>
#include <WiFi.h>
#include <PubSubClient.h>

// 2. CONFIGURACION GENERAL
// Defino pines, datos de la red, topicos MQTT, umbrales de los gestos,
// tiempos y las variables que uso en todo el programa.
const int PIN_LED_FALLA = 26;
const int PIN_BUZZER    = 25;

const char* WIFI_SSID   = "Wokwi-GUEST";
const char* WIFI_PASS   = "";
const char* MQTT_BROKER = "broker.hivemq.com";
const int   MQTT_PUERTO = 1883;

const char* TOPIC_GESTO  = "santiago-hud/pulsera/gesto";
const char* TOPIC_ESTADO = "santiago-hud/pulsera/estado";

const float UMBRAL_LATERAL = 1.0;
const float UMBRAL_TOQUE   = 1.8;
const float UMBRAL_GIRO    = 150.0;

const unsigned long PERIODO_LECTURA_MS  = 20;
const unsigned long REINTENTO_SENSOR_MS = 2000;
const unsigned long REINTENTO_MQTT_MS   = 5000;
const unsigned long PERIODO_ESTADO_MS   = 5000;

enum Gesto { NINGUNO, IZQUIERDA, DERECHA, GIRO, TOQUE };

Adafruit_MPU6050 mpu;
WiFiClient wifiClient;
PubSubClient mqtt(wifiClient);

bool sensorOk = false;
Gesto gestoActivo = NINGUNO;
unsigned long ultimaLectura = 0;
unsigned long ultimoReintento = 0;
unsigned long ultimoIntentoMqtt = 0;
unsigned long ultimoEstado = 0;
char idCliente[32];

// 3. CONEXION A INTERNET
// Conecto la pulsera al WiFi del simulador, esperando como maximo 10 segundos.
void conectarWiFi() {
  Serial.print("Conectando a WiFi");
  WiFi.begin(WIFI_SSID, WIFI_PASS, 6);
  unsigned long inicio = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - inicio < 10000) {
    delay(250);
    Serial.print(".");
  }
  if (WiFi.status() == WL_CONNECTED) {
    Serial.print(" [OK] IP: ");
    Serial.println(WiFi.localIP());
  } else {
    Serial.println(" [FALLA] sin WiFi, se reintenta automáticamente");
  }
}

// 4. CONEXION MQTT Y ESTADO
// Me conecto al broker, dejo el ultimo deseo (LWT) y cada 5 segundos
// publico el estado de la pulsera. Si se cae la conexion, reintento.
void publicarEstado() {
  if (!mqtt.connected()) return;
  char msg[96];
  snprintf(msg, sizeof(msg),
           "{\"estado\":\"conectada\",\"sensor\":\"%s\",\"uptime\":%lu}",
           sensorOk ? "ok" : "falla", millis() / 1000);
  mqtt.publish(TOPIC_ESTADO, msg, true);
}

bool conectarMqtt() {
  Serial.print("Conectando a MQTT... ");

  bool ok = mqtt.connect(idCliente,
                         TOPIC_ESTADO, 1, true,
                         "{\"estado\":\"desconectada\"}");
  if (ok) {
    Serial.println("[OK]");
    publicarEstado();
  } else {
    Serial.print("[FALLA] código ");
    Serial.println(mqtt.state());
  }
  return ok;
}

void mantenerRed(unsigned long ahora) {
  if (WiFi.status() != WL_CONNECTED) return;

  if (!mqtt.connected()) {
    if (ahora - ultimoIntentoMqtt >= REINTENTO_MQTT_MS) {
      ultimoIntentoMqtt = ahora;
      conectarMqtt();
    }
    return;
  }

  mqtt.loop();

  if (ahora - ultimoEstado >= PERIODO_ESTADO_MS) {
    ultimoEstado = ahora;
    publicarEstado();
  }
}

// 5. CONFIGURACION DEL SENSOR
// Inicio el MPU6050 y le configuro el rango del acelerometro y del giroscopio.
bool iniciarSensor() {
  if (!mpu.begin()) return false;
  mpu.setAccelerometerRange(MPU6050_RANGE_4_G);
  mpu.setGyroRange(MPU6050_RANGE_500_DEG);
  return true;
}

// 6. CONFIRMACION DEL GESTO
// Hago sonar el buzzer (en el fisico seria la vibracion) para confirmar un gesto.
void vibrar() {
  tone(PIN_BUZZER, 1200, 80);
}

// 7. DETECCION DE GESTOS
// Convierto las lecturas en gestos con umbrales e histeresis, asi un
// gesto no se repite y se pueden encadenar gestos opuestos.
const char* nombreGesto(Gesto g) {
  switch (g) {
    case IZQUIERDA: return "IZQUIERDA";
    case DERECHA:   return "DERECHA";
    case GIRO:      return "GIRO";
    case TOQUE:     return "TOQUE";
    default:        return "NINGUNO";
  }
}

Gesto detectarGesto(float ax, float az, float gz) {
  if (gestoActivo != NINGUNO) {
    bool termino = false;
    switch (gestoActivo) {
      case DERECHA:   termino = ax < UMBRAL_LATERAL * 0.5;  break;
      case IZQUIERDA: termino = ax > -UMBRAL_LATERAL * 0.5; break;
      case GIRO:      termino = fabs(gz) < UMBRAL_GIRO * 0.5; break;
      case TOQUE:     termino = az < 1.0 + (UMBRAL_TOQUE - 1.0) * 0.5; break;
      default:        termino = true; break;
    }
    if (!termino) return NINGUNO;
    gestoActivo = NINGUNO;
  }

  Gesto g = NINGUNO;
  if (ax > UMBRAL_LATERAL)          g = DERECHA;
  else if (ax < -UMBRAL_LATERAL)    g = IZQUIERDA;
  else if (fabs(gz) > UMBRAL_GIRO)  g = GIRO;
  else if (az > UMBRAL_TOQUE)       g = TOQUE;

  gestoActivo = g;
  return g;
}

// 8. ENVIO DE GESTOS
// Mando el gesto detectado por MQTT en formato JSON.
void publicarGesto(Gesto g) {
  if (!mqtt.connected()) {
    Serial.println("[AVISO] Gesto no enviado: sin conexión MQTT");
    return;
  }
  char msg[48];
  snprintf(msg, sizeof(msg), "{\"gesto\":\"%s\"}", nombreGesto(g));
  mqtt.publish(TOPIC_GESTO, msg);
}

// 9. MANEJO DE FALLAS
// Si el sensor da lecturas invalidas, prendo el LED rojo y aviso por MQTT.
void marcarFalla(const char* motivo) {
  if (sensorOk) {
    Serial.print("[FALLA] ");
    Serial.println(motivo);
    sensorOk = false;
    publicarEstado();
  }
  digitalWrite(PIN_LED_FALLA, HIGH);
}

// 10. INICIO
// Al encender configuro los pines, inicio el sensor y me conecto al WiFi y a MQTT.
void setup() {
  Serial.begin(115200);
  pinMode(PIN_LED_FALLA, OUTPUT);
  pinMode(PIN_BUZZER, OUTPUT);
  Serial.println("Pulsera de gestos - Version final");

  snprintf(idCliente, sizeof(idCliente), "pulsera-%04lx", (unsigned long)random(0xFFFF));

  sensorOk = iniciarSensor();
  if (sensorOk) {
    Serial.println("[OK] MPU6050 encontrado");
    digitalWrite(PIN_LED_FALLA, LOW);
  } else {
    Serial.println("[FALLA] MPU6050 no responde. Reintentando...");
    digitalWrite(PIN_LED_FALLA, HIGH);
  }

  conectarWiFi();
  mqtt.setServer(MQTT_BROKER, MQTT_PUERTO);
  conectarMqtt();
}

// 11. FUNCIONAMIENTO CONTINUO
// Atiendo la red, reintento el sensor si falla, leo 50 veces por segundo
// y si detecto un gesto lo confirmo y lo envio.
void loop() {
  unsigned long ahora = millis();

  mantenerRed(ahora);

  if (!sensorOk) {
    if (ahora - ultimoReintento >= REINTENTO_SENSOR_MS) {
      ultimoReintento = ahora;
      if (iniciarSensor()) {
        sensorOk = true;
        digitalWrite(PIN_LED_FALLA, LOW);
        Serial.println("[OK] Sensor recuperado");
        publicarEstado();
      } else {
        digitalWrite(PIN_LED_FALLA, !digitalRead(PIN_LED_FALLA));
      }
    }
    return;
  }

  if (ahora - ultimaLectura < PERIODO_LECTURA_MS) return;
  ultimaLectura = ahora;

  sensors_event_t acel, giro, temp;
  mpu.getEvent(&acel, &giro, &temp);

  float ax = acel.acceleration.x / 9.81;
  float az = acel.acceleration.z / 9.81;
  float gz = giro.gyro.z * 57.2958;
  if (isnan(ax) || isnan(az) || isnan(gz)) {
    marcarFalla("Lectura inválida (NaN) del MPU6050");
    return;
  }

  Gesto g = detectarGesto(ax, az, gz);
  if (g != NINGUNO) {
    vibrar();
    Serial.print("Gesto detectado: ");
    Serial.println(nombreGesto(g));
    publicarGesto(g);
  }
}
