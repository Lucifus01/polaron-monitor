"""Liest einen Graupner Polaron (EX, EX1400, Pro, AC/DC) ueber USB aus.

Schickt nur die Statusabfrage, die auch DataExplorer verwendet. Es wird
nichts gestartet, gestoppt oder verstellt.

    pip install pyserial
    python polaron_test.py            zeigt die vorhandenen Anschluesse
    python polaron_test.py COM5       liest jede Sekunde, Ende mit Strg+C

Alle Rohdaten landen zusaetzlich in polaron_log.txt.
Protokoll: GNU DataExplorer (PolaronSerialPort.java, Polaron.java).
"""
import sys
import time
from datetime import datetime

import serial
from serial.tools import list_ports

STATUS = {0: "Keine Aktivitaet", 1: "Laden", 2: "Entladen", 3: "Pause",
          5: "Auto-Balancieren", 6: "FEHLER", 7: "Balancieren",
          8: "Lagern", 9: "Motor"}


def crc16(data):
    """CRC16-CCITT, Polynom 0x1021, Startwert 0"""
    crc = 0
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021 if crc & 0x8000 else crc << 1) & 0xFFFF
    return crc


def abfrage(nr):
    kopf = bytes([0x00, nr, 0xFF - nr])
    inhalt = bytes([0x00, 0x00, 0x00, 0x99])
    return kopf + inhalt + crc16(inhalt).to_bytes(2, "little")


def lies_antwort(port):
    """Liest, bis der Lader verstummt (Blocklaenge je nach Modell 295/305)."""
    daten = b""
    ende = time.monotonic() + 2
    while time.monotonic() < ende:
        teil = port.read(512)
        if teil:
            daten += teil
        elif daten:
            break
    return daten


def wert(d, pos):
    return int.from_bytes(d[pos:pos + 2], "little", signed=True)


def zeige(d):
    versatz = 118 if len(d) == 305 else 114
    print(f"  Produktcode {wert(d, 5)}, Firmware {wert(d, 7) / 1000:.3f}, "
          f"Eingang {wert(d, 11) / 1000:.2f} V")
    for ausgang, v in ((1, 0), (2, versatz)):
        s = wert(d, 13 + v)
        zellen = [wert(d, 45 + v + 2 * i) for i in range(8 if versatz == 118 else 7)]
        zellen = " ".join(f"{z / 1000:.3f}" for z in zellen if z > 0)
        print(f"  Ausgang {ausgang}: {STATUS.get(s, f'unbekannt ({s})')}, "
              f"{wert(d, 31 + v) / 1000:.2f} V, {wert(d, 33 + v) / 1000:.2f} A, "
              f"{wert(d, 35 + v)} mAh" + (f", Zellen: {zellen}" if zellen else ""))


def main():
    if len(sys.argv) < 2:
        ports = list(list_ports.comports())
        print("Gefundene Anschluesse:" if ports else
              "Kein serieller Anschluss gefunden (Kabel? CP210x-Treiber?)")
        for p in ports:
            print(f"  {p.device}  {p.description}")
        return

    port = serial.Serial()
    port.port, port.baudrate, port.timeout = sys.argv[1], 115200, 0.2
    port.rts = port.dtr = False
    port.open()
    nr = 0
    with port, open("polaron_log.txt", "a", encoding="utf-8") as log:
        while True:
            nr = nr % 0xFE + 1
            port.reset_input_buffer()
            port.write(abfrage(nr))
            d = lies_antwort(port)
            zeit = datetime.now().strftime("%H:%M:%S")
            log.write(f"{zeit} {len(d)} {d.hex(' ')}\n")
            log.flush()
            if not d:
                print(f"{zeit} keine Antwort")
            else:
                ok = len(d) > 5 and crc16(d[3:-2]) == int.from_bytes(d[-2:], "little")
                print(f"{zeit} {len(d)} Bytes, Pruefsumme {'OK' if ok else 'FALSCH'}")
                if ok and len(d) in (295, 305):
                    zeige(d)
                else:
                    print("  Rohdaten:", d[:40].hex(" "))
            time.sleep(1)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        print("\nBeendet.")
    except serial.SerialException as e:
        sys.exit(f"Anschluss laesst sich nicht oeffnen: {e}")
