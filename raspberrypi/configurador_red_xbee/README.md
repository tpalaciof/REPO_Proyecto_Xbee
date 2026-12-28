# Configurador de red XBee

Herramienta del Grupo G-LIMA para configurar y comprobar los radios XBee-PRO 900HP DigiMesh de CornareSAT. Desde un radio conectado por USB, puedes revisar la red, detectar nodos y ajustar los radios locales o remotos.

## Índice

- [1. Funcionamiento general](#funcionamiento-general)
- [2. Puesta en marcha](#puesta-en-marcha)
- [3. Parámetros de la red](#parametros-de-la-red)
- [4. Uso del menú](#uso-del-menu)

<a id="funcionamiento-general"></a>
## 1. Funcionamiento general

El configurador se comunica por el puerto serial con el XBee conectado al equipo mediante un adaptador USB–UART. Envía comandos AT para consultar o modificar los parámetros de ese radio. En una operación remota, el XBee local transmite la orden por radio al módulo elegido y devuelve su respuesta al configurador.

![Esquema de las interfaces UART de dos módulos XBee y su enlace por radio](imagenes/01_enlace_uart.png)

*El equipo se comunica con su XBee por UART. Los dos XBee se comunican por radio. Fuente: manual Digi 90002173, p. 38.*

El descubrimiento consulta qué radios responden en la red y muestra su nombre `NI`, dirección MAC y el RSSI cuando la respuesta incluye ese dato. Para descubrir nodos o configurarlos a distancia, el radio conectado al equipo debe operar en modo API (`AP=1` o `AP=2`).

![Solicitud y respuesta de un comando AT remoto en la interfaz serial del XBee local](imagenes/09_intercambio_at_remoto.png)

*El configurador envía una solicitud AT remota y recibe la respuesta por la interfaz del radio local. Fuente: manual Digi 90002173, p. 119.*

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

<a id="parametros-de-la-red"></a>
## 3. Parámetros de la red

| Parámetro | Uso en CornareSAT |
| --- | --- |
| `ID` | Identifica la red. Asigna el mismo `ID` al receptor y a los nodos que deban comunicarse con él. |
| `NI` | Nombre del radio. Asigna un nombre distinto a cada nodo para reconocerlo en el menú. |
| `AP` | Formato del puerto serial. Usa `AP=1` (API sin escapes) en el XBee de la Raspberry Pi y `AP=0` (transparente) en el del ESP32. |
| `CE` | Parámetro de rol del radio. En el montaje del proyecto se usa `CE=1` en el receptor y `CE=0` en los nodos. |
| `DH` / `DL` | Destino de los mensajes del nodo. Para envío directo (*unicast*), corresponden a `SH` / `SL` de la MAC del receptor. Para difusión (*broadcast*), se usan `0` y `FFFF`. |

<a id="uso-del-menu"></a>
## 4. Uso del menú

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
