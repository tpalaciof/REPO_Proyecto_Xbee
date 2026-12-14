from datetime import datetime
import json
import logging
import os
import threading
import time
import loggingTelegraf as lt
from interpretarTramasXbee import contextoNodo
from configuracion import CONFIGURACION
LOG = logging.getLogger("PythonLogger")
import csvwritingv2 as csvwriting
from modules.registros import obtenerPendiente

def formatearTramaNivel(registro):
    """Las mediciones conservan las tres claves que utiliza nivel.py."""
    datos = registro['datos']
    if registro['tipo'] == 'xbee':
        nivel = datos['trama_json']['nivel']
        codigo = datos['trama_json']['codigo']
    else:
        nivel = datos['nivel']
        codigo = CONFIGURACION['codigo']
    # El registro XBee ya trae la hora de medición o el cierre de su intervalo.
    # Los respaldos ya guardados se reenvían conservando su fecha registrada.
    fecha = datetime.fromtimestamp(registro['ts'] / 1000.0, CONFIGURACION['zona_horaria'])
    return {'nivel': nivel, 'fecha': fecha.strftime('%Y-%m-%d %H:%M'), 'codigo': codigo}


def formatearTramaLluvia(registro):
    datos = registro['datos']
    if registro['tipo'] == 'xbee':
        precipitacion = datos['trama_json']['precipitacion']
        codigo = datos['trama_json']['codigo']
    else:
        precipitacion = datos['precipitacion']
        codigo = CONFIGURACION['codigo']
    fecha = datetime.fromtimestamp(registro['ts'] / 1000, CONFIGURACION['zona_horaria'])
    return {'precipitacion': precipitacion, 'fecha': fecha.strftime('%Y-%m-%d %H:%M'),
            'codigo': codigo}


def formatearMedicion(registro):
    datos = registro['datos']['trama_json'] if registro['tipo'] == 'xbee' else registro['datos']
    if 'precipitacion' not in datos:
        return formatearTramaNivel(registro)
    return formatearTramaLluvia(registro)

def contextoMedicion(trama):
    codigo = trama.get('codigo') if isinstance(trama, dict) else None
    if codigo == lt.codigo:
        return {}  # Medición local: conserva metadatos de settings.json.
    return contextoNodo(codigo=codigo)


# *************************** MQTT Y RESPALDO ********************* #

def on_connect(client, userdata, flags, rc, properties):
    if rc == 0:
        client.subscribe("sensor/" + CONFIGURACION['codigo'])
        LOG.info("client is connected")
    else:
        LOG.warning('Falla de conexión por código %s', rc)


def on_message(client, userdata, message):
    try:
        payload = message.payload.decode()
        data = json.loads(payload)
        if isinstance(data, dict) and "type" in data:
            if data["type"] == "saved":
                LOG.info("data saved %s", data)
            else:
                LOG.warning('broker falló en responder: %s', message.topic)
    except (UnicodeDecodeError, ValueError):
        LOG.warning("Respuesta no válida del broker en %s", message.topic)


