/*
  LENTES HUD - TP Final IoT

  INDICE
  1. Librerias
  2. Configuracion general
  3. Textos y gestos
  4. Configuracion de la pantalla
  5. Navegacion entre apps
  6. Notificaciones
  7. Recepcion de mensajes
  8. Conexion a internet y MQTT
  9. Botones de respaldo
  10. Dibujo de las pantallas
  11. Inicio
  12. Funcionamiento continuo
*/

// 1. LIBRERIAS
// Cargo las librerias de la pantalla, del WiFi, de MQTT, de JSON y de la hora.
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <WiFi.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <time.h>

// 2. CONFIGURACION GENERAL
// Defino la pantalla, pines, red, topicos MQTT, tiempos, las apps,
// las notificaciones, los botones y el estado del sistema.
const int ANCHO = 128;
const int ALTO = 64;
const uint8_t DIRECCION_OLED = 0x3C;
Adafruit_SSD1306 pantalla(ANCHO, ALTO, &Wire, -1);

const int PIN_LED_FALLA  = 26;
const int PIN_BTN_IZQ    = 13;
const int PIN_BTN_DER    = 12;
const int PIN_BTN_OK     = 14;
const int PIN_BTN_VOLVER = 27;

const char* WIFI_SSID   = "Wokwi-GUEST";
const char* WIFI_PASS   = "";
const char* MQTT_BROKER = "broker.hivemq.com";
const int   MQTT_PUERTO = 1883;

const char* TOPIC_PULSERA_GESTO  = "santiago-hud/pulsera/gesto";
const char* TOPIC_PULSERA_ESTADO = "santiago-hud/pulsera/estado";
const char* TOPIC_NOTIF          = "santiago-hud/lentes/notif";
const char* TOPIC_CLIMA          = "santiago-hud/lentes/clima";
const char* TOPIC_PANTALLA       = "santiago-hud/lentes/pantalla";
const char* TOPIC_LENTES_ESTADO  = "santiago-hud/lentes/estado";

const char* ZONA_HORARIA = "AEST-10";

const unsigned long ANTIRREBOTE_MS    = 30;
const unsigned long REINTENTO_OLED_MS = 2000;
const unsigned long REINTENTO_MQTT_MS = 5000;
const unsigned long REFRESCO_RELOJ_MS = 1000;
const unsigned long DURACION_AVISO_MS = 3000;

enum Gesto { NINGUNO, IZQUIERDA, DERECHA, GIRO, TOQUE };
enum App { RELOJ, MENSAJES, CLIMA, ESTADO, CANT_APPS };
const char* NOMBRES_APPS[CANT_APPS] = { "RELOJ", "MENSAJES", "CLIMA", "ESTADO" };

struct Notificacion {
  char app[16];
  char de[20];
  char texto[64];
};
const int MAX_NOTIFS = 5;
Notificacion notifs[MAX_NOTIFS];
int cantNotifs = 0;

struct Boton {
  int pin;
  Gesto gesto;
  bool estadoEstable;
  bool ultimaLectura;
  unsigned long ultimoCambio;
};
Boton botones[] = {
  { PIN_BTN_IZQ,    IZQUIERDA, HIGH, HIGH, 0 },
  { PIN_BTN_DER,    DERECHA,   HIGH, HIGH, 0 },
  { PIN_BTN_OK,     GIRO,      HIGH, HIGH, 0 },
  { PIN_BTN_VOLVER, TOQUE,     HIGH, HIGH, 0 }
};

int appActual = RELOJ;
bool enDetalle = false;
int notifActual = 0;
bool pantallaApagada = false;
bool pantallaOk = false;
bool redibujar = true;
unsigned long ultimoDibujo = 0;
unsigned long ultimoReintento = 0;
unsigned long ultimoIntentoMqtt = 0;

bool avisoActivo = false;
unsigned long avisoHasta = 0;
char textoAviso[24] = "";

