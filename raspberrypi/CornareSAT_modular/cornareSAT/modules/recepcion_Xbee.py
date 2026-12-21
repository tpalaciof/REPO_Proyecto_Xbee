import logging
import math
import queue
import re
import json
from datetime import datetime, timedelta
from pathlib import Path

import csvwritingv2 as csvwriting

import interpretarTramasXbee as xbee
from configuracion import CONFIGURACION

LOG = logging.getLogger("PythonLogger")


def validarMedicion(trama):
    campo = 'nivel' if 'nivel' in trama else 'precipitacion'
    if set(trama) != {campo, 'codigo', 'id', 'ts'}:
        raise ValueError('Se esperan la medida, codigo, id y ts del ESP32')
    if not isinstance(trama['codigo'], str) or not re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9_.-]{0,63}', trama['codigo']):
        raise ValueError('Código de estación inválido')
    if not isinstance(trama['id'], str) or not re.fullmatch(r'[0-9A-F]{8}-[0-9A-F]{8}', trama['id']):
        raise ValueError('ID de lectura inválido')
    if type(trama['ts']) is not int or not 0 < trama['ts'] < 253402214400000:
        raise ValueError('Marca de tiempo inválida')
    if type(trama[campo]) not in (int, float) or not math.isfinite(trama[campo]):
        raise ValueError('Medida inválida')


def iniciarRecepcion(configuracion):
    # Solo diccionarios en memoria. El respaldo permanente es el CSV diario de siempre.
    return {'configuracion': configuracion, 'modas': {}, 'recibidos': {}}


def leerCsv(ruta):
    if ruta.is_file():
        with ruta.open('rb') as archivo:
            for linea in archivo:
                if linea.endswith(b'\n') and linea.strip():
                    fila = json.loads(linea)
                    if 'id' in fila and 'ts' in fila and 'conteos' not in fila:
                        yield fila


def directorioNodo(estado, mac):
    configuracion = estado['configuracion']
    return csvwriting._directorioNodo(Path(configuracion['carpeta_csv']), mac,
                                      configuracion['nombres_nodos'])


