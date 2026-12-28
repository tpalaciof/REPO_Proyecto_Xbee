# Proyecto XBee

CornareSAT es un sistema del Grupo G-LIMA para adquirir, registrar y transmitir mediciones de nivel de agua y precipitación. La Raspberry Pi funciona como estación central. Lee los sensores conectados directamente a la estación y recibe mediciones de nodos remotos ESP32 a través de radios XBee-PRO 900HP DigiMesh.

## Componentes

| Componente | Función |
| --- | --- |
| [CornareSAT modular](raspberrypi/CornareSAT_modular/) | Programa en Python para adquirir, procesar, almacenar y publicar las mediciones desde la Raspberry Pi. |
| [ESP32 modular](esp32_xbee/ESP32_XBee_modular/) | Firmware PlatformIO para los nodos remotos con sensor de nivel MB7388 y pluviómetro RG-15. |
| [Configurador XBee](raspberrypi/configurador_red_xbee/) | Configuración local y remota de los radios, descubrimiento de nodos y consulta de RSSI cuando está disponible. |
| [Recursos adicionales](recursos_adicionales/) | Manuales, esquemas y documentación de pruebas. |

## Flujo de datos

1. **Adquisición.** CornareSAT reúne las lecturas de los sensores locales habilitados y las de los nodos remotos. Cada ESP32 envía sus mediciones con el código de estación, un identificador y la marca de tiempo.
2. **Registro.** La Raspberry Pi guarda las lecturas en CSV, con archivos diarios por nodo remoto. Los ESP32 mantienen sus lecturas pendientes en LittleFS hasta que la Raspberry Pi confirme que las guardó.
3. **Publicación.** CornareSAT publica las mediciones por MQTT. Para el nivel utiliza la moda del intervalo de muestreo. Si el servidor MQTT no confirma una publicación, la estación la conserva para reintentar el envío.

## Puesta en marcha