bool hayDatosPulsera = false;
bool pulseraConectada = false;
bool sensorPulseraOk = false;

bool hayClima = false;
int climaTemp = 0;
char climaDesc[20] = "";
char climaUv[10] = "";

WiFiClient wifiClient;
PubSubClient mqtt(wifiClient);
char idCliente[32];

// 3. TEXTOS Y GESTOS
// Saco las tildes que la pantalla no puede dibujar y convierto
// los gestos de texto a valores que entiende el programa.
void limpiarTexto(const char* entrada, char* salida, size_t tam) {
  size_t j = 0;
  for (size_t i = 0; entrada[i] != '\0' && j < tam - 1; i++) {
    unsigned char c = entrada[i];
    if (c == 0xC3 && entrada[i + 1] != '\0') {
      unsigned char d = entrada[++i];
      char r = '?';
      switch (d) {
        case 0xA1: r = 'a'; break;  case 0x81: r = 'A'; break;
        case 0xA9: r = 'e'; break;  case 0x89: r = 'E'; break;
        case 0xAD: r = 'i'; break;  case 0x8D: r = 'I'; break;
        case 0xB3: r = 'o'; break;  case 0x93: r = 'O'; break;
        case 0xBA: r = 'u'; break;  case 0x9A: r = 'U'; break;
        case 0xBC: r = 'u'; break;
        case 0xB1: r = 'n'; break;  case 0x91: r = 'N'; break;
      }
      salida[j++] = r;
    } else if (c == 0xC2 && entrada[i + 1] != '\0') {
      i++;
    } else if (c < 0x80) {
      salida[j++] = c;
    }
  }
  salida[j] = '\0';
}

const char* nombreGesto(Gesto g) {
  switch (g) {
    case IZQUIERDA: return "IZQUIERDA";
    case DERECHA:   return "DERECHA";
    case GIRO:      return "GIRO";
    case TOQUE:     return "TOQUE";
    default:        return "NINGUNO";
  }
}

Gesto gestoDesdeTexto(const char* t) {
  if (strcmp(t, "IZQUIERDA") == 0) return IZQUIERDA;
  if (strcmp(t, "DERECHA") == 0)   return DERECHA;
  if (strcmp(t, "GIRO") == 0)      return GIRO;
  if (strcmp(t, "TOQUE") == 0)     return TOQUE;
  return NINGUNO;
}

// 4. CONFIGURACION DE LA PANTALLA
// Verifico que la pantalla responda en el bus I2C y la inicio.
bool iniciarPantalla() {
  Wire.beginTransmission(DIRECCION_OLED);
  if (Wire.endTransmission() != 0) return false;
  if (!pantalla.begin(SSD1306_SWITCHCAPVCC, DIRECCION_OLED)) return false;
  pantalla.cp437(true);
  pantalla.setTextColor(SSD1306_WHITE);
  return true;
}

// 5. NAVEGACION ENTRE APPS
// Decido que hace cada gesto segun donde estoy (maquina de estados)
// y publico por MQTT lo que muestra la pantalla.
void publicarPantalla() {
  if (!mqtt.connected()) return;
  char msg[128];
  snprintf(msg, sizeof(msg),
           "{\"app\":\"%s\",\"detalle\":%s,\"notif\":%d,\"apagada\":%s}",
           NOMBRES_APPS[appActual],
           enDetalle ? "true" : "false",
           notifActual,
           pantallaApagada ? "true" : "false");
  mqtt.publish(TOPIC_PANTALLA, msg, true);
}

