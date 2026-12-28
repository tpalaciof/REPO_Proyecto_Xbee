# CornareSAT_modular

## Índice

- [1. CornareSAT](#seccion-1)
- [2. Nueva configuración de la imagen](#seccion-2)
- [3. Comunicación XBee: ESP32 y Raspberry Pi](#seccion-3)
- [4. Envío y recepción de datos: ESP32 y Raspberry Pi](#seccion-4)

<a id="seccion-1"></a>
## 1. CornareSAT

<a id="seccion-1-1"></a>
### 1.1. Propósito del proyecto

CornareSAT es un sistema de adquisición, registro y transmisión de mediciones de nivel y precipitación. La Raspberry Pi funciona como estación central. Lee los sensores locales habilitados, recibe por XBee las mediciones de los nodos ESP32, guarda los datos y los publica por MQTT.

El programa `main.py` coordina estas tareas. Una estación puede operar solo con sensores locales, solo como receptora XBee o combinar ambas funciones. La recepción de los nodos y su respaldo en la Raspberry pueden continuar aunque el broker MQTT esté desconectado.

<a id="seccion-1-2"></a>
### 1.2. Componentes utilizados

| Componente | Función en el proyecto |
| --- | --- |
| Raspberry Pi | Lee los sensores locales, recibe las mediciones de los nodos, guarda los datos y los publica. |
| ESP32 | Lee los sensores de un nodo, asigna la hora de medición y conserva los datos pendientes de confirmar por XBee. |
| XBee PRO 900HP DigiMesh | Comunica por radio los nodos remotos con la estación central. |
| MaxBotix MB7388 | Proporciona la lectura serial del sensor de nivel local. |
| Pluviómetro RG-15 | Proporciona las lecturas de precipitación. En la Raspberry se lee el campo `acc`. |
| Adaptadores USB a serial | Conectan a la Raspberry el receptor XBee y los sensores locales con comunicación serial. |
| ADS1015 e INA219 | Se utilizan para la lectura analógica de nivel y el monitoreo eléctrico de la estación, respectivamente. |

La Raspberry ejecuta el programa Python dentro de `venv`. El firmware de los nodos se encuentra en [ESP32_XBee_modular](../../esp32_xbee/ESP32_XBee_modular).

<a id="seccion-1-3"></a>
### 1.3. Funcionamiento general

1. **Habilitar las fuentes de datos.** `main.py` lee `credentials/settings.json` y activa de forma independiente el nivel local, la lluvia local y la recepción XBee.
2. **Procesar los sensores locales.** El nivel se resume con la moda de las lecturas válidas, es decir, el valor más frecuente de cada intervalo. En lluvia se consulta `acc` del RG-15. La hora y el código de estas mediciones provienen de la Raspberry.
3. **Transmitir desde el nodo.** El ESP32 pide una referencia horaria a la Raspberry. Respalda las lecturas en LittleFS y, al enviarlas, incluye el código de estación, un identificador y su marca de tiempo. Antes de sincronizarse, el ESP32 puede guardar lecturas con su contador local y calcular su fecha una vez obtiene la referencia para ese arranque.
4. **Guardar y confirmar la recepción XBee.** La Raspberry guarda la lectura en el CSV diario del nodo y responde con un ACK para ese `id`. Si el ESP32 reenvía una lectura que ya está registrada, la Raspberry vuelve a confirmarla. El ESP32 retira la lectura de su respaldo cuando recibe el ACK correspondiente. Para publicar el nivel remoto, la Raspberry obtiene la moda por nodo, código e intervalo a partir de las horas del ESP32. El intervalo se cierra cuando llega una lectura de un intervalo posterior del mismo nodo y código. Cada lectura de lluvia remota se prepara para publicar por separado.
5. **Publicar y reenviar por MQTT.** Se publica en el tópico `estacion` con QoS 1. La Raspberry conserva en archivos de pendientes las publicaciones que deben reenviarse y retira cada pendiente cuando el broker confirma la publicación. Esa confirmación MQTT corresponde al enlace entre la Raspberry y el broker. El ACK de XBee confirma el guardado en la Raspberry.

`monitoring.py` se ejecuta en paralelo con su propio servicio. Registra el estado de la estación, incluidos los recursos de la Raspberry, la batería, el panel solar y la señal del módem. Sus datos se envían a InfluxDB.

<a id="seccion-1-4"></a>
### 1.4. Configuración mediante settings.json

Edita `/home/pi/cornareSAT/credentials/settings.json`. Este fragmento habilita la recepción XBee y la lluvia local cada cinco minutos, con el nivel local desactivado. Conserva las demás claves del archivo.

```json
{
  "XBEE": true,
  "LEVEL": false,
  "RAIN": true,
  "SAMPLETIME_LEVEL": 1,
  "SAMPLETIME_RAIN": 5
}
```

| Parámetro | Qué controla |
| --- | --- |
| `XBEE` | Recepción de mediciones de los nodos y comunicación con ellos. |
| `LEVEL` | Lectura del sensor de nivel conectado directamente a la Raspberry. |
| `RAIN` | Lectura del pluviómetro conectado directamente a la Raspberry. |
| `MAXBOTIX_TTL` | Cuando `LEVEL` está activo, `true` selecciona la lectura serial TTL y `false` selecciona la lectura analógica por ADS1015. |
| `SAMPLETIME_LEVEL` | Intervalo en minutos para el nivel local y para la moda del nivel remoto. Si XBee está activo, se requiere un valor positivo incluso con `LEVEL: false`. |
| `SAMPLETIME_RAIN` | Intervalo en minutos del pluviómetro local. Usa un valor positivo cuando habilites `RAIN`. |
| `SAMPLETIME_MONITORING` | Intervalo del monitoreo de la estación, en minutos. |

Escribe `true` y `false` sin comillas. `CODE`, `NAME` y `MUNICIPIO` identifican la estación central. Los valores `MAXBOTIX_ZERO_RAW`, `MAXBOTIX_SPAN_RAW`, `MAXBOTIX_ZERO` y `MAXBOTIX_SPAN` corresponden a la calibración del nivel analógico.

Los puertos de la instalación se preparan según [2.2. Cambios en los puertos](#seccion-2-2). Con esas reglas se usan `/dev/xbee`, `/dev/level` y `/dev/rain`. Para el sensor de nivel serial, comprueba que `utils/configuracion.py` tenga la entrada `"sensor": "/dev/level",`.

Los datos de conexión se configuran en `/home/pi/cornareSAT/credentials/.env`. Para MQTT se utilizan `HOST`, `PORT`, `USERNAME` y `PASSWORD`. Mantén ese archivo en la Raspberry. Una vez cambiada la configuración de la adquisición, reinicia el servicio con `sudo systemctl restart main.service`.

<a id="seccion-1-5"></a>
### 1.5. Tramas JSON de los nodos

Cada lectura XBee viaja como un objeto JSON terminado por un salto de línea. Incluye una medida (`nivel` o `precipitacion`), `codigo` como texto, `id` como identificador de lectura y `ts` como marca de tiempo Unix en milisegundos calculada por el ESP32.

**Nivel recibido por XBee**

```json
{"nivel":500,"codigo":"667","id":"A1B2C3D4-00000001","ts":1797609598000}
```

**Lluvia recibida por XBee**

```json
{"precipitacion":2.4,"codigo":"668","id":"B1C2D3E4-00000001","ts":1797609600000}
```

Por ejemplo, el nodo puede pedir hora con `{"pedir":"hora"}`. La Raspberry responde con `hora` en milisegundos Unix y también incluye una referencia horaria en su respuesta de ACK. El flujo se describe en el [punto 4](#seccion-4).

La publicación MQTT conserva los campos `nivel` o `precipitacion`, `fecha` y `codigo`. La Raspberry genera `fecha` en la zona `America/Bogota`. Para la lluvia remota usa `ts` de la lectura. Para el nivel remoto usa el cierre del intervalo calculado a partir de las marcas de tiempo del nodo. El `id` y el `ts` quedan en el histórico remoto.

```json
{"nivel":500,"fecha":"2026-12-18 11:00","codigo":"667"}
```

```json
{"precipitacion":2.4,"fecha":"2026-12-18 11:00","codigo":"668"}
```

Los ejemplos simplificados del [punto 3](#seccion-3) ilustran el transporte por radio. Las tramas completas que acepta la Raspberry con el firmware actual son las que se muestran en este apartado.

<a id="seccion-1-6"></a>
### 1.6. Archivos y responsabilidades

Las rutas de esta tabla se expresan desde la carpeta `cornareSAT/`.

| Archivo | Función general |
| --- | --- |
| `main.py` | Cargar la configuración, validar recursos y coordinar las tareas del programa central. |
| `monitoring.py` | Medir el estado de la estación, enviarlo a InfluxDB y gestionar sus archivos. |
| `modules/medicion_nivel.py` | Leer el nivel local por TTL o ADS1015 y obtener la moda de cada intervalo. |
| `modules/medicion_lluvia.py` | Consultar el RG-15 local y obtener `acc` en cada intervalo de lluvia. |
| `modules/recepcion_Xbee.py` | Validar las tramas de los nodos, gestionar su histórico y la moda de nivel remoto, y coordinar la respuesta de hora y el ACK. |
| `modules/salida.py` | Preparar el JSON de salida, coordinar el guardado y publicar o reenviar las mediciones por MQTT. |
| `modules/registros.py` | Crear y gestionar las colas que comunican las tareas del programa. |
| `utils/configuracion.py` | Leer `settings.json`, validar parámetros y preparar la configuración compartida del programa central. |
| `utils/interpretarTramasXbee.py` | Gestionar el puerto XBee, interpretar las tramas API, reconstruir los mensajes JSON, consultar el NI y enviar respuestas al nodo. |
| `utils/csvwritingv2.py` | Guardar históricos y pendientes, organizar carpetas de nodos por NI y retirar los envíos confirmados por MQTT. |
| `utils/sampling_time.py` | Calcular los intervalos y las esperas utilizados para la medición y el procesamiento periódico. |
| `utils/maxbotix.py` | Interpretar las lecturas seriales del MaxBotix y convertir las distancias para su uso en el programa. |
| `utils/adc.py` | Acceder al ADS1015 y convertir las lecturas analógicas según la calibración configurada. |
| `utils/rain_rg15v2.py` | Gestionar la comunicación con el RG-15, sus comandos y la lectura de sus datos. |
| `utils/INA.py` | Obtener mediciones de voltaje y corriente de la batería y del panel mediante sensores INA219. |
| `utils/modem.py` | Consultar parámetros de señal y red del módem para el monitoreo de la estación. |
| `utils/speedsd.py` | Medir y guardar la velocidad de escritura de la SD para el monitoreo. |
| `utils/loggingTelegraf.py` | Dar formato JSON a los logs e incorporar los datos de identificación de la estación. |
| `utils/send_logs.py` | Proporcionar una utilidad auxiliar de exportación de logs a InfluxDB. |
| `utils/tunel.py` | Preparar el inicio del túnel TCP de acceso remoto mediante `/home/pi/shootback/slaver.py`. |
| `utils/chronos.py` | Ajustar la fecha y hora de la Raspberry a partir del servidor de referencia. |
| `utils/check_status2.py` | Verificar la conectividad y ejecutar acciones de recuperación del módem cuando corresponde. |
| `utils/update_repo.py` | Consultar GitHub y actualizar el repositorio local cuando se ejecuta. |
| `utils/limpiar_archivo.sh` | Ejecutar la limpieza de logs y archivos temporales, incluyendo los de `/tmp`. |
| `credentials/settings.json` | Guardar los parámetros de identificación, sensores, calibración e intervalos de la estación. |
| `credentials/.env` | Guardar los parámetros y credenciales de conexión utilizados por los programas. |
| `html/index.html` | Proporcionar el formulario web que envía parámetros de configuración y solicitudes de reinicio a la API local. |
| `requirements.txt` | Enumerar las dependencias de Python del proyecto. |

`modules/` reúne las tareas principales de medición, recepción y publicación. `utils/` agrupa los controladores, las funciones compartidas y las herramientas de apoyo. Las utilidades de mantenimiento pueden ejecutarse mediante la programación de la Raspberry o de forma manual, según su configuración.

<a id="seccion-1-7"></a>
### 1.7. Registro de datos y ejecución

La instalación utiliza `/home/pi/cornareSAT` para el programa y `/home/pi/datalogger` para las mediciones.

| Carpeta | Contenido |
| --- | --- |
| `/home/pi/datalogger/local/` | Históricos y pendientes de los sensores conectados directamente a la Raspberry. |
| `/home/pi/datalogger/nodos/<NI>/` | Históricos y pendientes de cada nodo identificado. `NI` es el nombre configurado en el radio XBee. |
| `/home/pi/datalogger/sin_identificar/<MAC>/` | Históricos y pendientes de un radio cuya MAC se conoce y cuyo NI aún no está registrado. |
| `/home/pi/datalogger/monitoreo/` | CSV diarios y respaldos del monitoreo. |
| `/home/pi/cornareSAT/logs/` | Registros de los servicios y archivos auxiliares de monitoreo. |

La asociación entre MAC y NI se guarda en `/home/pi/datalogger/nodos_xbee.json`. Al identificar el radio, la Raspberry reubica sus CSV en la carpeta del NI.

Los históricos se guardan en archivos diarios como `level2026-12-18.csv` y `rain2026-12-18.csv`, con un objeto JSON por línea. El histórico de cada nodo conserva las lecturas individuales con su `id` y `ts`. Los archivos con prefijo `pendientes_` son la cola de reenvío MQTT en disco. Si un archivo de pendientes se vacía después de las confirmaciones, el programa lo retira.

`main.service` ejecuta la adquisición y `monitoring.service` ejecuta el monitoreo. Prepara la carpeta `logs/` y configura los servicios según la [sección 2.1](#seccion-2-1). Con los servicios instalados, puedes consultar su estado así.

```bash
systemctl status main.service monitoring.service --no-pager
```

<a id="seccion-2"></a>
## 2. Nueva configuración de la imagen

<a id="seccion-2-1"></a>
### 2.1. Cambios en los servicios

#### Raspberry Pi con `main.service` configurado

Inicia el servicio y comprueba su estado.

```bash
sudo systemctl start main.service
systemctl status main.service --no-pager
```

#### Instalación nueva

Con `credentials/.env`, `credentials/settings.json`, `venv` y los puertos de los dispositivos preparados, prueba la adquisición desde la terminal.

```bash
cd /home/pi/cornareSAT
mkdir -p logs
source venv/bin/activate
python main.py
```

#### Servicios actuales

| Servicio | Qué hace en CornareSAT |
| --- | --- |
| `main.service` | Ejecuta `main.py`. Mide el nivel local si `LEVEL` está activo, mide la lluvia local si `RAIN` está activo y recibe lecturas de nivel o lluvia de los nodos XBee. Publica las mediciones por MQTT y guarda el histórico y los envíos pendientes en CSV. |
| `monitoring.service` | Ejecuta `monitoring.py`. Registra el estado de la estación, como batería, panel solar, temperatura, CPU, memoria, tarjeta SD y señal del módem. Envía esos datos a InfluxDB y guarda sus CSV en `/home/pi/datalogger/monitoreo/`. |

#### Migración desde `nivel.service`

Este procedimiento aplica a estaciones que todavía arrancan con `nivel.service`.

El propósito era que la Raspberry ejecutara `main.py` automáticamente al encenderse, igual que antes ejecutaba `nivel.py`. Para esto, reutilizamos `nivel.service` porque ya estaba configurado para ejecutar el programa como usuario `pi`, usar el Python de `venv` y guardar la salida en los logs.

Antes, `nivel.service` arrancaba `nivel.py` y `rain.service` arrancaba `rain.py` como un proceso separado. De esta manera, si `RAIN` estaba en `true`, dentro de `nivel.py` se activaba el servicio `rain.service` y `rain.py` quedaba en ejecución, donde el propio programa esperaba entre lecturas según `SAMPLETIME_RAIN`.

Ahora, todo esto quedó integrado dentro de `main.py`, el cual se encarga del pluviómetro local cuando `RAIN` está en `true` y del sensor de nivel local cuando `LEVEL` está en `true`. Debido a esto, `rain.service` quedó deshabilitado. Si los dos procesos estuvieran activos, intentarían leer el mismo puerto y se generarían conflictos.

<a id="seccion-2-1-1"></a>
##### 2.1.1. Preparar la carpeta de logs y detener la lluvia anterior

```bash
mkdir -p /home/pi/cornareSAT/logs
sudo systemctl stop rain.service
```

<a id="seccion-2-1-2"></a>
##### 2.1.2. Configurar el servicio para ejecutar main.py

```bash
sudo systemctl edit nivel.service
```

Añade el siguiente contenido al archivo de edición.

```ini
[Service]
ExecStart=
ExecStart=/home/pi/cornareSAT/venv/bin/python /home/pi/cornareSAT/main.py
```

###### Alternativa si el editor no permite guardar

Crea directamente el archivo `override.conf` con este bloque.

```bash
sudo mkdir -p /etc/systemd/system/nivel.service.d
sudo tee /etc/systemd/system/nivel.service.d/override.conf >/dev/null <<'EOF'
[Service]
ExecStart=
ExecStart=/home/pi/cornareSAT/venv/bin/python /home/pi/cornareSAT/main.py
EOF
```

<a id="seccion-2-1-3"></a>
##### 2.1.3. Arrancar y verificar el servicio

```bash
sudo systemctl daemon-reload
sudo systemctl restart nivel.service
systemctl status nivel.service --no-pager -l
```

Para seguir los logs, ejecuta este comando. Pulsa `Ctrl+C` para salir del seguimiento y continuar con los siguientes pasos.

```bash
tail -F /home/pi/cornareSAT/logs/nivel.log /home/pi/cornareSAT/logs/nivel_error.log
```

<a id="seccion-2-1-4"></a>
##### 2.1.4. Deshabilitar el servicio de lluvia antiguo

```bash
sudo systemctl disable --now rain.service
```

<a id="seccion-2-1-5"></a>
##### 2.1.5. Cambiar el nombre de nivel.service a main.service

```bash
sudo cp /etc/systemd/system/nivel.service /etc/systemd/system/main.service
sudo mkdir -p /etc/systemd/system/main.service.d
sudo cp /etc/systemd/system/nivel.service.d/override.conf /etc/systemd/system/main.service.d/
sudo systemctl daemon-reload
systemctl show main.service -p User -p ExecStart
```

Si la salida muestra `User=pi` y `/home/pi/cornareSAT/main.py` en `ExecStart`, apaga el servicio anterior y activa el nuevo.

```bash
sudo systemctl disable --now nivel.service && sudo systemctl enable --now main.service
systemctl status main.service --no-pager
```

<a id="seccion-2-1-6"></a>
##### 2.1.6. Actualizar la descripción del servicio

```bash
sudo sed -i 's/^Description=.*/Description=Servicio para ejecutar main.py en un entorno virtual/' /etc/systemd/system/main.service
sudo systemctl daemon-reload
sudo systemctl restart main.service
systemctl status main.service --no-pager
```

<a id="seccion-2-2"></a>
## 2.2. Cambios en los puertos

Debido a que se añadió el XBee, un nuevo dispositivo que ocupa un puerto más, fue necesario cambiar la asignación de los puertos seriales para identificar correctamente cada equipo y evitar conflictos entre ellos.

La Raspberry asigna nombres como `/dev/ttyUSB0`, `/dev/ttyUSB1` y `/dev/ttyUSB2`, que pueden variar al desconectar los dispositivos o reiniciar el equipo. Por eso, se configuraron reglas `udev` que permiten utilizar nombres específicos en el programa.

| Nombre utilizado en el programa | Dispositivo |
| --- | --- |
| `/dev/xbee` | Receptor XBee. |
| `/dev/level` | Sensor de nivel local. |
| `/dev/rain` | Sensor de lluvia local. |

Estos nombres están asociados al **puerto USB físico** donde se conecta cada dispositivo. Así, el programa puede encontrar cada equipo aunque cambie su número `ttyUSB`. Para conservar esta identificación, cada dispositivo debe permanecer conectado al puerto USB físico que se le asignó.

Para usar la lectura serial del sensor de nivel, comprueba que la entrada `sensor` de `utils/configuracion.py` apunte a `/dev/level` (`"sensor": "/dev/level",`).

<a id="seccion-2-2-1"></a>
### 2.2.1. Configurar las reglas udev

```bash
sudo python3 - <<'PY'
from pathlib import Path
import re

carpeta = Path('/etc/udev/rules.d')
nueva = carpeta / '99-zz-cornaresat-serial.rules'
alias_viejo = re.compile(r',\s*SYMLINK\s*(?:\+=|:=|=(?!=))\s*"(?:rain|level)"(?=\s*(?:,|$))')
asignacion = re.compile(r'[\w{}.-]+\s*(?:[+:-]=|=(?!=))')

for archivo in carpeta.glob('*.rules'):
    if archivo == nueva or archivo.is_symlink():
        continue
    original = archivo.read_text()
    lineas = []
    for linea in original.splitlines(keepends=True):
        corregida = linea if linea.lstrip().startswith('#') else alias_viejo.sub('', linea)
        if corregida != linea and not asignacion.search(re.sub(r'"[^"\n]*"', '""', corregida)):
            corregida = '# ' + linea
        lineas.append(corregida)
    corregido = ''.join(lineas)
    if corregido != original:
        respaldo = archivo.with_suffix('.rules.antes-cornaresat')
        if not respaldo.exists():
            respaldo.write_text(original)
        archivo.write_text(corregido)

respaldo = nueva.with_suffix('.rules.antes-cornaresat')
if nueva.exists() and not respaldo.exists():
    respaldo.write_bytes(nueva.read_bytes())

nueva.write_text('''SUBSYSTEM=="tty", ENV{ID_PATH}=="platform-fd500000.pcie-pci-0000:01:00.0-usb-0:1.2:1.0", SYMLINK+="xbee"
SUBSYSTEM=="tty", ENV{ID_PATH}=="platform-fd500000.pcie-pci-0000:01:00.0-usb-0:1.3:1.0", SYMLINK+="level"
SUBSYSTEM=="tty", ENV{ID_PATH}=="platform-fd500000.pcie-pci-0000:01:00.0-usb-0:1.4:1.0", SYMLINK+="rain"
''')
PY
```

<a id="seccion-2-2-2"></a>
### 2.2.2. Recargar las reglas y verificar los nombres

```bash
sudo udevadm control --reload-rules
sudo udevadm trigger --action=add --subsystem-match=tty --sysname-match='ttyUSB*'
sudo udevadm settle --timeout=10
ls -l /dev/xbee /dev/level /dev/rain
```

<a id="seccion-2-2-3"></a>
### 2.2.3. Cambiar el puerto USB físico de un dispositivo

Si conectas un dispositivo a otro puerto USB, actualiza su `ID_PATH` en las reglas de `udev`. El ejemplo mueve el sensor de nivel a otro conector de la Raspberry y conserva el nombre `/dev/level`.

1. **Identifica el adaptador en el puerto nuevo.** Si `main.service` está en ejecución, detenlo antes de mover el adaptador con `sudo systemctl stop main.service`. Abre el monitor de eventos y conecta el adaptador al puerto USB nuevo.

   ```bash
   udevadm monitor --udev --subsystem-match=tty
   ```

   Busca el evento `add` y anota el `ttyUSB` que aparece. Pulsa `Ctrl+C` para salir del monitor y consulta el `ID_PATH`. Sustituye `ttyUSB0` por el nombre que viste en el evento.

   ```bash
   udevadm info --query=property --name=/dev/ttyUSB0 | grep '^ID_PATH='
   ```

   Si no aparece un evento `add` para el adaptador, prueba con el mismo adaptador y cable en un puerto que funcione. Haz este paso antes de editar la regla.

2. **Edita la regla del dispositivo.** Abre este archivo en la Raspberry.

   ```bash
   sudo nano /etc/udev/rules.d/99-zz-cornaresat-serial.rules
   ```

   En la línea que termina en `SYMLINK+="level"`, sustituye el valor entre comillas de `ENV{ID_PATH}` por lo que aparece después de `ID_PATH=`. Por ejemplo, para el puerto `1.1` de la Raspberry utilizada en la prueba, la regla queda así.

   ```udev
   SUBSYSTEM=="tty", ENV{ID_PATH}=="platform-fd500000.pcie-pci-0000:01:00.0-usb-0:1.1:1.0", SYMLINK+="level"
   ```

   Para mover el XBee o el pluviómetro, edita la línea que termina en `SYMLINK+="xbee"` o `SYMLINK+="rain"`, respectivamente. Si intercambias dos dispositivos de puerto, actualiza ambas reglas para que cada alias corresponda a su conector. Guarda con `Ctrl+O`, pulsa `Enter` y sal con `Ctrl+X`.

3. **Aplica las reglas y verifica la lectura.** Ejecuta los comandos de [2.2.2](#seccion-2-2-2). En el ejemplo, `ls -l` debería mostrar `/dev/level -> ttyUSB0`. Si el adaptador recibió otro número, el enlace debe apuntar al que viste en el evento `add`. Si detuviste el servicio, arráncalo con `sudo systemctl start main.service` y comprueba que el sensor entregue lecturas.

<a id="seccion-3"></a>
## 3 Comunicación XBee: ESP32 y Raspberry Pi

**Cada XBee se conecta por un puerto serial UART a su equipo: la ESP32 o la Raspberry.** `AP` define cómo se organizan los datos intercambiados por esa conexión:

- **AP=0:** el equipo intercambia directamente los datos, por ejemplo un JSON.
- **AP=1:** el equipo intercambia tramas API, que incluyen los datos y campos de control.

```mermaid
flowchart TD
    SensoresR["Sensores"] --> Raspberry["Raspberry"]
    Raspberry --> SerialR["Comunicación Serial"]
    Raspberry --> Registro["Registro de Datos"]
    SerialR --> XBeeR["XBee AP = 1 (Coordinador)"]
    XBeeR <-->|Radio| XBeeN["XBee AP = 0 (Nodo)"]
    XBeeN --> SerialN["Comunicación Serial"]
    SerialN --> ESP32["ESP32"]
    SensoresN["Sensores"] --> ESP32
```

Los enlaces seriales y de radio permiten comunicación en ambos sentidos. Las mediciones del nodo viajan desde la ESP32 hacia la Raspberry. «Coordinador» y «Nodo» indican su función en este montaje; `AP` define el modo de la interfaz serial.


###  Ejemplo del contenido que queremos transmitir:

```json
{"nivel":500,"codigo":"667"}
```

| AP del XBee de la ESP32 | AP del XBee de la Raspberry | La ESP32 debe escribir | La Raspberry recibe |
|---|---|---|---|
| 0 | 0 | JSON | JSON |
| 0 | 1 | JSON | Trama `0x90` con el JSON y la MAC del emisor |
| 1 | 0 | Trama `0x10` con el JSON | JSON |
| 1 | 1 | Trama `0x10` con el JSON | Trama `0x90` con el JSON y la MAC del emisor |

Donde, los indicadores `0x10` y `0x90`significan: 

- **`0x10`: «Envía estos datos a este destino».** El equipo entrega esta solicitud a su XBee.
- **`0x90`: «Recibí estos datos de este emisor».** El XBee entrega este aviso al equipo conectado a él. Incluye los datos y la MAC del emisor.

La tabla supone `AO=0` en el receptor API. Los XBee pueden tener valores `AP` diferentes porque ese parámetro define el formato de la comunicación serial de cada XBee con su equipo. Entre los XBee, los datos viajan en paquetes de radio (RF).

**En nuestro montaje:** la ESP32 escribe el JSON directamente porque su XBee está en `AP=0`. Ese radio transmite los datos al XBee de la Raspberry, que está en `AP=1, AO=0` y genera una `0x90` para entregárselos a Python.

**Por eso la Raspberry recibe una `0x90` aunque la ESP32 no construya una `0x10`.** Cambiar el XBee del nodo a `AP=1` requiere adaptar el `main` para construir solicitudes `0x10`.

Si la Raspberry quiere enviar un dato a un nodo, Python construye una solicitud `0x10` con la dirección de destino y el dato, y la entrega a su XBee por el puerto serial.

<a id="seccion-3-1"></a>
### 3.1. Estructura de una Trama API 

La estructura general de una trama API con `AP=1` es:

| Campo de la trama | Posición del byte | Descripción |
|---|---|---|
| Delimitador de inicio | 1 | `0x7E`: indica el comienzo de la trama. |
| Longitud | 2–3 | Dos bytes: primero el más significativo (MSB) y luego el menos significativo (LSB). Indican cuántos bytes contiene el campo «Datos de la trama». |
| Datos de la trama | 4–n | Identificador API y datos específicos de ese tipo de trama. |
| Suma de comprobación (checksum) | n + 1 | Un byte para comprobar la integridad de la trama. |

Las posiciones se cuentan desde 1; `n` es la posición del último byte del campo «Datos de la trama».

<a id="seccion-3-2"></a>
### 3.2. Qué contiene «Datos de la trama» (Frame data)

Este campo contiene la información que el equipo y su XBee intercambian. Su estructura depende de la función de la trama y se divide en **identificador API (`cmdID`)** y **datos específicos de ese identificador (`cmdData`)**:

| Campo | Posición del byte | Contenido |
|---|---|---|
| Delimitador de inicio | 1 | `0x7E` |
| Longitud: byte más significativo | 2 | MSB |
| Longitud: byte menos significativo | 3 | LSB |
| Datos de la trama: identificador API | 4 | `cmdID`, por ejemplo `0x10` o `0x90` |
| Datos de la trama: datos específicos | 5–n | `cmdData`: campos propios de ese tipo de trama, como direcciones, opciones y datos de la aplicación |
| Suma de comprobación | n + 1 | Un byte |

Los valores que ocupan varios bytes se transmiten en formato **big endian**: primero el byte más significativo.

**El delimitador de inicio es `0x7E` para cada trama. `0x10` y `0x90`son identificadores API y ocupan el byte 4 e indican cómo interpretar los bytes siguientes. Algunos otros identificadores API son:**


### Nombres de tramas API e ID´s enviados al Módulo Xbee

| Nombre de la trama API | Identificador API |
|---|---|
| AT Command | `0x08` |
| AT Command - Queue Parameter Value | `0x09` |
| **TX Request — solicitud para transmitir datos** | **`0x10`** |
| Explicit TX Request | `0x11` |
| Remote Command Request | `0x17` |


### Nombres de tramas API e ID´s recibidos del dispositivo (Raspberry o Esp32)

| Nombre de la trama API | Identificador API |
|---|---|
| AT Command Response | `0x88` |
| Modem Status | `0x8A` |
| Transmit Status | `0x8B` |
| Route information packet | `0x8D` |
| Aggregate Addressing Update frame | `0x8E` |
| **RX Indicator (`AO=0`) — aviso de datos recibidos** | **`0x90`** |
| Explicit RX Indicator (`AO=1`) | `0x91` |
| Data Sample RX Indicator frame | `0x92` |
| Node Identification Indicator (`AO=0`) | `0x95` |
| Remote Command Response | `0x97` |

Las solicitudes son menores a  `0x80`; las de respuesta superiores a `0x80`.


<a id="seccion-3-3"></a>
### 3.3. Ejemplo: solicitud `0x10` y recepción `0x90`

Para comparar ambos formatos, en este ejemplo **los dos XBee están en `AP=1`**, el receptor utiliza `AO=0` y el emisor tiene `TO=0xC0` para un envío unicast por DigiMesh con confirmación de radio. Las MAC de ejemplo son:

- Emisor: `0013A20041AEB54E`.
- Receptor: `0013A20012345678`.

El contenido que queremos transportar es el texto `TxData`, cuyos bytes son `54 78 44 61 74 61`. En la aplicación, el contenido puede ser el JSON de una medición.

**Los desplazamientos de las tablas siguientes se cuentan desde 0**, como en las capturas del manual. Por eso el identificador API está en el desplazamiento 3, que corresponde al byte 4 al contar desde 1.

#### `0x10`: el equipo le pide a su XBee que transmita

El programa emisor escribe esta trama completa por el puerto serial:

```text
7E 00 14 10 52 00 13 A2 00 12 34 56 78 FF FE 00 00 54 78 44 61 74 61 91
```

| Desplazamiento | Bytes | Campo | Valor del ejemplo |
|---|---|---|---|
| 0 | 1 | Delimitador de inicio | `7E` |
| 1–2 | 2 | Longitud de los datos de la trama | `00 14`: 20 bytes |
| 3 | 1 | Tipo API | **`10`** |
| 4 | 1 | Identificador de la solicitud (Frame ID) | `52` |
| 5–12 | 8 | MAC de destino | `00 13 A2 00 12 34 56 78` |
| 13–14 | 2 | Reservado | `FF FE` |
| 15 | 1 | Radio de difusión (broadcast radius) | `00` |
| 16 | 1 | Opciones de transmisión | `00`: utilizar `TO` |
| 17–22 | 6 | Contenido | `54 78 44 61 74 61`: `TxData` |
| 23 | 1 | Checksum | `91` |

El tipo **`0x10`** significa «transmite»; el Frame ID **`0x52`** identifica esta solicitud. El XBee envía el contenido al destino indicado.

#### `0x90`: el XBee receptor informa al equipo de lo recibido

Al recibir el paquete de radio, el XBee con `AP=1, AO=0` genera una trama `0x90` y la entrega al equipo conectado a él. Puede informar tanto de un envío unicast como de un broadcast. En un emisor que funciona en modo API, la solicitud de envío puede ser `0x10` o `0x11`.

Su estructura es:

| Desplazamiento | Tamaño | Campo | Descripción |
|---|---|---|---|
| 0 | 1 byte | Delimitador de inicio | `0x7E` |
| 1–2 | 2 bytes | Longitud | Cantidad de bytes del campo «Datos de la trama». |
| 3 | 1 byte | Tipo API | **`0x90`** |
| 4–11 | 8 bytes | Dirección de origen | MAC del XBee que envió el contenido. |
| 12–13 | 2 bytes | Reservado | Normalmente `0xFFFE`. |
| 14 | 1 byte | Opciones de recepción | Indican características del paquete recibido. |
| 15–n | Variable | Datos recibidos | Contenido recibido por radio. |
| n + 1 | 1 byte | Checksum | Comprobación de integridad. |


### Las opciones de recepción combinan según el posicionamiento de sus bits:

| Bit o bits | Valor | Significado |
|---|---|---|
| 0 | `0x01` | Se envió una confirmación de radio (ACK). |
| 1 | `0x02` | El paquete se recibió como broadcast. |
| 2–5 | Reservados | Sin uso en esta descripción. |
| 6–7 | `00`, `01`, `10` o `11` |b’00 = invalid option,                                                                                                                                 b’01 = Point-multipoint [0x40],                                                                                                                  b’10 = Directed Broadcast [0x80],                                                                                                              b’11 = DigiMesh [0xC0]
 

Estos valores pueden combinarse. Por ejemplo, **`0xC1 = 0xC0 + 0x01`** indica DigiMesh y confirmación de radio. Ese ACK corresponde al enlace entre radios.

Para el envío anterior, el equipo receptor recibe esta trama, que reproduce el ejemplo `0x90` de la captura:

```text
7E 00 12 90 00 13 A2 00 41 AE B5 4E FF FE C1 54 78 44 61 74 61 C4
```

| Campo | Valor | Interpretación |
|---|---|---|
| Delimitador de inicio | `7E` | Comienza una trama API. |
| Longitud | `00 12` | Hay 18 bytes en «Datos de la trama». |
| Tipo API | **`90`** | Aviso de datos recibidos. |
| Dirección de origen | `00 13 A2 00 41 AE B5 4E` | MAC del emisor. |
| Reservado | `FF FE` | Campo sin uso. |
| Opciones de recepción | `C1` | DigiMesh con ACK. |
| Datos recibidos | `54 78 44 61 74 61` | Texto `TxData`. |
| Checksum | `C4` | Comprobación de integridad. |

En ambos formatos, la longitud cuenta únicamente los bytes de «Datos de la trama», desde el identificador API hasta el último byte de contenido. El checksum se calcula como `0xFF - (suma de esos bytes & 0xFF)`. Así se obtienen `0x91` para el ejemplo `0x10` y `0xC4` para el ejemplo `0x90`.

**La `0x10` se construye para ordenar un envío y la `0x90` se genera para informar una recepción.** Los radios transportan el contenido en paquetes RF y cada XBee utiliza su configuración `AP` para intercambiarlo con su equipo por el puerto serial.

En nuestro montaje, el XBee de la ESP32 está en `AP=0`: la ESP32 escribe directamente el contenido y el XBee de la Raspberry genera la `0x90` al recibirlo. Si el envío del nodo es broadcast, la estructura `0x90` se mantiene y sus opciones indican broadcast mediante el bit 1.

<a id="seccion-3-4"></a>
### 3.4. Envío por defecto a la red

Con `AP=0` y los valores de fábrica del XBee-PRO 900HP, `DH=0` y `DL=FFFF`, el destino es **broadcast**: los datos se envían a todos los dispositivos de la red. La Raspberry puede recibirlos sin que se configure su MAC como destino; los demás nodos también pueden recibirlos.

Para dirigir los mensajes exclusivamente al XBee de la Raspberry, en cada nodo se configura `DH` con el `SH` de ese XBee y `DL` con su `SL`. Ese cambio es opcional si se mantiene el envío por broadcast.

Referencia: [Digi — formato y tipos de tramas API](https://docs.digi.com/resources/documentation/digidocs/90002173/reference/r_api_frame_format_900hp.htm),  [XBee-PRO_900HP_XSC_RF_Modules.pdf](https://www.digi.com/resources/documentation/digidocs/pdfs/90002173.pdf), páginas 69 y 86–87.

<a id="seccion-3-5"></a>
### 3.5. Solicitud NI

La Raspberry obtiene la MAC del emisor en la `0x90` y, si aún no conoce su `NI` (nombre del XBee), lo consulta con una `0x17`. El XBee del nodo responde por radio y el XBee local entrega el resultado en una `0x97`. La ESP32 no interviene y la recepción de mediciones continúa.

```mermaid
sequenceDiagram
    participant R as Raspberry
    participant L as XBee local
    participant N as XBee del nodo
    N->>L: Medición por radio
    L->>R: 0x90 con MAC y medición
    R->>L: 0x17 para consultar NI de esa MAC
    L->>N: Consulta NI por radio
    N->>L: Respuesta con su NI
    L->>R: 0x97 con el resultado
```

<a id="seccion-4"></a>
## 4 Envío y recepción de datos: ESP32 y Raspberry Pi
Al iniciar, el ESP32 solicita una referencia horaria a la Raspberry Pi, permitiéndole asignar una marca temporal a sus mediciones. Cada medición se almacena en la memoria flash del ESP32 mediante LittleFS antes de ser transmitida por XBee.

La Raspberry Pi recibe la medición, la guarda en el archivo CSV diario correspondiente al nodo y envía una confirmación de recepción (ACK), junto con una referencia horaria actualizada.

Una vez recibido el ACK, el ESP32 elimina la medición de su respaldo local. Si no recibe la confirmación, conserva la medición y vuelve a intentar su transmisión. El identificador único de cada medición permite evitar duplicados.

### Diagrama de comunicación

```mermaid
sequenceDiagram
    participant E as ESP32
    participant R as Raspberry Pi

    E->>R: Solicitud de hora
    R-->>E: Referencia horaria

    Note over E: Medición y respaldo en LittleFS
    E->>R: Medición + código + ID + marca temporal
    Note over R: Guardado en CSV diario del nodo
    R-->>E: ACK + hora actualizada
    Note over E: Eliminación de la medición confirmada
```