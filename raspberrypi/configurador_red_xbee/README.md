# Configurador de red XBee

Herramienta del Grupo G-LIMA para configurar y comprobar los radios XBee-PRO 900HP DigiMesh de CornareSAT. Desde un radio conectado por USB, puedes revisar la red, detectar nodos y ajustar los radios locales o remotos.

## Índice

- [1. Funcionamiento general](#funcionamiento-general)
- [2. Puesta en marcha](#puesta-en-marcha)
- [3. Modos del XBee](#modos-del-xbee)
- [4. Comandos AT locales y remotos](#comandos-at-locales-y-remotos)
- [5. Parámetros de la red](#parametros-de-la-red)
- [6. Uso del menú](#uso-del-menu)

<a id="funcionamiento-general"></a>
## 1. Funcionamiento general

El configurador se comunica por el puerto serial con el XBee conectado al equipo mediante un adaptador USB–UART. Envía comandos AT para consultar o modificar los parámetros de ese radio. En una operación remota, el XBee local transmite la orden por radio al módulo elegido y devuelve su respuesta al configurador.

![Esquema de las interfaces UART de dos módulos XBee y su enlace por radio](imagenes/01_enlace_uart.png)

*El equipo se comunica con su XBee por UART. Los dos XBee se comunican por radio. Fuente: manual Digi 90002173, p. 38.*

<a id="puesta-en-marcha"></a>
## 2. Puesta en marcha

1. Conecta el XBee local mediante su adaptador USB–UART. Si `main.service` está usando ese puerto en la Raspberry Pi, detenlo temporalmente con `sudo systemctl stop main.service`.
2. Entra en la carpeta de este README y ejecuta el programa con el entorno `venv` de CornareSAT. Si falta la dependencia serial, instálala en ese entorno con `python3 -m pip install pyserial`.

   ```bash
   source /home/pi/cornareSAT/venv/bin/activate
   python3 configurador_red_xbee.py
   ```

3. Elige **1** o pulsa Enter para usar el receptor `/dev/xbee`. Para un adaptador XBee adicional, elige su puerto en la lista. El configurador usa **9600 baudios** en este montaje.
4. Al terminar, sal con **0** y, si detuviste el servicio, vuelve a iniciarlo con `sudo systemctl start main.service`.

<a id="modos-del-xbee"></a>
## 3. Modos del XBee

El parámetro `AP` define cómo se intercambian los datos por la UART entre cada XBee y el equipo al que está conectado.

| Modo | Qué pasa por el puerto serial |
| --- | --- |
| **`AP=0` · Transparente** | El equipo escribe datos directamente, como un mensaje JSON. El XBee los transmite al destino configurado en `DH` y `DL`. Al recibir datos por radio, entrega su contenido por la UART. |
| **`AP=1` · API sin escapes** | El equipo intercambia tramas binarias. El tipo de trama indica si contiene datos recibidos, una orden AT o una respuesta del radio, entre otros mensajes. |
| **`AP=2` · API con escapes** | Usa los mismos tipos de trama y codifica ciertos bytes con secuencias de escape para distinguirlos del delimitador de inicio y de otros bytes reservados. |

En CornareSAT, el ESP32 escribe el JSON directamente en su XBee transparente. El XBee de la Raspberry Pi, en `AP=1` y `AO=0`, entrega a Python una trama `0x90` que incluye el JSON y la MAC del emisor. Ambos modos conviven en la misma red DigiMesh.

![Ejemplo de codificación de un byte reservado en modo API con escapes](imagenes/06_escapes_api.png)

*En `AP=2`, el primer `0x7E` marca el inicio de la trama y el byte `0x11` del ejemplo viaja como `0x7D 0x31`. Manual Digi 90002173, p. 117.*

**Modo comando.** Es un estado temporal disponible por UART desde cualquiera de los tres modos. Para entrar, envía `+++` sin pulsar Enter y respeta el tiempo de guarda `GT` antes y después de la secuencia. El XBee responde `OK` y queda listo para recibir comandos AT en texto. `ATCN` cierra la sesión y el radio vuelve a operar según su valor de `AP`.

<a id="comandos-at-locales-y-remotos"></a>
## 4. Comandos AT locales y remotos

Los comandos AT permiten consultar o cambiar parámetros como el nombre `NI` y ejecutar acciones como descubrir nodos con `ND`. El radio que ejecuta el comando determina si el AT es local o remoto.

### AT local

El comando lo ejecuta **el XBee conectado por USB–UART**. Para leer o modificar sus parámetros, el configurador usa el modo comando. En texto, se escribe `AT` seguido de dos caracteres y, si se cambia un parámetro, del nuevo valor. Cada línea termina con un retorno de carro (`\r` o `<CR>`). Los valores numéricos se escriben en hexadecimal.

![Sintaxis de un comando AT en texto y posición del parámetro opcional](imagenes/04_sintaxis_at.png)

*El espacio antes del valor es opcional. Manual Digi 90002173, p. 51.*

| Ejemplo | Qué hace en el XBee conectado |
| --- | --- |
| `ATNI` | Consulta el nombre actual. |
| `ATNINODO1` | Escribe `NODO1` como nombre del radio. |
| `ATAC` | Aplica los cambios de configuración pendientes. |
| `ATWR` | Guarda la configuración en memoria no volátil para conservarla al apagar el módulo. |

En **modo API**, el configurador también puede enviar comandos al XBee local. Por ejemplo, el descubrimiento envía `ND` en una trama `0x08`. El radio local busca por radio y reporta los nodos que responden en tramas `0x88`. El menú muestra su `NI`, MAC y el RSSI cuando está disponible.

![Solicitud y respuesta AT local en el puerto serial](imagenes/07_intercambio_at_local.png)

*El XBee conectado recibe la solicitud y entrega la respuesta `0x88` por UART. La solicitud `0x09` de la figura permite dejar cambios pendientes de aplicar. Manual Digi 90002173, p. 119.*

### AT remoto

El comando lo ejecuta **otro XBee de la red**. Para enviar el comando, el configurador necesita que el XBee conectado esté en `AP=1` o `AP=2`.

1. El configurador envía una trama `0x17` al XBee local con la MAC del nodo y el comando `NI`.
2. El XBee local envía la solicitud por radio. El XBee del nodo consulta su nombre y devuelve el resultado por radio.
3. El XBee local entrega al configurador una trama `0x97` con la MAC del nodo, el estado del comando y el `NI` devuelto si la consulta fue exitosa.

![Solicitud y respuesta de un comando AT remoto en la interfaz serial del XBee local](imagenes/09_intercambio_at_remoto.png)

*Las flechas de la figura corresponden a la UART del XBee local. El intercambio con el otro módulo ocurre por radio. Manual Digi 90002173, p. 119.*

El XBee del nodo puede responder a la consulta por radio con `AP=0` y conservar su conexión transparente con el ESP32. Para cambiar su nombre, el configurador envía `NI` con el valor nuevo, lo guarda con `WR` y lo aplica con `AC` en el mismo nodo.

<a id="parametros-de-la-red"></a>
## 5. Parámetros de la red

| Parámetro | Uso en CornareSAT |
| --- | --- |
| `ID` | Identifica la red. Asigna el mismo `ID` al receptor y a los nodos que deban comunicarse con él. |
| `NI` | Nombre del radio. Asigna un nombre distinto a cada nodo para reconocerlo en el menú. |
| `AP` | Formato del puerto serial. Usa `AP=1` en el XBee de la Raspberry Pi y `AP=0` en el del ESP32. |
| `CE` | Parámetro de rol del radio. En el montaje del proyecto se usa `CE=1` en el receptor y `CE=0` en los nodos. |
| `DH` / `DL` | Dos partes de la dirección a la que el XBee del nodo envía sus mediciones en modo transparente. |

### Destino de las mediciones

La opción **6. Configurar envío a la red** indica a quién enviará sus mediciones el XBee del ESP32 (`AP=0`). Puedes dirigirlas a toda la red o a un receptor específico.

| Selección dentro de la opción 6 | Quién puede recibir la medición | Qué se guarda en el nodo |
| --- | --- | --- |
| **1. Broadcast (difusión)** | Los radios alcanzables de la misma red. | `DH=0` y `DL=FFFF`, la dirección de difusión. |
| **2. Unicast a la MAC del XBee receptor** | El XBee elegido como receptor es el único destinatario. | En `DH` y `DL` se copian `SH` y `SL`, las dos partes de la MAC del receptor. |

Si dos Raspberry Pi tienen radios en la misma red, **en difusión** ambas pueden recibir la misma medición. **En envío directo**, el nodo dirige la medición a la Raspberry Pi cuyo XBee quedó como destino. [Manual Digi, p. 69](https://docs.digi.com/resources/documentation/digidocs/pdfs/90002173.pdf#page=69)

Para configurarlo, conecta el XBee receptor en `AP=1` y abre la opción **6**. El programa da prioridad al receptor de `/dev/xbee`, busca los nodos `AP=0` de su red y, si encuentra varios, te pide que elijas uno. Antes de seleccionar el destino, puedes ver en pantalla la dirección actual del nodo y la MAC del receptor.

Al elegir **1** o **2**, el configurador aplica, verifica y guarda `DH` y `DL` en el XBee del nodo. Usa el enlace por radio para un nodo remoto o la conexión USB si el nodo también está conectado al equipo.

<a id="uso-del-menu"></a>
## 6. Uso del menú

| Opción | Cuándo usarla |
| --- | --- |
| **1. Leer configuración local** | Para identificar el radio conectado y comprobar sus valores antes de cambiarlos. |
| **2. Configurar ID, AP, CE y NI** | Para preparar el XBee conectado como receptor o nodo. |
| **3. Descubrir módulos** | Para ver los radios que responden en la red y comprobar que responden por radio. |
| **4. Mostrar registro** | Para revisar los módulos guardados en `/home/pi/datalogger/xbee_configurados.json`. |
| **5. Configurar a distancia** | Para modificar `ID`, `AP`, `CE` y `NI` de un nodo que responde por radio. Verifica su MAC antes de guardar. |
| **6. Configurar envío a la red** | Para elegir si un nodo `AP=0` envía por difusión o a la MAC del receptor `AP=1`. |
| **7. Cambiar puerto serial** | Para seleccionar otro XBee conectado al equipo. |

Para poner en marcha un enlace, configura el receptor y el nodo con el mismo `ID`, descubre el nodo desde el receptor y comprueba su `NI` y MAC. Si ese nodo debe enviar a un receptor concreto, configura su destino por *unicast* con la opción **6**. Después, comprueba la llegada de las mediciones con CornareSAT.

## Documentación relacionada

- [README general del proyecto](../../README.md)
- [Recepción y publicación de datos en CornareSAT](../CornareSAT_modular/README.md)
- [Firmware del nodo ESP32](../../esp32_xbee/README.md)
- [Manual de Digi XBee-PRO 900HP](../../recursos_adicionales/Datasheets/XBee-PRO_900HP_XSC_RF_Modules.pdf) y [origen de las figuras](imagenes/origen_figuras.json)