void procesarGesto(Gesto g, const char* origen) {
  Serial.print("[");
  Serial.print(origen);
  Serial.print("] Gesto: ");
  Serial.print(nombreGesto(g));

  if (pantallaApagada) {
    if (g == TOQUE) {
      pantallaApagada = false;
      pantalla.ssd1306_command(SSD1306_DISPLAYON);
      Serial.println(" -> pantalla encendida");
    } else {
      Serial.println(" -> ignorado (pantalla apagada)");
    }
    redibujar = true;
    publicarPantalla();
    return;
  }

  if (enDetalle) {
    switch (g) {
      case DERECHA:   notifActual = (notifActual + 1) % cantNotifs; break;
      case IZQUIERDA: notifActual = (notifActual + cantNotifs - 1) % cantNotifs; break;
      case TOQUE:     enDetalle = false; break;
      default: break;
    }
    Serial.println(enDetalle ? " -> mensaje" : " -> volver a la lista");
    redibujar = true;
    publicarPantalla();
    return;
  }

  switch (g) {
    case DERECHA:   appActual = (appActual + 1) % CANT_APPS; break;
    case IZQUIERDA: appActual = (appActual + CANT_APPS - 1) % CANT_APPS; break;
    case GIRO:
      if (appActual == MENSAJES && cantNotifs > 0) { enDetalle = true; notifActual = 0; }
      break;
    case TOQUE:
      if (appActual == MENSAJES && cantNotifs > 0) {
        enDetalle = true;
        notifActual = 0;
      } else if (appActual != RELOJ) {
        appActual = RELOJ;
      } else {
        pantallaApagada = true;
        pantalla.clearDisplay();
        pantalla.display();
        pantalla.ssd1306_command(SSD1306_DISPLAYOFF);
      }
      break;
    default: break;
  }
  Serial.print(" -> ");
  Serial.println(pantallaApagada ? "pantalla apagada" : NOMBRES_APPS[appActual]);
  redibujar = true;
  publicarPantalla();
}

// 6. NOTIFICACIONES
// Guardo la notificacion nueva primero en la lista y muestro el cartel de aviso.
void agregarNotificacion(const char* app, const char* de, const char* texto) {
  int hasta = (cantNotifs < MAX_NOTIFS) ? cantNotifs : MAX_NOTIFS - 1;
  for (int i = hasta; i > 0; i--) notifs[i] = notifs[i - 1];
  if (cantNotifs < MAX_NOTIFS) cantNotifs++;

  limpiarTexto(app,   notifs[0].app,   sizeof(notifs[0].app));
  limpiarTexto(de,    notifs[0].de,    sizeof(notifs[0].de));
  limpiarTexto(texto, notifs[0].texto, sizeof(notifs[0].texto));

  if (enDetalle && notifActual < cantNotifs - 1) notifActual++;

  snprintf(textoAviso, sizeof(textoAviso), "NUEVO: %s", notifs[0].app);
  avisoActivo = true;
  avisoHasta = millis() + DURACION_AVISO_MS;
  if (pantallaApagada) {
    pantallaApagada = false;
    pantalla.ssd1306_command(SSD1306_DISPLAYON);
  }
  redibujar = true;
}

// 7. RECEPCION DE MENSAJES
// Leo cada mensaje MQTT que llega (gestos, estado de la pulsera,
// notificaciones y clima) y descarto los que vienen mal formados.
void alRecibirMensaje(char* topico, byte* datos, unsigned int largo) {
  JsonDocument doc;
  DeserializationError error = deserializeJson(doc, datos, largo);

  if (error) {
    Serial.print("[AVISO] Mensaje inválido en ");
    Serial.print(topico);
    Serial.print(": ");
    Serial.println(error.c_str());
    return;
  }

  if (strcmp(topico, TOPIC_PULSERA_GESTO) == 0) {
    Gesto g = gestoDesdeTexto(doc["gesto"] | "");
    if (g != NINGUNO) procesarGesto(g, "pulsera");

  } else if (strcmp(topico, TOPIC_PULSERA_ESTADO) == 0) {
    hayDatosPulsera = true;
    pulseraConectada = strcmp(doc["estado"] | "", "conectada") == 0;
    sensorPulseraOk  = strcmp(doc["sensor"] | "", "ok") == 0;
    Serial.print("[pulsera] estado: ");
    Serial.print(pulseraConectada ? "conectada" : "desconectada");
    Serial.print(", sensor: ");
    Serial.println(sensorPulseraOk ? "ok" : "falla");
    redibujar = true;

  } else if (strcmp(topico, TOPIC_NOTIF) == 0) {
    agregarNotificacion(doc["app"] | "MENSAJE", doc["de"] | "?", doc["texto"] | "");
    Serial.print("[notif] de ");
    Serial.println(notifs[0].de);
    publicarPantalla();

  } else if (strcmp(topico, TOPIC_CLIMA) == 0) {
    hayClima = true;
    climaTemp = doc["temp"] | 0;
    limpiarTexto(doc["desc"] | "", climaDesc, sizeof(climaDesc));
    limpiarTexto(doc["uv"] | "", climaUv, sizeof(climaUv));
    Serial.print("[clima] ");
    Serial.print(climaTemp);
    Serial.println(" C");
    redibujar = true;
  }
}