def finIntervalo(ts):
    intervalo = max(1, round(CONFIGURACION['intervalo'] * 1000))
    return (ts // intervalo + 1) * intervalo


def lecturasIntervalo(estado, mac, codigo, fin):
    intervalo = max(1, round(CONFIGURACION['intervalo'] * 1000))
    inicio = fin - intervalo
    zona = estado['configuracion']['zona_horaria']
    dia = datetime.fromtimestamp(inicio / 1000, zona).date()
    ultimo = datetime.fromtimestamp((fin - 1) / 1000, zona).date()
    valores = []
    carpeta = directorioNodo(estado, mac)
    while dia <= ultimo:
        for fila in leerCsv(carpeta / ('level' + str(dia) + '.csv')):
            if fila['codigo'] == codigo and inicio <= fila['ts'] < fin:
                valores.append((fila['nivel'], fila['ts']))
        dia += timedelta(days=1)
    return valores


def cargarModa(estado, mac, codigo):
    # Se reconstruye el intervalo abierto desde el último CSV, si hubo un reinicio.
    carpeta = directorioNodo(estado, mac)
    dias = {}
    for prefijo in ('level', 'rain'):
        for ruta in carpeta.glob(prefijo + '????-??-??.csv'):
            dias.setdefault(ruta.stem[len(prefijo):], []).append(ruta)
    for dia in sorted(dias, reverse=True):
        ultima = max((fila['ts'] for ruta in dias[dia] for fila in leerCsv(ruta)
                      if fila['codigo'] == codigo), default=None)
        if ultima is not None:
            fin = finIntervalo(ultima)
            return {'fin': fin, 'valores': lecturasIntervalo(estado, mac, codigo, fin)}
    return {'fin': None, 'valores': []}


def calcularModa(valores):
    # En empate prevalece el último valor medido, como en el acumulador original.
    conteos = {}
    for orden, (valor, ts) in enumerate(valores):
        if 0 <= valor <= CONFIGURACION['distancia_maxima_mm']:
            cantidad, ultima, _ = conteos.get(valor, (0, 0, 0))
            conteos[valor] = (cantidad + 1, max(ultima, ts), orden)
    return max(conteos, key=conteos.get) if conteos else CONFIGURACION['valor_error_nivel']


def registroXBee(mac, trama, ts, valores):
    return {'tipo': 'xbee', 'origen': mac, 'ts': ts, 'id': trama['id'],
            'datos': {'trama_json': valores}}


def guardarLectura(estado, mac, trama, formatear):
    configuracion = estado['configuracion']
    campo = 'nivel' if 'nivel' in trama else 'precipitacion'
    codigo, ts = trama['codigo'], trama['ts']
    registro = registroXBee(mac, trama, ts, {campo: trama[campo], 'codigo': codigo})
    datos = formatear(registro)
    ruta = csvwriting.rutaMedicion(configuracion, registro, datos)

    # El mismo ID se conserva si el ACK se pierde. Se consulta el CSV de siempre.
    # Por archivo y arranque solo se guarda la mayor secuencia en memoria.
    arranque, numero = trama['id'].split('-')
    numero = int(numero, 16)
    clave = (mac, campo, ruta.name, arranque)
    if clave not in estado['recibidos']:
        estado['recibidos'][clave] = max(
            (int(fila['id'].split('-')[1], 16) for fila in leerCsv(ruta)
             if fila['id'].split('-')[0] == arranque), default=-1)
    if numero <= estado['recibidos'][clave]:
        return []  # Ya está en el CSV; se vuelve a emitir el ACK sin duplicarla.

    nodo = (mac, codigo)
    if nodo not in estado['modas']:
        estado['modas'][nodo] = cargarModa(estado, mac, codigo)
    moda = estado['modas'][nodo]
    fin = finIntervalo(ts)
    salidas = []

    # El ESP32 vacía su respaldo en orden. Una lectura posterior del mismo nodo
    # permite cerrar el intervalo anterior aunque llegue días después.
    if moda['fin'] is not None and fin > moda['fin'] and moda['valores']:
        salidas.append(registroXBee(mac, trama, moda['fin'],
                                 {'nivel': calcularModa(moda['valores']), 'codigo': codigo}))
    if campo == 'nivel' and moda['fin'] is not None and fin < moda['fin']:
        # Si el reloj retrocede, el CSV diario permite recalcular la moda histórica.
        valores = lecturasIntervalo(estado, mac, codigo, fin) + [(trama[campo], ts)]
        salidas.append(registroXBee(mac, trama, fin,
                                 {'nivel': calcularModa(valores), 'codigo': codigo}))
    if campo == 'precipitacion':
        salidas.append(registro)

    # Se guarda primero cualquier salida MQTT que vence con esta medición.
    # El CSV diario confirma que tanto la recepción como esa salida quedaron respaldadas.
    for salida in salidas:
        csvwriting.guardarMedicionXBee(configuracion, salida, formatear(salida), pendiente=True)
    csvwriting.guardarMedicionXBee(configuracion, registro, datos)

    # Solo después del guardado se actualiza la memoria y se permite emitir el ACK.
    estado['recibidos'][clave] = numero
    if moda['fin'] is None or fin > moda['fin']:
        moda['fin'] = fin
        moda['valores'] = []
    if campo == 'nivel' and fin == moda['fin']:
        moda['valores'].append((trama[campo], ts))
    return salidas


def tarea_xbee(detener, colas):
    estado = {'puerto': None, 'proximo_intento': 0.0}
    try:
        while not detener.is_set():
            for registro in xbee.recibir(CONFIGURACION, estado):
                if registro['tipo'] == 'identificacion':
                    colas['identificacion'].put(registro)
                    continue
                mac = registro['origen']
                trama = registro['datos']['trama_json']
                if trama == {'pedir': 'hora'}:
                    xbee.responder(estado, mac, {})
                    continue
                try:
                    validarMedicion(trama)
                except (ValueError, OverflowError) as error:
                    LOG.warning('JSON XBee descartado: %s', error, extra=xbee.contextoNodo(mac))
                    continue
                xbee.CODIGOS_LOG_XBEE[mac] = trama['codigo']
                colas['xbee'].put(registro)

            while True:
                try:
                    mac, clave = colas['ack_xbee'].get_nowait()
                except queue.Empty:
                    break
                xbee.responder(estado, mac, {'ack': clave})
            if estado['puerto'] is None:
                detener.wait(0.05)
    finally:
        xbee.cerrarPuerto(estado)
