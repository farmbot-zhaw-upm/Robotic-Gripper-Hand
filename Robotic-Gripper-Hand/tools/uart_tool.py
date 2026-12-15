"""Send JSON or a 7-byte pose frame to the ESP32 over UART and read what it answers.

Usage examples:
  python uart_tool.py --json coords.json --show
  python uart_tool.py --bytes 80 69 150 180 170 60 --out result.json --show
  python uart_tool.py --listen 30 --show            # only read, send nothing
  python uart_tool.py --interactive --out log.json  # keep the port open, type commands

--json FILE   One JSON object ({"x":..,"y":..,"z":..} and/or {"battery":..})
              or a list of them: each one is sent as a separate message.
--bytes ...   GRIPPER ROTATION WRIST ELBOW SHOULDER BASE [FLAGS] (0..255, decimal or 0x..)
--out FILE    Save everything received (JSON telemetry and log lines) as a JSON list.
--show        Print what is received while reading.
--interactive Opening the port resets the board, and after a reset it does not know where
              the servos are (the first move jerks). This mode opens the port once and
              sends each line you type: bytes ("80 110 150 180 170 60"), a JSON object
              ('{"x":200,"y":0,"z":0}') or "@file.json". "q" or Ctrl+D to quit.
"""
import argparse
import json
import os
import re
import sys
import threading
import time

import serial

try:
    import readline  # noqa: F401  con solo importarlo, input() tiene flechas e historial (Linux/macOS)
except ImportError:
    pass

# Mismos candidatos (y orden) que esp-env.sh
PORT_CANDIDATES = ["/dev/ttyUSB0", "/dev/ttyUSB1", "/dev/ttyACM0", "/dev/ttyACM1"]
BAUDRATE = 115200
FRAME_LENGTH = 7            # CMD_BYTES_LENGTH en arm.h
MAX_MESSAGE_LENGTH = 256    # UART_BUFFER_SIZE en protocol.c
# protocol_task lee con 100 ms de timeout: dos mensajes más juntos llegarían pegados
DEFAULT_GAP_S = 0.3

ANSI_ESCAPE = re.compile(r"\x1b\[[0-9;]*m")   # colores de los logs de ESP-IDF

# Al abrir el puerto el driver activa DTR/RTS y la placa se reinicia aunque luego se pongan a False.
# Si en BOOT_DETECT_S llegan líneas de arranque, se espera al primer "idle" de arm_task:
# para entonces protocol_task ya está (o está a punto de estar) escuchando.
BOOT_MARKERS = ("ESP-ROM", "rst:")
BOOT_DETECT_S = 0.5
DEFAULT_BOOT_TIMEOUT_S = 30.0     # con Wi-Fi guardado que no conecta, el arranque tarda
READY_GRACE_S = 0.3               # margen tras el "idle" para que protocol_init cree su tarea


def find_port():
    for candidate in PORT_CANDIDATES:
        if os.path.exists(candidate):
            return candidate
    return None


def parse_byte(text):
    value = int(text, 0)    # admite 80 y 0x50
    if not 0 <= value <= 255:
        raise argparse.ArgumentTypeError(f"{text} is not a byte (0..255)")
    return value


def load_json_messages(path):
    """Devuelve la lista de mensajes ya compactados (sin espacios ni saltos de línea)."""
    with open(path, encoding="utf-8") as f:
        data = json.load(f)
    items = data if isinstance(data, list) else [data]
    return [json_message(item) for item in items]


def json_message(item):
    """Un objeto JSON -> bytes compactados (sin espacios ni saltos de línea). ValueError si no vale."""
    if not isinstance(item, dict):
        raise ValueError(f"every message must be a JSON object, got {item!r}")
    # El firmware decide que es JSON si el primer byte es '{'
    text = json.dumps(item, separators=(",", ":"))
    if len(text) > MAX_MESSAGE_LENGTH:
        raise ValueError(f"message longer than {MAX_MESSAGE_LENGTH} bytes: {text}")
    return text.encode()