// 8. CONEXION A INTERNET Y MQTT
// Me conecto al WiFi, pido la hora real, me conecto al broker,
// me suscribo a los topicos y reintento si se cae la conexion.
void conectarWiFi() {
  Serial.print("Conectando a WiFi");
  WiFi.begin(WIFI_SSID, WIFI_PASS, 6);
  unsigned long inicio = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - inicio < 10000) {
    delay(250);
    Serial.print(".");
  }
  if (WiFi.status() == WL_CONNECTED) {
    Serial.println(" [OK]");
    configTzTime(ZONA_HORARIA, "pool.ntp.org");
  } else {
    Serial.println(" [FALLA] sin WiFi, se reintenta automáticamente");
  }
}

bool conectarMqtt() {
  Serial.print("Conectando a MQTT... ");
  bool ok = mqtt.connect(idCliente,
                         TOPIC_LENTES_ESTADO, 1, true,
                         "{\"estado\":\"desconectados\"}");
  if (ok) {
    Serial.println("[OK]");
    mqtt.publish(TOPIC_LENTES_ESTADO, "{\"estado\":\"conectados\"}", true);
    mqtt.subscribe(TOPIC_PULSERA_GESTO);
    mqtt.subscribe(TOPIC_PULSERA_ESTADO);
    mqtt.subscribe(TOPIC_NOTIF);
    mqtt.subscribe(TOPIC_CLIMA);
    publicarPantalla();
  } else {
    Serial.print("[FALLA] código ");
    Serial.println(mqtt.state());
  }
  redibujar = true;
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
}

// 9. BOTONES DE RESPALDO
// Leo los 4 botones con antirrebote; sirven si falla la pulsera.
Gesto leerBotones() {
  unsigned long ahora = millis();
  for (int i = 0; i < 4; i++) {
    Boton &b = botones[i];
    bool lectura = digitalRead(b.pin);
    if (lectura != b.ultimaLectura) {
      b.ultimaLectura = lectura;
      b.ultimoCambio = ahora;
    }
    if (ahora - b.ultimoCambio > ANTIRREBOTE_MS && lectura != b.estadoEstable) {
      b.estadoEstable = lectura;
      if (lectura == LOW) return b.gesto;
    }
  }
  return NINGUNO;
}

// 10. DIBUJO DE LAS PANTALLAS
// Dibujo cada app (reloj, mensajes, clima, estado), la barra de
// navegacion y el cartel de aviso.
void dibujarBarra() {
  pantalla.drawFastHLine(0, 53, ANCHO, SSD1306_WHITE);
  pantalla.setTextSize(1);
  pantalla.setCursor(0, 56);
  pantalla.print("<");
  pantalla.setCursor(ANCHO - 6, 56);
  pantalla.print(">");
  int inicioX = ANCHO / 2 - (CANT_APPS * 10) / 2 + 5;
  for (int i = 0; i < CANT_APPS; i++) {
    int x = inicioX + i * 10;
    if (i == appActual) pantalla.fillCircle(x, 59, 3, SSD1306_WHITE);
    else                pantalla.drawCircle(x, 59, 2, SSD1306_WHITE);
  }
}

