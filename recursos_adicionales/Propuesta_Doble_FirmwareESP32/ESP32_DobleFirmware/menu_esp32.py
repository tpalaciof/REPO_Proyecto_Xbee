"""Abre el monitor serie y controla el arranque dual desde la terminal."""

import json
import shutil
import subprocess
import sys
from pathlib import Path


PROYECTO = Path(__file__).resolve().parent
ARRANQUE_DUAL = PROYECTO / "Arranque_dual_GW_ESP32_rev1_2"
SELECTOR = ARRANQUE_DUAL / "selector.py"
BINARIOS = ARRANQUE_DUAL / "binarios"
FIRMWARE_NORMAL = PROYECTO / "pluviografo" / "firmware"
ENTORNO = PROYECTO / ".venv-glima"
MODOS = {"2": "estado", "3": "normal", "4": "xbee"}


def elegir_puerto(pio):
    resultado = subprocess.run(
        [pio, "device", "list", "--serial", "--json-output"],
        stdout=subprocess.PIPE,
        text=True,
        check=True,
    )
    puertos = json.loads(resultado.stdout)
    if not puertos:
        print("No se encontraron puertos serie. Conecta la tarjeta y vuelve a intentar.")
        return None

    for numero, dispositivo in enumerate(puertos, 1):
        print(f"{numero}. {dispositivo['port']} — {dispositivo.get('description', '')}")

    opciones = {str(numero): dispositivo["port"] for numero, dispositivo in enumerate(puertos, 1)}
    while True:
        opcion = input("Número del puerto (0 para volver): ").strip()
        if opcion == "0":
            return None
        if opcion in opciones:
            return opciones[opcion]
        print("Elige uno de los números de la lista.")


def python_del_selector():
    python = ENTORNO / ("Scripts/python.exe" if sys.platform == "win32" else "bin/python")
    if not python.is_file():
        print("Preparando el entorno local del selector...", flush=True)
        subprocess.run([sys.executable, "-m", "venv", str(ENTORNO)], check=True)

    comprobacion = subprocess.run(
        [str(python), "-c", 'from importlib.metadata import version; '
         'raise SystemExit(not version("esptool").startswith("4."))'],
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )
    if comprobacion.returncode:
        subprocess.run([str(python), "-m", "pip", "install", "esptool>=4.7,<5"], check=True)
    return str(python)


def ejecutar_selector(python, puerto, operacion, *argumentos):
    subprocess.run(
        [python, str(SELECTOR), "--puerto", puerto, operacion, *argumentos],
        cwd=ARRANQUE_DUAL,
        check=True,
    )


def instalar_arranque_dual(pio, puerto, desde_cero):
    imagenes = {
        "--bootloader": BINARIOS / "bootloader.bin",
        "--tabla": BINARIOS / "partition-table.bin",
        "--xbee": BINARIOS / "xbee.bin",
    }
    archivos = list(imagenes.values())
    if desde_cero:
        archivos.extend(FIRMWARE_NORMAL / nombre for nombre in (
            "platformio.ini", "partitions.csv", "secrets.ini",
        ))
    for archivo in archivos:
        if not archivo.is_file():
            raise FileNotFoundError(f"Falta {archivo.relative_to(PROYECTO)}.")

    if desde_cero:
        print(f"Se reemplazará el arranque y el firmware de la tarjeta en {puerto}.")
        print("El firmware NORMAL se compilará con el secrets.ini del pluviógrafo.")
        if input("Escribe PREPARAR para continuar: ").strip() != "PREPARAR":
            return

    python = python_del_selector()
    if desde_cero:
        print("Cargando el firmware original del pluviógrafo...", flush=True)
        subprocess.run(
            [pio, "run", "-e", "estacion-v1", "-t", "upload", "--upload-port", puerto],
            cwd=FIRMWARE_NORMAL,
            check=True,
        )

    print("Instalando el arranque dual...", flush=True)
    argumentos = [valor for opcion, ruta in imagenes.items() for valor in (opcion, str(ruta))]
    ejecutar_selector(python, puerto, "instalar", *argumentos)


def main():
    pio = shutil.which("pio") or shutil.which("platformio")
    if not pio:
        print("Abre PlatformIO Core CLI desde la barra de PlatformIO en VS Code.")
        return 1

    puerto = None
    while True:
        print(f"\nESP32 | Puerto: {puerto or 'sin seleccionar'}")
        print("1. Abrir monitor serie")
        print("2. Consultar modo de arranque")
        print("3. Cambiar a NORMAL")
        print("4. Cambiar a XBEE")
        print("5. Elegir puerto")
        print("6. Instalar arranque dual (la tarjeta ya tiene el firmware original)")
        print("7. Preparar tarjeta desde cero (firmware original y arranque dual)")
        print("0. Salir")
        opcion = input("Opción: ").strip()
        if opcion == "0":
            return 0
        if opcion not in {"1", "5", "6", "7", *MODOS}:
            print("Elige una opción del menú.")
            continue
        if opcion not in {"1", "5"} and not SELECTOR.is_file():
            print(f"Falta {SELECTOR.relative_to(PROYECTO)}. Ejecuta el menú desde la raíz del proyecto.")
            continue

        try:
            if opcion == "5":
                puerto = elegir_puerto(pio) or puerto
                continue
            if puerto is None:
                puerto = elegir_puerto(pio)
                if puerto is None:
                    continue
            if opcion == "1":
                subprocess.run(
                    [pio, "device", "monitor", "--port", puerto,
                     "--baud", "115200", "--echo", "--exit-char", "3"],
                    cwd=PROYECTO,
                    check=True,
                )
            elif opcion in MODOS:
                ejecutar_selector(python_del_selector(), puerto, MODOS[opcion])
            else:
                instalar_arranque_dual(pio, puerto, desde_cero=opcion == "7")
        except (OSError, subprocess.CalledProcessError, json.JSONDecodeError) as error:
            print(f"No se completó la operación. {error}", file=sys.stderr)


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (KeyboardInterrupt, EOFError):
        sys.exit(0)
