# ESP32_XBee_modular

Firmware de los nodos remotos de CornareSAT. Cada ESP32 lee los sensores habilitados, guarda las mediciones en su memoria flash y las transmite por XBee a la Raspberry Pi. La estación central registra cada lectura y devuelve una confirmación (`ACK`).

## Índice

- [Puesta en marcha](#puesta-en-marcha)
- [Parámetros del nodo](#parametros-del-nodo)
- [Sincronización, mensajes y respaldo](#sincronizacion-mensajes-y-respaldo)
- [Monitor serial y diagnóstico](#monitor-serial-y-diagnostico)
- [Organización del código](#organizacion-del-codigo)

<a id="puesta-en-marcha"></a>
## 1. Puesta en marcha

1. Abre `esp32_xbee/ESP32_XBee_modular/` como proyecto de PlatformIO. El archivo [platformio.ini](ESP32_XBee_modular/platformio.ini) declara `esp32doit-devkit-v1` con el framework Arduino.
2. Edita [src/configuracion.h](ESP32_XBee_modular/src/configuracion.h) con el código del nodo, los sensores instalados y el intervalo de medición.
3. Configura los radios en la misma red `ID`. El radio del ESP32 usa `AP=0` en modo transparente, y el de la Raspberry Pi usa `AP=1` y `AO=0` para entregar tramas `0x90`. En este montaje las UART funcionan a **9600 baudios y 8N1**. Para configurar el destino y comprobar la red, consulta el [README del configurador XBee](../raspberrypi/configurador_red_xbee/README.md).
4. Conecta el ESP32 por USB, cierra cualquier monitor abierto en ese puerto y carga el firmware desde la terminal de PlatformIO. Sustituye `COM12` por el puerto del ESP32.

```bash
pio run -t upload --upload-port COM12
pio device monitor --port COM12 --baud 115200 --echo
```

El monitor USB funciona a **115200 baudios**. Para recibir y confirmar las mediciones, la Raspberry Pi debe ejecutar CornareSAT con `XBEE` habilitado. [README de CornareSAT modular](../raspberrypi/CornareSAT_modular/README.md)

<a id="parametros-del-nodo"></a>
## 2. Parámetros del nodo

El firmware publicado está configurado para un nodo de lluvia. Los cambios en `configuracion.h` se aplican al recompilar y cargar el firmware.

```cpp
const char CODIGO_ESTACION[] = "667";
const bool LEVEL = false;
const bool RAIN = true;
const unsigned long FRECUENCIA_ENVIO_MS = 5000;
const unsigned long ESPERA_RG15_MS = 1000;
```

| Parámetro | Qué controla |
| --- | --- |
| `CODIGO_ESTACION` | Código asignado al punto de medición. Se envía como texto en el campo `codigo`. |
| `LEVEL` | Con `true`, lee el MB7388 analógico. Con `false`, se omite la lectura de nivel. |
| `RAIN` | Con `true`, consulta el RG-15. Con `false`, se omite la lectura de lluvia. |
| `FRECUENCIA_ENVIO_MS` | Intervalo para iniciar el ciclo de medición. `5000` equivale a 5 segundos. |
| `ESPERA_RG15_MS` | Tiempo máximo de espera para una respuesta válida del RG-15. |

Para un nodo de nivel, usa `LEVEL = true` y `RAIN = false`. Si instalas ambos sensores, habilita ambos. El intervalo de medición se configura en milisegundos y el reintento XBee se maneja por separado.

### Pines de la tarjeta GW rev. 1.2

| Dispositivo | Pines del ESP32 en el firmware |
| --- | --- |
| MB7388 analógico | `GPIO15` (`AN0`) |
| RG-15, UART 1 | RX `GPIO19` y TX `GPIO18` |
| XBee, UART 2 | RX `GPIO16`, TX `GPIO17` y `SLEEP` en `GPIO23` |

Los pines anteriores corresponden a la configuración de la tarjeta del proyecto. [Esquemas y manuales](../recursos_adicionales/Datasheets/)

El campo `nivel` contiene la distancia medida por el MB7388 en milímetros. El firmware devuelve `-888.8` si la lectura está fuera del rango previsto. `precipitacion` contiene la lluvia adicional (`Acc`) reportada por el RG-15 en milímetros. Si vence la espera sin una respuesta válida, el valor es `-999`.

<a id="sincronizacion-mensajes-y-respaldo"></a>
## 3. Sincronización, mensajes y respaldo

```mermaid
sequenceDiagram
    participant E as ESP32
    participant R as Raspberry Pi
    E->>R: Solicitud de hora
    R-->>E: Hora en milisegundos Unix
    Note over E: Guarda la medición en LittleFS
    E->>R: Medición con código, ID y ts
    Note over R: Registra la lectura en el CSV
    R-->>E: ACK con el mismo ID y la hora
    Note over E: Retira la lectura confirmada
```

En el enlace XBee, cada línea es un objeto JSON independiente terminado con un salto de línea. El ESP32 envía una solicitud de hora al arrancar y la Raspberry Pi responde con su hora.

```jsonl
{"pedir":"hora"}
{"hora":1797538800000}
```

Una medición lleva `nivel` o `precipitacion`, el código de estación, el identificador de la lectura y `ts`, la marca Unix en milisegundos que calcula el nodo. La Raspberry Pi usa el ID para reconocer retransmisiones.

```jsonl
{"nivel":500,"codigo":"667","id":"00123457-00000001","ts":1797538805000}
{"precipitacion":2.4,"codigo":"667","id":"00123457-00000002","ts":1797538810000}
```

Una vez guardada la primera lectura del ejemplo, la Raspberry Pi responde con este `ACK`. El ESP32 comprueba el ID y usa la hora de la respuesta para ajustar su reloj.

```json
{"ack":"00123457-00000001","hora":1797538805300}
```

### Qué pasa si se cae el enlace

- El ESP32 guarda cada lectura en LittleFS antes de enviarla. Mientras espera el `ACK`, reintenta la misma trama aproximadamente cada 3 segundos.
- Si arranca sin hora válida, registra el tiempo transcurrido desde ese arranque. Al sincronizarse en ese mismo arranque, convierte esas lecturas en fechas Unix y empieza a transmitirlas.
- Si se reinicia antes de obtener esa primera referencia, los CSV de ese arranque siguen disponibles con `VER`. El envío automático omite ese lote porque falta su archivo `.hora`.
- Los respaldos se guardan en `/littlefs/xbee` en archivos CSV de hasta 128 lecturas. La reserva de 32 KiB deja margen para gestionar la cola y guardar la referencia horaria.

<a id="monitor-serial-y-diagnostico"></a>
## 4. Monitor serial y diagnóstico

| Mensaje | Cómo interpretarlo |
| --- | --- |
| `[GUARDADA]` | La medición quedó escrita en LittleFS. |
| `[XBEE]` | El ESP32 intentó enviar la trama. Si se repite el mismo ID, sigue esperando su confirmación. |
| `[PENDIENTE]` | Lectura incluida en la consulta `VER`. `ts: null` indica que aún carece de referencia horaria y `contador_ms` muestra el tiempo desde el arranque. |

Escribe el comando en el monitor y pulsa Enter.

| Comando | Función |
| --- | --- |
| `VER` | Lista los registros pendientes y muestra cuántos se consultaron. |
| `MEMORIA` | Informa el espacio total, usado y libre en LittleFS y cuánto queda disponible para nuevas lecturas después de descontar la reserva. |
| `BORRAR` | Abre una solicitud de borrado de los CSV pendientes del ESP32. |
| `CONFIRMAR` | Ejecuta el borrado si se envía dentro de los 30 segundos siguientes a `BORRAR`. Un comando distinto cancela la solicitud anterior. |

El borrado manual es irreversible para los datos pendientes del nodo. Afecta los CSV de LittleFS y conserva las referencias horarias y el histórico que ya se guardó en la Raspberry Pi.

### Prueba de extremo a extremo

1. En un montaje de pruebas, deja el ESP32 encendido con la recepción de la Raspberry Pi desactivada. Espera un ciclo de medición y usa `VER` para comprobar el respaldo.
2. Activa la recepción. Tras sincronizarse, el nodo debe mostrar `[XBEE]` con el ID de la lectura. Comprueba que la lectura aparezca en el CSV del nodo en la Raspberry Pi.
3. Vuelve a ejecutar `VER`. Una vez procesado el `ACK`, el ID confirmado debe desaparecer del respaldo. Si se repite el mismo ID sin avanzar, comprueba el registro y la respuesta de la Raspberry Pi.

<a id="organizacion-del-codigo"></a>
## 5. Organización del código

| Archivo | Responsabilidad |
| --- | --- |
| [main.cpp](ESP32_XBee_modular/src/main.cpp) | Inicializa el nodo y coordina la atención de sensores, XBee y monitor serial. |
| [configuracion.h](ESP32_XBee_modular/src/configuracion.h) | Reúne el código de estación, los sensores habilitados, la temporización y los pines. |
| [sensores.cpp](ESP32_XBee_modular/src/modules/sensores.cpp) | Lee el MB7388 y consulta el RG-15. |
| [xbee.cpp](ESP32_XBee_modular/src/modules/xbee.cpp) | Sincroniza la hora, transmite las lecturas y procesa los ACK. |
| [respaldo.cpp](ESP32_XBee_modular/src/modules/respaldo.cpp) | Gestiona LittleFS, los archivos de lecturas y la retirada de pendientes confirmados. |
| [monitorSerial.cpp](ESP32_XBee_modular/src/modules/monitorSerial.cpp) | Muestra las lecturas y atiende los comandos por USB. |

## Documentación relacionada

- Configuración general y puesta en marcha del sistema. [README principal](../README.md)
- Recepción, registro y publicación MQTT en la Raspberry Pi. [README de CornareSAT modular](../raspberrypi/CornareSAT_modular/README.md)
- Parámetros de radio, descubrimiento de nodos y diagnóstico de red. [README del configurador XBee](../raspberrypi/configurador_red_xbee/README.md)
- Opciones de carga y del monitor serial. [Documentación de PlatformIO CLI](https://docs.platformio.org/en/latest/core/userguide/)
