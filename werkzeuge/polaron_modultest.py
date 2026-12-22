"""Spielt gegenueber dem Polaron das WLAN-Modul (D1 Mini als Adapter).

    python polaron_modultest.py COM8

Beantwortet die Frage des Laders nach dem Modul und schickt danach nur die
Leseabfrage, mit der auch die Graupner-App die Messwerte holt. Am Lader wird
nichts gestartet oder verstellt. Dauer etwa eine Minute.
Alle Daten landen in polaron_modultest.log im Ordner des Skripts.
"""
import sys
import time
from datetime import datetime
from pathlib import Path

import serial

BAUD = 19200
FRAGE = b"AT+PASS?"
ANTWORT = b"OK+Get:12345678"
STATUS = {0: "Keine Aktivitaet", 1: "Laden", 2: "Entladen", 3: "Pause", 5: "Fertig",
          6: "FEHLER", 7: "Balancieren"}


def abfrage():
    """Leseabfrage der App: Aktion A0 = lesen, Befehl 80 = Statusdaten."""
    inhalt = bytes([0x00, 0x08, 0xA0, 0x80, 0x00, 0x00, 0x01, 0x01])
    return b"\x0c" + inhalt + sum(inhalt).to_bytes(2, "big") + b"\x0d"


def datenblock(d):
    """Sucht eine gueltige Antwort und liefert deren Nutzdaten."""
    for i in range(len(d) - 12):
        if d[i] != 0x0C:
            continue
        ende = i + 1 + int.from_bytes(d[i + 1:i + 3], "big")   # Beginn Pruefsumme
        if ende + 4 > len(d) or ende - i < 9:
            continue
        summe = sum(d[i + 1:ende]) & 0xFFFF
        if (int.from_bytes(d[ende:ende + 2], "big") == summe
                and d[ende + 2] == 0x0D and d[ende + 3] == 0x06):
            return d[i + 7:ende]
    return None


def zeige(n):
    def w(i):
        return int.from_bytes(n[2 * i:2 * i + 2], "big", signed=True)
    print(f"    Firmware {w(0) / 1000:.3f}, Produkt {w(1)}, Eingang {w(2) / 1000:.2f} V")
    for nr, v in ((1, 0), (2, 57)):
        zellen = " ".join(f"{w(19 + v + i) / 1000:.3f}" for i in range(7) if w(19 + v + i) > 0)
        print(f"    Ausgang {nr}: {STATUS.get(w(3 + v), w(3 + v))} ({w(3 + v)}/{w(4 + v)}), "
              f"{w(12 + v) / 1000:.2f} V, {w(13 + v) / 1000:.2f} A, {w(14 + v)} mAh"
              + (f", Zellen: {zellen}" if zellen else ""))


class Leitung:
    """Gemeinsame Leitung: alles Gesendete kommt als Echo zurueck."""

    def __init__(self, port, log):
        self.port, self.log, self.start = port, log, time.monotonic()

    def notiere(self, art, d):
        text = "".join(chr(b) if 32 <= b < 127 else "." for b in d)
        self.log.write(f"{time.monotonic() - self.start:8.3f} {art} {len(d)} Bytes: "
                       f"{d.hex(' ')}  |{text}|\n")

    def sende(self, d):
        self.port.write(d)
        self.notiere("SENDE  ", d)

    def lies(self, dauer, bis=None):
        """Sammelt Bytes, bis die Zeit um ist oder 'bis' darin vorkommt."""
        d, ende = b"", time.monotonic() + dauer
        while time.monotonic() < ende and not (bis and bis in d):
            d += self.port.read(max(1, self.port.in_waiting))
        if d:
            self.notiere("EMPFANG", d)
        return d


def runde(leitung):
    """Beantwortet die Frage des Laders und fragt dann die Messwerte ab."""
    gefragt = FRAGE in leitung.lies(5, FRAGE)
    if gefragt:
        time.sleep(0.02)                  # Lader auf Empfang umschalten lassen
        leitung.sende(ANTWORT)
        leitung.lies(0.3)
    a = abfrage()
    leitung.sende(a)
    antwort = leitung.lies(1.0)
    return gefragt, datenblock(antwort.replace(a, b"", 1)), len(antwort) - len(a)


def main():
    if len(sys.argv) < 2:
        sys.exit("Bitte Anschluss angeben, z. B.: py polaron_modultest.py COM8")
    port = serial.Serial()
    port.port, port.baudrate, port.timeout = sys.argv[1], BAUD, 0.005
    port.rts = port.dtr = False
    port.open()
    datei = Path(__file__).with_name("polaron_modultest.log")
    bloecke = 0
    with port, open(datei, "a", encoding="utf-8") as log:
        log.write(f"==== {datetime.now():%d.%m.%Y %H:%M:%S} {sys.argv[1]}\n")
        leitung = Leitung(port, log)
        for nr in range(1, 11):
            gefragt, block, zurueck = runde(leitung)
            text = f"Runde {nr:2}: " + ("Lader hat gefragt, " if gefragt else "keine Frage, ")
            text += f"DATENBLOCK {len(block)} Bytes" if block else f"{max(zurueck, 0)} Bytes zurueck"
            print(text)
            log.write(text + "\n")
            if block:
                bloecke += 1
                if len(block) == 286:
                    zeige(block)
    print("\nGESCHAFFT: Der Lader antwortet ueber die Modulbuchse." if bloecke else
          "\nNoch kein Datenblock.")
    print(f"Bitte diese Datei schicken: {datei}")


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        print("\nAbgebrochen.")
    except serial.SerialException as e:
        sys.exit(f"Anschluss laesst sich nicht oeffnen: {e}")
