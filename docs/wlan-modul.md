# Das originale WLAN-Modul Graupner S8503

Aufdruck auf der Platine: `P879-030 17.03.10`. Verbaut ist ein ESP-12S von Ai-Thinker (ESP8266).

## Stecker und Messpunkte

Drei Pins: `TX/RX`, `+5V`, `GND`. Auf der Rückseite gibt es Messpunkte für `3.3V`, `+5V`, `TX`, `RX` und `GND`.

<img src="s8503-belegung.jpg" alt="Rückseite des S8503, Steckerpins von links nach rechts: GND, +5V, TX/RX" width="400">

| Messung | Wert |
|---|---|
| `TX/RX` am Stecker gegen `TX` | 332 Ω |
| `TX/RX` am Stecker gegen `RX` | 334 Ω |
| `TX` gegen `RX` | 666 Ω |
| `3.3V` im Betrieb | 3,27 V |
| `TX` im Betrieb | 3,24 V |
| `RX` im Betrieb | 3,10 V |

Sende- und Empfangsleitung hängen also über je einen 330-Ω-Widerstand an derselben Leitung, und die arbeitet mit 3,3 V.

Vier Lötbrücken tragen die Aufdrucke `R:OK W:NO` (drei Stück, geschlossen) und `R:NO W:OK` (eine, offen). Vermutlich steht R für Betrieb und W für Programmieren. Das wurde nicht ausprobiert.

## Verhalten

- Das Modul spannt ein eigenes WLAN `GRAUPNER_…` auf. Das Passwort zeigt der Lader im Menü.
- Die App verbindet sich per TCP mit `192.168.4.1`, Port 7788, und schickt dort dieselben Befehle, die in [protokoll.md](protokoll.md) stehen.
- Solange Abfragen kommen, sperrt der Lader seinen Touchscreen. Das ist von Graupner so vorgesehen.

## Mitlesen und Ersetzen

Ein D1 Mini mit `RST` an `G` dient als USB-Seriell-Adapter:

- **Nur mithören:** Modul `RX` an D1 Mini `TX`, Masse verbinden, dann `werkzeuge/polaron_mitlesen.py`.
- **Modul spielen:** zusätzlich Modul `TX` an D1 Mini `RX` und am Modul `RST` mit `GND` verbinden, damit dessen ESP schweigt. Dann `werkzeuge/polaron_modultest.py`.

Danach die Kabel wieder entfernen, vor allem die Brücke zwischen `RST` und `GND`, sonst bleibt das Modul abgeschaltet.
