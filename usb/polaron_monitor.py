"""Meldet das Ladeende eines Graupner Polaron EX an n8n.

    pip install pyserial
    python polaron_monitor.py --test    schickt nur eine Testmeldung
    python polaron_monitor.py           ueberwacht den Lader, Ende mit Strg+C
    python polaron_monitor.py COM5      dasselbe mit festem Anschluss

Es wird nur der Status gelesen, am Lader wird nichts verstellt.
Protokoll: polaron_monitor.log im Ordner des Skripts.
"""
import json
import sys
import time
import urllib.request
from datetime import datetime
from pathlib import Path

import serial
from serial.tools import list_ports

# ---- Einstellungen ---------------------------------------------------------
WEBHOOK = "http://n8n.example:5678/webhook/polaron"   # Adresse von n8n
ANSCHLUSS = ""           # leer = automatisch suchen, sonst z. B. "COM5"
ABSTAND = 2              # Sekunden zwischen zwei Abfragen
STILLE = 30              # Sekunden ohne Antwort bis zur Warnung
# ----------------------------------------------------------------------------

STATUS = {0: "Keine Aktivität", 1: "Laden", 2: "Entladen", 3: "Pause",
          5: "Fertig (Auto-Balancieren)", 6: "Fehler", 7: "Balancieren",
          8: "Lagern", 9: "Motor"}
AKTIV = (1, 2, 3, 7, 8)
FEHLER = {0: "Eingangsspannung", 1: "Kein Akku", 2: "Akku verpolt", 3: "Akku nicht verbunden",
          4: "Kurzschluss", 5: "Akkuspannung zu niedrig", 6: "Akkuspannung zu hoch",
          7: "Temperatursensor", 8: "Temperatur zu niedrig", 9: "Temperatur zu hoch",
          10: "Lader innen zu heiß", 11: "Zelle: Spannung zu hoch",
          12: "Zelle: Spannung zu niedrig", 13: "Kalibrierung", 14: "Kein Sensor",
          15: "Verbindungsfehler", 16: "Motorstrom zu hoch", 17: "Balancer/Zelle",
          18: "Motorstart", 19: "Synchronisation"}
VERSATZ = {1: 0, 2: 114}      # Position der Daten je Ausgang


def crc16(data):
    crc = 0
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021 if crc & 0x8000 else crc << 1) & 0xFFFF
    return crc


def lies_ausgang(d, nr):
    def w(pos):
        pos += VERSATZ[nr]
        return int.from_bytes(d[pos:pos + 2], "little", signed=True)
    zellen = [w(45 + 2 * i) / 1000 for i in range(7)]
    return {"status": w(13), "code": w(15), "minuten": w(19), "sekunden": w(21),
            "volt": w(31) / 1000, "mah": w(35), "zellen": [z for z in zellen if z > 0]}


def zahl(x, stellen):
    return f"{x:.{stellen}f}".replace(".", ",")


class Ausgang:
    """Merkt sich einen Ausgang und erkennt das Ende eines Vorgangs."""

    def __init__(self, nr):
        self.nr, self.aktiv, self.vorher = nr, None, None
        self.fehler = None        # zuletzt gemeldeter Fehlercode

    def pruefe(self, a):
        """Liefert eine Meldung oder None. Fehler werden sofort gemeldet,
        jeder andere Status erst, wenn er zweimal hintereinander kam."""
        s, bestaetigt = a["status"], a["status"] == self.vorher
        self.vorher = s
        werte = (f"{a['mah']} mAh in {a['minuten']}:{a['sekunden']:02d} min, "
                 f"{zahl(a['volt'], 2)} V")
        if a["zellen"]:
            werte += "\nZellen: " + " / ".join(zahl(z, 3) for z in a["zellen"]) + " V"
        if s == 6:
            if a["code"] == self.fehler:
                return None
            beim = f" beim {STATUS[self.aktiv]}" if self.aktiv is not None else ""
            self.fehler, self.aktiv = a["code"], None
            return self.meldung("fehler", f"Ausgang {self.nr}: FEHLER{beim}",
                                f"{FEHLER.get(a['code'], 'Unbekannter Fehler')} (Code {a['code']})\n{werte}")
        self.fehler = None
        if not bestaetigt:
            return None
        if s in AKTIV:
            if s != 3 or self.aktiv is None:
                self.aktiv = s
            return None
        if self.aktiv is None:
            return None
        vorgang, self.aktiv = STATUS[self.aktiv], None
        if s == 5:
            return self.meldung("fertig", f"Ausgang {self.nr}: {vorgang} fertig", werte)
        return self.meldung("beendet", f"Ausgang {self.nr}: {vorgang} beendet",
                            f"Neuer Status: {STATUS.get(s, s)}\n{werte}")

    def meldung(self, art, titel, text):
        return {"art": art, "ausgang": self.nr, "titel": titel, "text": text}


def sende(meldung):
    anfrage = urllib.request.Request(
        WEBHOOK, json.dumps(meldung).encode(), {"Content-Type": "application/json"})
    with urllib.request.urlopen(anfrage, timeout=10):
        pass