void textoCentrado(const char* texto, int y, int tamano) {
  pantalla.setTextSize(tamano);
  int anchoTexto = strlen(texto) * 6 * tamano;
  pantalla.setCursor((ANCHO - anchoTexto) / 2, y);
  pantalla.print(texto);
}

void dibujarReloj() {
  struct tm t;

  if (getLocalTime(&t, 0)) {
    const char* DIAS[] = { "DOM", "LUN", "MAR", "MIE", "JUE", "VIE", "SAB" };
    const char* MESES[] = { "ENE", "FEB", "MAR", "ABR", "MAY", "JUN",
                            "JUL", "AGO", "SEP", "OCT", "NOV", "DIC" };
    char hora[6];
    snprintf(hora, sizeof(hora), "%02d:%02d", t.tm_hour, t.tm_min);
    textoCentrado(hora, 4, 3);
    char fecha[16];
    snprintf(fecha, sizeof(fecha), "%s %d %s", DIAS[t.tm_wday], t.tm_mday, MESES[t.tm_mon]);
    textoCentrado(fecha, 32, 1);
  } else {
    textoCentrado("--:--", 4, 3);
    textoCentrado("sincronizando hora", 32, 1);
  }
  char linea[24];
  snprintf(linea, sizeof(linea), "%d mensajes", cantNotifs);
  textoCentrado(linea, 42, 1);
}

void dibujarMensajes() {
  pantalla.setTextSize(1);
  pantalla.setCursor(0, 0);
  pantalla.print("MENSAJES");
  pantalla.drawFastHLine(0, 10, ANCHO, SSD1306_WHITE);
  if (cantNotifs == 0) {
    textoCentrado("Sin mensajes", 26, 1);
    return;
  }
  for (int i = 0; i < cantNotifs && i < 3; i++) {
    pantalla.setCursor(0, 14 + i * 12);
    pantalla.print(notifs[i].app);
    pantalla.print(": ");
    pantalla.print(notifs[i].de);
  }
}

void dibujarDetalle() {
  Notificacion &n = notifs[notifActual];
  pantalla.setTextSize(1);
  pantalla.setCursor(0, 0);
  pantalla.print(n.app);
  char pos[6];
  snprintf(pos, sizeof(pos), "%d/%d", notifActual + 1, cantNotifs);
  pantalla.setCursor(ANCHO - strlen(pos) * 6, 0);
  pantalla.print(pos);
  pantalla.drawFastHLine(0, 10, ANCHO, SSD1306_WHITE);
  pantalla.setCursor(0, 14);
  pantalla.print(n.de);
  pantalla.print(":");
  pantalla.setTextSize(strlen(n.texto) <= 20 ? 2 : 1);
  pantalla.setCursor(0, 26);
  pantalla.print(n.texto);
}

void dibujarClima() {
  if (!hayClima) {
    textoCentrado("CLIMA", 10, 2);
    textoCentrado("Sin datos todavia", 34, 1);
    return;
  }
  char temp[8];
  snprintf(temp, sizeof(temp), "%d", climaTemp);
  int anchoTemp = (strlen(temp) + 2) * 18;
  pantalla.setTextSize(3);
  pantalla.setCursor((ANCHO - anchoTemp) / 2, 4);
  pantalla.print(temp);
  pantalla.write(248);
  pantalla.print("C");
  textoCentrado(climaDesc, 32, 1);
  char uv[16];
  snprintf(uv, sizeof(uv), "UV %s", climaUv);
  textoCentrado(uv, 42, 1);
}