def tarea_salida(finalizar, colas):
    import paho.mqtt.client as mqtt
    from dotenv import load_dotenv

    logger = LOG

    '''
    Load credentials to connect to broker MQTT
    '''
    load_dotenv(CONFIGURACION['credenciales'])
    user = os.getenv('USERNAME')
    password = os.getenv('PASSWORD')
    host = os.getenv('HOST')
    port = int(os.getenv('PORT') or 1883)

    turno = 0
    salidaDisponible = True
    timeout = CONFIGURACION['timeout_mqtt']
    reintento = CONFIGURACION['reintento_mqtt']
    porConfirmar = []
    proximoReenvio = 0.0
    client = None
    loopIniciado = False

    carpeta_csv = CONFIGURACION['carpeta_csv']
    nombresPendientes = {}
    registroNodos = None
    try:
        registroNodos = csvwriting.cargarRegistroNodos(carpeta_csv)
    except (OSError, ValueError) as error:
        logger.warning('No se pudo cargar el registro XBee. Se usará sin_identificar: %s', error)
    nombresPorMac = registroNodos['nombres'] if registroNodos is not None else None
    configuracion_csv = {**CONFIGURACION, 'nombres_nodos': nombresPorMac}
    memoria_xbee = None
    if CONFIGURACION['H_XBEE']:
        from modules import recepcion_Xbee
        memoria_xbee = recepcion_Xbee.iniciarRecepcion(configuracion_csv)

    try:
        if registroNodos is not None:
            csvwriting.migrarRespaldosAnteriores(carpeta_csv, nombresPorMac)
    except OSError as error:
        logger.warning('No se completó la reubicación de archivos anteriores: %s', error)

    '''
    Connect to database
    '''
    try:
        if not host:
            raise ConnectionError("Falta HOST en el archivo .env")
        client = mqtt.Client(client_id=CONFIGURACION['codigo'], callback_api_version=mqtt.CallbackAPIVersion.VERSION2)
        client.on_connect = on_connect
        client.on_message = on_message
        client.connect_timeout = timeout
        client.reconnect_delay_set(min_delay=1, max_delay=30)
        client.max_inflight_messages_set(16)
        client.max_queued_messages_set(32)
        if os.getenv('MQTT_TLS', '1').lower() not in ('0', 'false', 'no'):
            client.tls_set(cert_reqs=mqtt.ssl.CERT_NONE)
            client.tls_insecure_set(True)
        client.username_pw_set(username=user, password=password)
        # DNS, TCP y TLS se resuelven en el hilo de Paho, fuera de este bucle.
        client.connect_async(host, port, 60)
        if client.loop_start() != mqtt.MQTT_ERR_SUCCESS:
            raise OSError("No se pudo iniciar el hilo MQTT")
        loopIniciado = True
    except (OSError, ValueError, RuntimeError) as error:
        logger.warning("MQTT no disponible; se conservan los datos localmente: %s", error)

    def enviar(trama, registro=None, respaldo=None):
        '''
        Conform the frame to write on database and file
        '''
        #print(data)
        informacion = client.publish("estacion", json.dumps(
            trama, separators=(',', ':'), allow_nan=False
        ), qos=1)
        if informacion.rc != mqtt.MQTT_ERR_SUCCESS:
            raise ConnectionError("El cliente MQTT no aceptó la publicación")
        porConfirmar.append({
            'informacion': informacion,
            'limite': time.monotonic() + timeout,
            'registro': registro,
            'trama': trama,
            'respaldo': respaldo,
        })

    '''
    Main loop
    '''
    try:
        while (not finalizar.is_set() or porConfirmar or nombresPendientes
               or any(not colas[tipo].empty() for tipo in ('local', 'xbee', 'identificacion'))):
            ahora = time.monotonic()

            # Revisa las confirmaciones de las publicaciones anteriores.
            for envio in porConfirmar[:]:
                registro = envio['registro']
                trama = envio['trama']
                respaldo = envio['respaldo']
                try:
                    confirmado = envio['informacion'].is_published()
                except (ValueError, RuntimeError):
                    confirmado = False
                if confirmado:
                    if respaldo is not None:
                        try:
                            csvwriting.confirmarRespaldo(*respaldo)
                        except (OSError, ValueError) as error:
                            logger.warning("No se pudo actualizar el respaldo; se conserva: %s", error, extra=contextoMedicion(trama))
                            proximoReenvio = ahora + reintento
                    porConfirmar.remove(envio)
                elif ahora >= envio['limite'] or client is None or not client.is_connected():
                    if respaldo is None:
                        csvwriting.guardarRespaldoNivel(configuracion_csv, registro, trama)
                    proximoReenvio = ahora + reintento
                    porConfirmar.remove(envio)
                    logger.warning("Envío MQTT sin confirmar; el dato queda respaldado.", extra=contextoMedicion(trama))

            reenvioEnCurso = any(envio['respaldo'] is not None for envio in porConfirmar)

            # Un reenvío pendiente conserva su ruta hasta resolver la confirmación.
            if nombresPendientes and not reenvioEnCurso:
                for mac, ni in nombresPendientes.items():
                    try:
                        if csvwriting.registrarNiNodo(carpeta_csv, registroNodos, mac, ni):
                            logger.info('Nodo XBee %s usa la carpeta %s', mac, ni, extra=contextoNodo(mac))
                    except (OSError, ValueError) as error:
                        logger.warning('No se aplicó el NI %r del nodo %s: %s', ni, mac, error,
                                       extra=contextoNodo(mac))
                nombresPendientes.clear()

            # Procesa una medición nueva.
            registro = obtenerPendiente(colas, dar_turno_remoto=(turno % 4 == 3))
            if registro is not None and registro['tipo'] == 'xbee':
                mac = registro['origen']
                medicion = registro['datos']['trama_json']
                try:
                    salidas = recepcion_Xbee.guardarLectura(memoria_xbee, mac, medicion, formatearMedicion)
                    colas['ack_xbee'].put((mac, medicion['id']))  # El CSV ya está guardado.
                    for remoto in salidas:
                        if salidaDisponible:
                            try:
                                print(json.dumps(formatearMedicion(remoto), separators=(',', ':')), flush=True)
                            except OSError:
                                salidaDisponible = False
                except (OSError, ValueError) as error:
                    logger.warning('No se guardó la medición XBee; se conserva en el ESP32: %s',
                                   error, extra=contextoNodo(mac))
                turno += 1
            elif registro is not None:
                if registro['tipo'] == 'identificacion':
                    if registroNodos is not None:
                        nombresPendientes[registro['origen']] = registro['datos']['ni']
                    continue
                turno += 1
                trama = formatearMedicion(registro)
                csvwriting.guardarHistorico(configuracion_csv, registro, trama)
                # La terminal muestra la recepción sin esperar a DNS ni al PUBACK.
                if salidaDisponible:
                    try:
                        print(json.dumps(trama, separators=(',', ':'), allow_nan=False), flush=True)
                    except OSError:
                        logger.warning("Terminal no disponible; el envío y el respaldo continúan.")
                        salidaDisponible = False
                if client is not None and client.is_connected() and len(porConfirmar) < 16:
                    try:
                        enviar(trama, registro=registro)
                    except (OSError, ValueError, RuntimeError) as error:
                        logger.warning("No se pudo iniciar el envío MQTT: %s", error, extra=contextoMedicion(trama))
                        csvwriting.guardarRespaldoNivel(configuracion_csv, registro, trama)
                else:
                    csvwriting.guardarRespaldoNivel(configuracion_csv, registro, trama)

            # Solo un respaldo en vuelo; los datos nuevos conservan su prioridad.
            if (not finalizar.is_set() and client is not None and client.is_connected()
                    and not reenvioEnCurso and len(porConfirmar) < 16
                    and time.monotonic() >= proximoReenvio
                    and colas['local'].empty()):
                try:
                    respaldo = None
                    pendiente = csvwriting.leerPendienteRespaldo(carpeta_csv)
                    if pendiente is not None:
                        trama, respaldo = pendiente
                    else:
                        proximoReenvio = time.monotonic() + 0.25
                    if respaldo is not None:
                        enviar(trama, respaldo=respaldo)
                except (OSError, ValueError, RuntimeError) as error:
                    logger.warning("No se pudo reenviar el respaldo; se conserva: %s", error,
                                   extra=contextoMedicion(trama) if respaldo is not None else contextoNodo())
                    proximoReenvio = time.monotonic() + reintento
            if registro is None:
                time.sleep(0.01)
    finally:
        if client is not None:
            client.disconnect()
            if loopIniciado:
                # Una resolución DNS del sistema puede seguir esperando al salir.
                cierre = threading.Thread(target=client.loop_stop, daemon=True)
                cierre.start()
                cierre.join(timeout=min(0.5, timeout))