def build_frame(values):
    """Ángulos -> trama de 7 bytes. ValueError si no son 6 o 7 valores."""
    if len(values) not in (FRAME_LENGTH - 1, FRAME_LENGTH):
        raise ValueError("a pose needs GRIPPER ROTATION WRIST ELBOW SHOULDER BASE [FLAGS]")
    if len(values) == FRAME_LENGTH - 1:
        values = values + [0]   # byte de flags
    if values[0] == ord("{"):
        print("Warning: GRIPPER = 123 is '{': the board will take the frame as JSON and drop it")
    return bytes(values)


def parse_command(line):
    """Una línea del modo interactivo -> lista de mensajes. ValueError si no se entiende."""
    if line.startswith("@"):
        return load_json_messages(line[1:].strip())
    if line.startswith("{"):
        return [json_message(json.loads(line))]
    try:
        values = [parse_byte(v) for v in line.replace(",", " ").split()]
    except (ValueError, argparse.ArgumentTypeError) as e:
        raise ValueError(f"not bytes, JSON or @file: {e}") from None
    return [build_frame(values)]


def open_port(port, baudrate):
    # serial_for_url admite también "loop://" para probar sin placa.
    # DTR/RTS a False antes de abrir: en Linux no basta (el driver los activa al abrir y la
    # placa se reinicia), por eso existen wait_until_ready y el modo interactivo
    ser = serial.serial_for_url(port, baudrate, timeout=0.1, do_not_open=True)
    ser.dtr = False
    ser.rts = False
    ser.open()
    return ser


def classify(line, t0):
    """Una línea recibida -> entrada del registro: telemetría JSON o línea de log."""
    text = ANSI_ESCAPE.sub("", line).strip()
    entry = {"t": round(time.monotonic() - t0, 3)}
    if text.startswith("{"):
        try:
            entry.update(type="json", data=json.loads(text))
            return entry
        except json.JSONDecodeError:
            pass    # empieza por '{' pero no es JSON válido: se guarda como log
    entry.update(type="log", data=text)
    return entry