void dibujarEstado() {
  pantalla.setTextSize(1);
  pantalla.setCursor(0, 0);
  pantalla.print("ESTADO DEL SISTEMA");
  pantalla.drawFastHLine(0, 10, ANCHO, SSD1306_WHITE);

  pantalla.setCursor(0, 14);
  pantalla.print("PULSERA: ");
  if (!hayDatosPulsera)      pantalla.print("sin datos");
  else if (pulseraConectada) pantalla.print("OK");
  else                       pantalla.print("DESCONECTADA");

  pantalla.setCursor(0, 24);
  pantalla.print("SENSOR:  ");
  pantalla.print(!hayDatosPulsera || !pulseraConectada ? "-" : (sensorPulseraOk ? "OK" : "FALLA"));

  pantalla.setCursor(0, 34);
  pantalla.print("MQTT:    ");
  pantalla.print(mqtt.connected() ? "OK" : "SIN CONEXION");

  pantalla.setCursor(0, 44);
  pantalla.print("ENCENDIDO: ");
  pantalla.print(millis() / 1000);
  pantalla.print(" s");
}

void dibujarAviso() {
  pantalla.fillRect(0, 0, ANCHO, 12, SSD1306_WHITE);
  pantalla.setTextColor(SSD1306_BLACK);
  textoCentrado(textoAviso, 2, 1);
  pantalla.setTextColor(SSD1306_WHITE);
}

void dibujar() {
  pantalla.clearDisplay();
  if (enDetalle) {
    dibujarDetalle();
  } else {
    switch (appActual) {
      case RELOJ:    dibujarReloj();    break;
      case MENSAJES: dibujarMensajes(); break;
      case CLIMA:    dibujarClima();    break;
      case ESTADO:   dibujarEstado();   break;
    }
    dibujarBarra();
  }
  if (avisoActivo) dibujarAviso();
  pantalla.display();
}

// 11. INICIO
// Al encender configuro pines y botones, inicio la pantalla y me conecto al WiFi y a MQTT.
void setup() {
  Serial.begin(115200);
  Serial.println("Lentes HUD - Version final");
  pinMode(PIN_LED_FALLA, OUTPUT);
  for (int i = 0; i < 4; i++) pinMode(botones[i].pin, INPUT_PULLUP);

  Wire.begin();
  pantallaOk = iniciarPantalla();
  if (pantallaOk) {
    Serial.println("[OK] Pantalla encontrada");
  } else {
    Serial.println("[FALLA] La pantalla no responde. Reintentando...");
    digitalWrite(PIN_LED_FALLA, HIGH);
  }

  snprintf(idCliente, sizeof(idCliente), "lentes-%04lx", (unsigned long)random(0xFFFF));
  conectarWiFi();
  mqtt.setServer(MQTT_BROKER, MQTT_PUERTO);
  mqtt.setBufferSize(512);
  mqtt.setCallback(alRecibirMensaje);
  conectarMqtt();
}

// 12. FUNCIONAMIENTO CONTINUO
// Atiendo la red, reintento la pantalla si falla, leo los botones
// y redibujo solo cuando algo cambio.
void loop() {
  unsigned long ahora = millis();
  mantenerRed(ahora);

  if (!pantallaOk) {
    if (ahora - ultimoReintento >= REINTENTO_OLED_MS) {
      ultimoReintento = ahora;
      if (iniciarPantalla()) {
        pantallaOk = true;
        digitalWrite(PIN_LED_FALLA, LOW);
        Serial.println("[OK] Pantalla recuperada");
        redibujar = true;
      } else {
        digitalWrite(PIN_LED_FALLA, !digitalRead(PIN_LED_FALLA));
      }
    }
    return;
  }

  Gesto g = leerBotones();
  if (g != NINGUNO) procesarGesto(g, "boton");

  if (avisoActivo && (long)(ahora - avisoHasta) >= 0) {
    avisoActivo = false;
    redibujar = true;
  }

  if ((appActual == RELOJ || appActual == ESTADO) && !enDetalle &&
      ahora - ultimoDibujo >= REFRESCO_RELOJ_MS) {
    redibujar = true;
  }

  if (redibujar && !pantallaApagada) {
    dibujar();
    ultimoDibujo = ahora;
    redibujar = false;
  }
}