1. **Prepara la Raspberry Pi.** En una instalación nueva, coloca el contenido de la carpeta del programa en `/home/pi/cornareSAT/`. Allí, configura `credentials/.env`, habilita en `credentials/settings.json` las fuentes de datos que uses e instala las dependencias en `venv`. [Carpeta del programa](raspberrypi/CornareSAT_modular/cornareSAT/)
2. **Configura los nodos remotos, si los usas.** Configura los radios, define el código de estación y los sensores de cada nodo, y carga el firmware. [Configurador XBee](raspberrypi/configurador_red_xbee/README.md) · [Guía de la ESP32](esp32_xbee/README.md)
3. **Arranca CornareSAT.** Sigue el procedimiento que corresponda a tu instalación. [Arranque en la Raspberry Pi](raspberrypi/CornareSAT_modular/README.md#seccion-2-1)
4. **Comprueba la primera lectura.** Busca la medición en el CSV de la Raspberry Pi. Si viene de un nodo XBee, usa `VER` en la ESP32 para comprobar que su ID desaparece de los pendientes después del ACK. [Ubicación de los CSV](raspberrypi/CornareSAT_modular/README.md#seccion-1-7)

## Guía básica de configuración

### 1. Conexión y autenticación en `credentials/.env`

En la Raspberry Pi, CornareSAT lee `/home/pi/cornareSAT/credentials/.env` al iniciar. El ejemplo reproduce los campos y los valores de configuración del archivo de la estación. Sustituye `REEMPLAZAR` por las credenciales asignadas a la estación.

```dotenv
HOST=marco.cornare.gov.co
PORT=1883
USERNAME=REEMPLAZAR
PASSWORD=REEMPLAZAR

HOST_DB=http://172.233.171.103:8086
TOKEN=REEMPLAZAR
ORG=rain
BUCKET=cornare-measure

USERNAME_GIT=REEMPLAZAR
TOKEN_GIT=REEMPLAZAR
REPO_GITHUB=jeffersondavid10/cornareSAT
LOCAL_REPO=/home/pi/cornareSAT
```

| Servicio | Qué configura cada campo |
| --- | --- |
| **MQTT** | `HOST` y `PORT` identifican el broker de Cornare. `USERNAME` y `PASSWORD` autentican la estación para publicar las mediciones. |
| **InfluxDB** | `HOST_DB` es la URL del servidor. `TOKEN` autoriza la escritura. `ORG` y `BUCKET` indican la organización y el destino de los registros de monitoreo. |
| **Actualizador Git** | `USERNAME_GIT` y `TOKEN_GIT` autentican `utils/update_repo.py`. `REPO_GITHUB` indica el repositorio que consulta esa utilidad y `LOCAL_REPO` la carpeta de la instalación local. |

Mantén el `.env` con las credenciales de la estación fuera de Git. Si cambias los datos de MQTT, reinicia `main.service`. Si cambias el destino o el token de InfluxDB, reinicia `monitoring.service` si está activo.

**TLS de MQTT.** El código actual activa TLS por defecto. Si el broker de esta instalación espera conexiones sin TLS en el puerto configurado, añade `MQTT_TLS=0` al `.env` de la estación.

### 2. Sensores de la Raspberry Pi en `credentials/settings.json`

En la instalación documentada, `main.py` lee `/home/pi/cornareSAT/credentials/settings.json`. JSON guarda pares de clave y valor entre llaves. Las claves y los textos llevan comillas dobles, como `"CODE": "666"`. Los booleanos se escriben **`true` o `false`, en minúsculas y sin comillas**. Los valores se separan con comas y el último campo queda sin coma.

| Parámetro | Si vale `true` | Si vale `false` |
| --- | --- | --- |
| `XBEE` | Recibe nivel y precipitación de los nodos remotos por `/dev/xbee`. | Desactiva la recepción remota. |
| `LEVEL` | Lee el sensor de nivel conectado a la Raspberry Pi. | Desactiva la lectura local de nivel. |
| `RAIN` | Lee el pluviómetro local por `/dev/rain`. | Desactiva la lectura local de lluvia. |
| `MAXBOTIX_TTL` | Selecciona el MaxBotix por serial TTL si `LEVEL` está activo. | Selecciona la entrada analógica mediante ADS1015 si `LEVEL` está activo. |

Para usar la Raspberry Pi solo como receptora, configura `"XBEE": true`, `"LEVEL": false` y `"RAIN": false`. Si también tiene un pluviómetro, cambia `RAIN` a `true` y pon un intervalo de lluvia positivo. Para trabajar solo con sensores locales, pon `XBEE` en `false` y habilita los sensores conectados.

Este fragmento muestra una estación receptora. Cambia estos campos dentro de tu archivo y conserva los campos de identificación y calibración de tu estación.

```json
{
  "CODE": "666",
  "XBEE": true,
  "LEVEL": false,
  "RAIN": false,
  "MAXBOTIX_TTL": true,
  "SAMPLETIME_LEVEL": 1,
  "SAMPLETIME_RAIN": 1,
  "SAMPLETIME_MONITORING": 5
}
```

Los intervalos de la Raspberry se expresan en **minutos**. `SAMPLETIME_LEVEL` controla la lectura de nivel local y la ventana en la que se calcula la moda del nivel remoto. `SAMPLETIME_RAIN` controla la lectura del pluviómetro local. `SAMPLETIME_MONITORING` corresponde al servicio de monitoreo. Si activas el nivel analógico, conserva o calibra los pares `MAXBOTIX_ZERO_RAW` / `MAXBOTIX_SPAN_RAW` y `MAXBOTIX_ZERO` / `MAXBOTIX_SPAN` para tu sensor.

### 3. Entorno virtual de Python

El entorno virtual `venv` proporciona el intérprete y las dependencias de Python de CornareSAT. Créalo desde la carpeta que contiene `main.py` y `requirements.txt` si es una instalación nueva.

```bash
cd /home/pi/cornareSAT
python3 -m venv venv
source venv/bin/activate
python -m pip install -r requirements.txt
```

### 4. Firmware ESP32 y radios XBee

- **ESP32.** En `src/configuracion.h`, asigna `CODIGO_ESTACION` al nodo. `LEVEL = true` habilita el MB7388 y `RAIN = true` habilita el RG-15. Usa `false` para cada sensor ausente. Define `FRECUENCIA_ENVIO_MS` en **milisegundos**. Carga de nuevo el firmware para aplicar los cambios.
- **Radios.** Usa el mismo `ID` de red, un `NI` distinto por radio y una UART de **9600 baudios** para este montaje. En el XBee conectado a la Raspberry Pi usa `AP=1` (API sin escapes) y `AO=0` para recibir tramas `0x90`. En el radio del nodo ESP32 usa `AP=0` (modo transparente). Para envío unicast desde el nodo, configura `DH` y `DL` con la dirección `SH` y `SL` del receptor, respectivamente. La configuración del montaje usa `CE=1` en la estación central y `CE=0` en los nodos.

### 5. Comandos del monitor serial del ESP32

Abre el monitor del nodo a **115200 baudios**. En PlatformIO puedes ejecutar el siguiente comando con el puerto que corresponda a tu equipo.

```bash
pio device monitor --port COM12 --baud 115200
```

Escribe cada comando y pulsa Enter.

| Comando | Qué hace |
| --- | --- |
| `VER` | Muestra las mediciones pendientes guardadas en LittleFS, una por línea, y su total. Cada registro muestra el valor, el código y el ID. Si todavía carece de hora válida, aparece `ts: null` junto con el tiempo desde el arranque en `contador_ms`. |
| `MEMORIA` | Muestra el tamaño de la partición LittleFS, el espacio usado y libre, y el margen disponible para lecturas nuevas tras descontar la reserva de **32 KiB**. |
| `BORRAR` | Abre una solicitud de borrado de los archivos CSV pendientes del ESP32. |
| `CONFIRMAR` | Ejecuta el borrado si lo envías dentro de los **30 segundos** siguientes a `BORRAR`. Cualquier otro comando cancela la solicitud anterior. |

Para vaciar el respaldo local, escribe `BORRAR`, pulsa Enter y, después de leer el aviso, escribe `CONFIRMAR` y pulsa Enter. El borrado es irreversible para las lecturas que siguen pendientes en el nodo. El programa muestra cuántos archivos eliminó, los fallos que encontró y el espacio disponible. El historial de la Raspberry Pi se conserva.

### 6. Ejemplos de mensajes

Cada línea representa un mensaje JSON independiente. En el enlace XBee, cada mensaje termina con un salto de línea.

**Sincronización de hora.** El ESP32 envía la primera línea y la Raspberry Pi responde con la segunda.

```jsonl
{"pedir":"hora"}
{"hora":1797538800000}
```

**Mediciones del ESP32.** `codigo` identifica el punto de medición, `id` identifica la lectura y `ts` es su marca Unix en milisegundos. `nivel` corresponde a la distancia en milímetros medida por el MB7388 y `precipitacion` a la lluvia en milímetros.

```jsonl
{"nivel":500,"codigo":"667","id":"00123457-00000001","ts":1797538805000}
{"precipitacion":2.4,"codigo":"667","id":"00123457-00000002","ts":1797538810000}
```

**Confirmación de guardado.** La Raspberry Pi devuelve el ID después de registrar la lectura. El ESP32 retira esa medición del respaldo al recibir el ACK correspondiente.

```json
{"ack":"00123457-00000001","hora":1797538805300}
```

**Publicación por MQTT.** CornareSAT publica en el tópico `estacion` con la fecha local (`America/Bogota`). En este ejemplo, el nivel corresponde al cierre de un intervalo de un minuto.

```jsonl
{"nivel":500,"fecha":"2026-12-17 15:21","codigo":"667"}
{"precipitacion":2.4,"fecha":"2026-12-17 15:20","codigo":"667"}
```

## Documentación

- **Estación CornareSAT.** Puesta en marcha en la Raspberry Pi, configuración de sensores, servicios, registro de datos y publicación MQTT. [README de CornareSAT](raspberrypi/CornareSAT_modular/README.md)
- **Firmware ESP32.** Configuración del nodo, carga del firmware, respaldo y monitor serial. [README de la ESP32](esp32_xbee/README.md)
- **Red XBee.** Conexión de los radios, modos de operación, configuración de nodos y diagnóstico del enlace. [README del configurador XBee](raspberrypi/configurador_red_xbee/README.md)