def show(entry):
    if entry["type"] == "json":
        print(f"[{entry['t']:7.3f}] JSON {json.dumps(entry['data'])}")
    else:
        print(f"[{entry['t']:7.3f}] LOG  {entry['data']}")


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    what = parser.add_mutually_exclusive_group()
    what.add_argument("--json", metavar="FILE", help="JSON file to send")
    what.add_argument("--bytes", metavar="B", nargs="+", type=parse_byte,
                      help="pose frame: GRIPPER ROTATION WRIST ELBOW SHOULDER BASE [FLAGS]")
    what.add_argument("-i", "--interactive", action="store_true",
                      help="keep the port open and send each line typed (implies --show)")
    parser.add_argument("--out", metavar="FILE", help="save what is received to this JSON file")
    parser.add_argument("--show", action="store_true", help="print what is received")
    parser.add_argument("--listen", metavar="S", type=float, default=5.0,
                        help="seconds to keep reading after the last message (default 5)")
    parser.add_argument("--gap", metavar="S", type=float, default=DEFAULT_GAP_S,
                        help=f"seconds between messages of a JSON list (default {DEFAULT_GAP_S})")
    parser.add_argument("--boot-timeout", metavar="S", type=float, default=DEFAULT_BOOT_TIMEOUT_S,
                        help="if the board resets on open, max seconds to wait until it is ready "
                             f"(default {DEFAULT_BOOT_TIMEOUT_S:g})")
    parser.add_argument("--port", help="serial port (default: first one found)")
    parser.add_argument("--baud", type=int, default=BAUDRATE, help=f"default {BAUDRATE}")
    args = parser.parse_args()

    try:
        if args.json:
            messages = load_json_messages(args.json)
        elif args.bytes:
            messages = [build_frame(args.bytes)]
        else:
            messages = []   # solo escuchar (o interactivo)
    except (OSError, ValueError) as e:
        sys.exit(f"Error: {e}")
    if args.interactive:
        args.show = True    # sin ver la respuesta el modo interactivo no tiene sentido

    port = args.port or find_port()
    if port is None:
        sys.exit("No board found. Tried: " + ", ".join(PORT_CANDIDATES))

    if not args.show and not args.out:
        print("Note: without --show or --out nothing received will be shown or saved")

    received = []
    pending = b""

    def read_available(t0):
        # Junta lo recibido y separa por líneas; un trozo sin '\n' espera al siguiente.
        # Devuelve las entradas nuevas
        nonlocal pending
        pending += ser.read(ser.in_waiting or 1)
        *lines, pending = pending.split(b"\n")
        new = []
        for raw in lines:
            if not raw.strip():
                continue
            entry = classify(raw.decode(errors="replace"), t0)
            received.append(entry)
            new.append(entry)
            if args.show:
                show(entry)
        return new

    def is_boot(entry):
        return entry["type"] == "log" and any(m in entry["data"] for m in BOOT_MARKERS)

    def is_ready(entry):
        return entry["type"] == "json" and entry["data"].get("status") == "idle"

    def wait_until_ready(t0):
        # ¿Se ha reiniciado al abrir? Si no llega nada de arranque, ya estaba lista
        rebooted = False
        end = time.monotonic() + BOOT_DETECT_S
        while time.monotonic() < end and not rebooted:
            rebooted = any(is_boot(e) for e in read_available(t0))
        if not rebooted:
            return True

        print("Board reset when the port was opened: waiting until it is ready...")
        end = time.monotonic() + args.boot_timeout
        while time.monotonic() < end:
            if any(is_ready(e) for e in read_available(t0)):
                grace = time.monotonic() + READY_GRACE_S
                while time.monotonic() < grace:
                    read_available(t0)
                print("Board ready")
                return True
        return False

    def send(msg):
        try:
            text = json.dumps(json.loads(msg), separators=(",", ":"))   # JSON: se enseña como texto
        except ValueError:
            text = msg.hex(" ")                                        # trama: en hexadecimal
        print(f"Sending ({len(msg)} bytes): {text}")
        ser.write(msg)          # todo el mensaje en una sola escritura
        ser.flush()

    def interactive(t0):
        # Una hebra lee y muestra todo lo que llega; esta solo lee el teclado y manda
        stop = threading.Event()

        def reader():
            while not stop.is_set():
                read_available(t0)

        thread = threading.Thread(target=reader, daemon=True)
        thread.start()
        print('Type bytes ("80 110 150 180 170 60"), a JSON object or @file.json; "q" to quit')
        last_sent = 0.0
        try:
            while True:
                line = input().strip()
                if not line:
                    continue
                if line.lower() in ("q", "quit", "exit"):
                    break
                try:
                    msgs = parse_command(line)
                except (OSError, ValueError) as e:
                    print(f"Error: {e}")
                    continue
                for msg in msgs:
                    # Separación mínima entre mensajes, también entre líneas tecleadas muy rápido
                    wait = last_sent + args.gap - time.monotonic()
                    if wait > 0:
                        time.sleep(wait)
                    send(msg)
                    last_sent = time.monotonic()
        except (EOFError, KeyboardInterrupt):
            print()
        stop.set()
        thread.join()

    print(f"Using port {port} at {args.baud} baud")
    with open_port(port, args.baud) as ser:
        ser.reset_input_buffer()    # lo que hubiera antes no es respuesta nuestra
        t0 = time.monotonic()

        if (messages or args.interactive) and not wait_until_ready(t0):
            sys.exit(f"Board not ready after {args.boot_timeout:g} s (no \"idle\" received): nothing sent")

        for i, msg in enumerate(messages):
            if i > 0:
                end = time.monotonic() + args.gap
                while time.monotonic() < end:
                    read_available(t0)
            send(msg)

        if args.interactive:
            interactive(t0)
        else:
            end = time.monotonic() + args.listen
            try:
                while time.monotonic() < end:
                    read_available(t0)
            except KeyboardInterrupt:
                print("Stopped by user")
        if pending.strip():         # última línea sin '\n'
            entry = classify(pending.decode(errors="replace"), t0)
            received.append(entry)
            if args.show:
                show(entry)

    if args.out:
        with open(args.out, "w", encoding="utf-8") as f:
            json.dump(received, f, indent=2, ensure_ascii=False)
        print(f"Saved {len(received)} entries to {args.out}")


if __name__ == "__main__":
    main()
