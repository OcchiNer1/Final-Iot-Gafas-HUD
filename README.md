# Lentes HUD con pulsera de gestos

Prototipo IoT de unos lentes con pantalla HUD que se controlan con gestos de la muñeca, sin tocar el celular. Trabajo final de **Internet de las Cosas (Integración Tecnológica)**, Escuela Da Vinci, comisión ACN5AV. Modalidad **simulada en Wokwi**.

**Autor:** Santiago Alejo Iriarte Perez

## Cómo funciona

| Parte | Qué hace | Hardware |
|---|---|---|
| Pulsera | Detecta 4 gestos (izquierda, derecha, giro, toque) y los publica por MQTT | ESP32 + MPU6050 + buzzer + LED |
| Lentes | Muestran un sistema de 4 apps (Reloj, Mensajes, Clima, Estado) y reaccionan a los gestos y notificaciones | ESP32 + OLED 128x64 + 4 botones + LED |
| Visor web | Copia la pantalla de los lentes en grande y manda notificaciones y clima (hace de celular) | Navegador |

Los dispositivos no se hablan directamente: todo pasa por un broker MQTT público (`broker.hivemq.com`).

```
Pulsera ──MQTT──► Broker ◄──MQTT──► Lentes
                    ▲
                    │ WebSocket
               Visor / celular
```

### Tópicos MQTT

| Tópico | Publica | Ejemplo |
|---|---|---|
| `santiago-hud/pulsera/gesto` | Pulsera | `{"gesto":"DERECHA"}` |
| `santiago-hud/pulsera/estado` | Pulsera (cada 5 s) y broker (LWT) | `{"estado":"conectada","sensor":"ok","uptime":183}` |
| `santiago-hud/lentes/notif` | Visor / celular | `{"app":"WhatsApp","de":"Mamá","texto":"Llego en 10"}` |
| `santiago-hud/lentes/clima` | Visor / celular | `{"temp":31,"desc":"Soleado","uv":"ALTO"}` |
| `santiago-hud/lentes/pantalla` | Lentes | `{"app":"MENSAJES","detalle":true,"notif":0,"apagada":false}` |
| `santiago-hud/lentes/estado` | Lentes y broker (LWT) | `{"estado":"conectados"}` |

### Gestos

| Gesto | Cómo se hace en Wokwi (MPU6050) | Qué hace |
|---|---|---|
| Derecha / izquierda | Aceleración X a más de +1 g o menos de −1 g | App o mensaje siguiente / anterior |
| Giro | Rotación Z a más de 150 °/s | Abrir mensajes |
| Toque | Aceleración Z a más de 1,8 g | En MENSAJES abre; en otras apps vuelve al reloj; desde el reloj apaga o enciende |

Cada gesto se hace en dos movimientos: llevar el slider más allá del umbral y volverlo a reposo.

## Estructura del repositorio

```
pulsera/   sketch.ino, diagram.json y libraries.txt del proyecto Wokwi de la pulsera
lentes/    sketch.ino, diagram.json y libraries.txt del proyecto Wokwi de los lentes
visor/     visor-hud.html (visor web y "celular")
docs/      Informe final y documentación técnica en PDF
```

Cada `sketch.ino` empieza con un índice de secciones; cada sección tiene una explicación breve.

## Cómo ejecutarlo

1. En [Wokwi](https://wokwi.com) crear dos proyectos **ESP32**: uno para la pulsera y otro para los lentes.
2. En cada uno, reemplazar `sketch.ino` y `diagram.json` y crear `libraries.txt` con el contenido de su carpeta.
3. Abrir `visor/visor-hud.html` en el navegador y esperar que el broker figure como conectado.
4. Correr las dos simulaciones, cada una en su propia ventana (Wokwi puede pausar una pestaña que no está a la vista).
5. Mover los sliders del MPU6050 para hacer gestos y mandar notificaciones y clima desde el visor.

## Escenarios de falla

| Falla | Cómo reproducirla | Reacción del sistema |
|---|---|---|
| Sensor mal conectado | Borrar el cable SDA del MPU6050 | LED rojo parpadeando, reintento cada 2 s, ESTADO muestra `SENSOR: FALLA` |
| Pantalla mal conectada | Borrar el cable SDA de la OLED | LED rojo parpadeando y reintento cada 2 s |
| Pulsera apagada | Detener la simulación de la pulsera | El broker publica el último deseo; ESTADO muestra `PULSERA: DESCONECTADA` |
| Mensaje mal formado | Publicar `{"app":"WhatsApp",` en `lentes/notif` | Se descarta y se registra |
| Broker mal configurado | Escribir mal `MQTT_BROKER` | Reintento cada 5 s; ESTADO muestra `MQTT: SIN CONEXION` |

En todos los casos, los botones de los lentes siguen funcionando como control de respaldo.

## Mejoras futuras

- Versión física integrada al estilo de las Meta Ray-Ban Display: pantalla dentro del lente con guía de onda y electrónica en las patillas.
- Bluetooth LE directo entre pulsera y lentes, con el celular como único puente a internet.
- App de celular que reenvíe las notificaciones reales.
- Broker privado con usuario, contraseña y TLS.
