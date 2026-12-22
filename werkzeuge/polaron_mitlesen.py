"""Hoert die Leitung zwischen Polaron und WLAN-Modul mit (D1 Mini als Adapter).

    pip install pyserial
    python polaron_mitlesen.py          sucht den D1 Mini selbst
    python polaron_mitlesen.py COM8     mit festem Anschluss

Es wird nur empfangen, nichts gesendet. Dauer etwa eine Minute.
Alle Daten landen in polaron_mitlesen.log im Ordner des Skripts.
"""
import sys
import time
from datetime import datetime
from pathlib import Path

import serial
from serial.tools import list_ports

RATEN = [115200, 57600, 38400, 19200, 9600, 230400, 250000]
DAUER = 8            # Sekunden je Geschwindigkeit
PAUSE = 0.02         # Stille in Sekunden, die zwei Bloecke trennt


def crc16(data):
    crc = 0
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021 if crc & 0x8000 else crc << 1) & 0xFFFF
    return crc


def finde_pakete(d):
    """Sucht Pakete im Format, das der Lader ueber USB verwendet."""
    pakete, i = [], 0
    while i + 9 <= len(d):
        ende = i + 9 + int.from_bytes(d[i + 3:i + 5], "little")
        if (d[i] == 0 and d[i + 1] + d[i + 2] == 0xFF and ende <= len(d)
                and crc16(d[i + 3:ende - 2]) == int.from_bytes(d[ende - 2:ende], "little")):
            pakete.append(d[i:ende])
            i = ende
        else:
            i += 1
    return pakete


def lausche(port, dauer):
    """Liefert Bloecke als Liste von (Sekunden seit Start, Bytes)."""
    port.reset_input_buffer()
    bloecke, start, zuletzt = [], time.monotonic(), 0.0
    while time.monotonic() - start < dauer:
        teil = port.read(max(1, port.in_waiting))
        if not teil:
            continue
        jetzt = time.monotonic() - start
        if bloecke and jetzt - zuletzt < PAUSE:
            bloecke[-1][1].extend(teil)
        else:
            bloecke.append((jetzt, bytearray(teil)))
        zuletzt = jetzt
    return bloecke


def finde_anschluss():
    if len(sys.argv) > 1:
        return sys.argv[1]
    ports = list(list_ports.comports())
    ch340 = [p.device for p in ports if p.vid == 0x1A86]
    if len(ch340) == 1:
        return ch340[0]
    print("D1 Mini nicht eindeutig gefunden. Bitte Anschluss angeben, z. B.:")
    print("  py polaron_mitlesen.py COM8\nVorhandene Anschluesse:")
    for p in ports:
        print(f"  {p.device}  {p.description}")
    sys.exit(1)


def main():
    name = finde_anschluss()
    port = serial.Serial()
    port.port, port.timeout = name, 0.005
    port.rts = port.dtr = False
    port.open()
    print(f"Lausche an {name}, bitte etwa eine Minute warten.")
    treffer = {}
    datei = Path(__file__).with_name("polaron_mitlesen.log")
    with port, open(datei, "a", encoding="utf-8") as log:
        log.write(f"==== {datetime.now():%d.%m.%Y %H:%M:%S} {name}\n")
        for rate in RATEN:
            port.baudrate = rate
            bloecke = lausche(port, DAUER)
            alles = b"".join(b for _, b in bloecke)
            pakete = finde_pakete(alles)
            treffer[rate] = len(pakete)
            print(f"{rate:>7} Baud: {len(alles):>6} Bytes, {len(bloecke):>4} Bloecke, "
                  f"{len(pakete)} bekannte Pakete")
            log.write(f"-- {rate} Baud, {len(alles)} Bytes, {len(pakete)} Pakete\n")
            for t, b in bloecke:
                log.write(f"{t:7.3f} {len(b):4} {b.hex(' ')}\n")
    beste = max(treffer, key=treffer.get)
    if treffer[beste]:
        print(f"\nTreffer: gleiches Protokoll wie ueber USB, {beste} Baud.")
    else:
        print("\nKein bekanntes Paket gefunden.")
    print(f"Bitte diese Datei schicken: {datei}")


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        print("\nAbgebrochen.")
    except serial.SerialException as e:
        sys.exit(f"Anschluss laesst sich nicht oeffnen: {e}")