def log(text, nur_datei=False):
    zeile = f"{datetime.now():%d.%m. %H:%M:%S} {text}"
    if not nur_datei:
        print(zeile, flush=True)
    with open(Path(__file__).with_name("polaron_monitor.log"), "a", encoding="utf-8") as f:
        f.write(zeile + "\n")


def kandidaten():
    if ANSCHLUSS:
        return [ANSCHLUSS]
    ports = [p.device for p in list_ports.comports() if p.vid == 0x10C4]
    if not ports:
        raise serial.SerialException("kein CP210x-Anschluss gefunden")
    return ports


def oeffne():
    """Oeffnet den Anschluss, an dem wirklich ein Polaron antwortet."""
    probleme = []
    for name in kandidaten():
        port = serial.Serial()
        port.port, port.baudrate, port.timeout = name, 115200, 0.2
        port.write_timeout = 2
        port.rts = port.dtr = False
        try:
            port.open()
            for nr in (1, 2, 3):
                d, laenge = frage(port, nr)
                if d:
                    log(f"Lader antwortet an {name}")
                    return port
            probleme.append(f"{name}: offen, aber keine gueltige Antwort ({laenge} Bytes)")
        except (serial.SerialException, OSError) as e:
            probleme.append(f"{name}: {e}")
        port.close()
    raise serial.SerialException("; ".join(probleme))


def frage(port, nr):
    """Liefert (Datenblock oder None, Anzahl empfangener Bytes)."""
    inhalt = b"\x00\x00\x00\x99"
    port.reset_input_buffer()
    port.write(bytes([0, nr, 0xFF - nr]) + inhalt + crc16(inhalt).to_bytes(2, "little"))
    d, ende = b"", time.monotonic() + 2
    while time.monotonic() < ende:
        teil = port.read(512)
        if teil:
            d += teil
        elif d:
            break
    gut = len(d) == 295 and crc16(d[3:-2]) == int.from_bytes(d[-2:], "little")
    return (d if gut else None), len(d)


def ueberwache():
    log(f"Start, Meldungen gehen an {WEBHOOK}")
    ausgaenge = [Ausgang(1), Ausgang(2)]
    offen, port, nr = [], None, 0
    gelesen, letzter_fehler, letzte_anzeige = time.monotonic(), "", None
    lebenszeichen = 0
    while True:
        d = None
        try:
            port = port or oeffne()
            nr = nr % 0xFE + 1
            d, laenge = frage(port, nr)
            letzter_fehler = ""
            if not d:
                log(f"Keine gueltige Antwort ({laenge} Bytes)")
        except (serial.SerialException, OSError) as e:
            if str(e) != letzter_fehler:
                log(f"Lader nicht erreichbar: {e}")
            letzter_fehler = str(e)
            if port:
                port.close()
            port = None

        if d:
            gelesen = time.monotonic()
            werte = [lies_ausgang(d, a.nr) for a in ausgaenge]
            anzeige = [(w["status"], w["code"]) for w in werte]
            if anzeige != letzte_anzeige:
                log(" | ".join(f"Ausgang {i}: {STATUS.get(s, 'unbekannt')} ({s}/{c})"
                               for i, (s, c) in enumerate(anzeige, 1)))
                log(f"Rohdaten {d.hex(' ')}", nur_datei=True)
                letzte_anzeige = anzeige
            if time.monotonic() - lebenszeichen > 60:
                lebenszeichen = time.monotonic()
                log("Werte " + " | ".join(
                    f"{w['status']}/{w['code']} {w['volt']:.2f} V {w['mah']} mAh "
                    f"{w['minuten']}:{w['sekunden']:02d}" for w in werte), nur_datei=True)
            offen += filter(None, (a.pruefe(w) for a, w in zip(ausgaenge, werte)))
        elif time.monotonic() - gelesen > STILLE:
            for a in ausgaenge:
                if a.aktiv is not None:
                    offen.append(a.meldung(
                        "verbindung", f"Ausgang {a.nr}: Verbindung verloren",
                        f"Der Lader antwortet beim {STATUS[a.aktiv]} nicht mehr."))
                a.aktiv = a.vorher = None

        while offen:                  # nicht zugestellte Meldungen bleiben offen
            try:
                sende(offen[0])
                log(f"Gemeldet: {offen.pop(0)['titel']}")
            except OSError as e:
                log(f"n8n nicht erreichbar, neuer Versuch folgt: {e}")
                break
        time.sleep(ABSTAND)


if __name__ == "__main__":
    try:
        if "--test" in sys.argv:
            sende({"art": "test", "ausgang": 0, "titel": "Polaron: Testmeldung",
                   "text": "Die Verbindung zu n8n und Pushover funktioniert."})
            print("Testmeldung an n8n geschickt.")
        else:
            if len(sys.argv) > 1:
                ANSCHLUSS = sys.argv[1]
            ueberwache()
    except KeyboardInterrupt:
        print("\nBeendet.")
    except OSError as e:
        sys.exit(f"n8n nicht erreichbar: {e}")
