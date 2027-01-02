# polaron-monitor

[English summary](#english-summary)

Graupner Polaron EX mit einem D1 Mini überwachen: Push-Nachricht bei Ladeende und Fehlern, direkt über Pushover oder über n8n.

Der D1 Mini (ESP8266) steckt an der Buchse, die sonst das Graupner-WLAN-Modul S8503 nutzt. Er fragt beide Ausgänge regelmäßig ab, zeigt sie auf einer Statusseite im Heimnetz und meldet Änderungen direkt an Pushover, an einen n8n-Webhook oder an beide. App, Cloud und das originale WLAN-Modul werden nicht gebraucht.

> **Sicherheit**
> - Die Nachricht ersetzt keine Aufsicht. Akkus nicht unbeaufsichtigt laden.
> - Der D1 Mini bekommt seinen Strom vom Lader. Fällt der Lader ganz aus, kommt keine Nachricht mehr.
> - Der Stopp über Taster oder Statusseite dauert einige Sekunden und ist **kein Notausschalter**. Bei Rauch, Hitze oder einem aufgeblähten Akku den Lader sofort stromlos machen.
> - Statusseite, Stopp und Firmware-Update haben **kein Passwort**. Nur im eigenen WLAN betreiben, nie über eine Portfreigabe aus dem Internet erreichbar machen.
> - Ein falscher Anschluss kann Lader, D1 Mini oder Akku beschädigen. Vor dem Anstecken die Spannungen nachmessen, siehe [Anschluss](#anschluss).
> - Graupner sieht an dieser Buchse nur das eigene Modul vor. Nachbau auf eigene Gefahr, ohne Gewähr. Was das für Garantie oder Gewährleistung bedeutet, ist nicht geklärt.
> - Privates Bastelprojekt, nicht von Graupner und nicht mit Graupner verbunden.

## Funktionen

- Push-Nachricht bei Ladeende, Abbruch, Fehler (im Klartext) und Verbindungsverlust
- erkennt auch kurze Vorgänge, die komplett zwischen zwei Abfragen liegen
- Statusseite mit Spannung, Strom, mAh, Dauer, Zellspannungen, Innenwiderstand und letztem Vorgang
- Kurven für Spannung und Strom des laufenden oder letzten Vorgangs, auch beim Balancieren nach dem Ladeende, mit Markierung der Push-Nachricht (gehen beim Ausschalten verloren)
- Akkus an einem NFC-Aufkleber erkennen, mit Name auf der Statusseite und in der Nachricht ([optional](nfc/README.md))
- Speicherplätze des Laders auslesen, sichern und je Akku beim Auflegen einstellen (abschaltbar)
- Akkus und Ladeverläufe mit einem eigenen Server austauschen ([optional](#akkuverwaltung-ab-version-17))
- neue Firmware per WLAN aufspielen
- Stopp und Pause über Statusseite oder Taster
- einstellbarer Abfragetakt: 30, 60, 120 oder 300 Sekunden

Zwei Befehle verändern etwas am Lader: Stoppen und das Wählen eines Speicherplatzes. Beim Auflegen geschieht das nur, wenn man es einschaltet. Ladewerte wie Strom oder Spannung ändert die Firmware nicht. **Starten kann sie nichts**, das geht nur am Lader.

<img src="docs/statusseite.png" alt="Statusseite: Ausgang 1 lädt, Ausgang 2 entlädt, jeweils mit Zellspannungen und Kurven für Spannung und Strom" width="400">

## Stand

Getestet mit einem Polaron EX, Firmware 2.100. Bis Firmware-Version 15 am Gerät erprobt: Statusseite, Kurven, Nachrichten über n8n, Stopp über die Statusseite, Update per WLAN und Akku-Erkennung. **Noch nicht erprobt** sind Pushover ohne n8n, der Taster, die Speicherplätze (Version 16), der Austausch mit einem Server (Version 17) und der Piepser (Version 22).

## Anschluss

![Anschlussplan](docs/anschluss.svg)

| Polaron, Modulbuchse | D1 Mini |
|---|---|
| `GND` | `G` |
| `+5V` | `5V` (nicht `3V3`) |
| `TX/RX` | über 220 Ω + 100 Ω in Reihe an `D4` |
| `TX/RX` | über 470 Ω an `D7` |

| Freiwillig | D1 Mini |
|---|---|
| Taster | zwischen `D5` und `G` |
| LED | `D6` → 470 Ω → LED → `G` |
| Piepser (aktiver Summer, ab Version 22) | `+` → `5V`, `−` → Kollektor eines NPN-Transistors, Emitter → `G`, Basis → 1 kΩ → `D8` ([Einzelheiten](nfc/README.md#piepser)) |

- Optional: [NFC-Leser PN532](nfc/README.md) an `D1` und `D2`, um Akkus zu erkennen (ab Version 15).
- Pinfolge laut Aufdruck auf dem S8503: `TX/RX`, `+5V`, `GND`. **Vor dem Anschließen nachmessen:** etwa 5 V zwischen Plus und Masse, höchstens 3,3 V auf der Signalleitung.
- Die Widerstände sind nötig, weil beide Seiten über dieselbe Leitung senden. Im Original sitzen dort zweimal 330 Ω. Sind sie überbrückt oder zu klein, antwortet der Lader nicht.
- **USB und Lader dürfen den D1 Mini nie gleichzeitig versorgen.**

Belegung der Buchse `EXT.MODULE` am Polaron EX, von vorn gesehen von links nach rechts: `TX/RX`, `+5V`, `GND`.

<img src="docs/polaron-buchse.jpg" alt="Buchse EXT.MODULE am Polaron EX, von links nach rechts: TX/RX, +5V, GND" width="480">

Steckerbelegung am originalen WLAN-Modul S8503, das sonst in dieser Buchse steckt (Ansicht auf die Lötseite):

<img src="docs/s8503-belegung.jpg" alt="Rückseite des S8503, Steckerpins von links nach rechts: GND, +5V, TX/RX" width="320">

## Firmware aufspielen

1. [Arduino IDE](https://www.arduino.cc/en/software) installieren und als zusätzliche Boardverwalter-URL eintragen: `http://arduino.esp8266.com/stable/package_esp8266com_index.json`
2. Boardpaket `esp8266` und Bibliothek `WiFiManager` (tzapu) installieren.
3. Stecker am Lader ziehen und das Kabel an `D4` abziehen, dann erst USB anschließen.
4. `firmware/polaron_d1mini/polaron_d1mini.ino` öffnen, Board **LOLIN(WEMOS) D1 R2 & mini** wählen, hochladen. Die Versionsnummer steht oben im Code und erscheint beim Kompilieren.
5. Nur beim ersten Mal: mit dem WLAN `Polaron-Setup` verbinden (Passwort `polaron123`), eigenes WLAN (2,4 GHz) und die Pushover-Schlüssel, die Adresse des n8n-Webhooks oder beides eintragen.
6. Danach kommt eine Testnachricht mit Version und Adresse der Statusseite.

### Aktualisieren per WLAN (ab Version 11)

1. Unter [Releases](../../releases) die neueste `polaron_d1mini_v….bin` herunterladen.
2. Auf der Statusseite **Einstellungen → Firmware aktualisieren** öffnen, Datei auswählen, „Aktualisieren“ drücken.

Während eines Vorgangs ist das Update gesperrt. Startet eine Version nicht richtig, hilft nur das Aufspielen per USB. „Flash Size“ in der Arduino IDE auf der Vorgabe `4MB (FS:2MB OTA:~1019KB)` lassen, sonst gehen die Einstellungen verloren.

Die `.bin` baut GitHub selbst: bei jedem Pull Request zur Probe, nach dem Zusammenführen als Release. Dafür muss `VERSION` in der `.ino` hochgezählt sein.

WLAN-Zugangsdaten, Pushover-Schlüssel und Webhook-Adresse liegen nur auf dem D1 Mini, nicht im Code. Sie bleiben beim Aktualisieren normalerweise erhalten.

## Meldewege

Einzutragen auf der Statusseite unter **Einstellungen**.

| Eingetragen | Was passiert |
|---|---|
| nur Pushover | Nachrichten gehen direkt an Pushover |
| nur n8n | Nachrichten gehen an den Webhook |
| beides | über n8n, nach einer Minute Ausfall direkt an Pushover |

**Zu beachten:** Statusseite, Stopp und Update haben kein Passwort. Jeder im selben WLAN kann sie benutzen, also nicht aus dem Internet erreichbar machen. Die Pushover-Schlüssel liegen unverschlüsselt auf dem D1 Mini, und das Zertifikat von Pushover wird nicht geprüft.

## n8n

`n8n/polaron_n8n_workflow.json` importieren, im Pushover-Knoten Zugangsdaten und User Key eintragen, Workflow aktivieren. Der Webhook hört auf `/webhook/polaron` und bekommt:

```json
{"art": "fertig", "ausgang": 1, "titel": "Ausgang 1: Laden fertig", "text": "1289 mAh in 44:46 min, 12,68 V"}
```

Ist ein Akku zugeordnet, steht sein Name zusätzlich im Titel und im Feld `akku`.

| `art` | Bedeutung |
|---|---|
| `fertig` | Vorgang regulär beendet |
| `beendet` | gestoppt, ohne dass der Lader „fertig“ gemeldet hat |
| `fehler` | Fehler am Lader, hohe Priorität |
| `verbindung` | Lader antwortet während eines Vorgangs nicht mehr, hohe Priorität |
| `test` | Testnachricht |

## Bedienung

**Warum es einen Pausenknopf gibt:** Bei jeder Abfrage zeigt der Lader „WIFI Conn“ und sperrt für 3 bis 4 Sekunden den Touchscreen. Das lässt sich nicht abschalten. Jeder weitere Befehl verlängert die Sperre. Wie viele es in den letzten Minuten waren, steht unten auf der Statusseite (ab Version 21).

- **Am Lader einstellen:** vorher „Pause“ auf der Statusseite oder kurz den Taster drücken. Nach 5 Minuten geht es von selbst weiter.
- **Stoppen:** Knopf auf der Statusseite oder Taster 3 Sekunden halten (stoppt beide Ausgänge).
- **Nach dem Ladeende** bestätigt der D1 Mini das Ende am Lader, sonst bliebe das Display gesperrt. Die Fertig-Anzeige verschwindet dadurch, das Ergebnis steht in der Nachricht und auf der Statusseite unter „Zuletzt“.
- **Fehler** werden nicht von selbst bestätigt, damit man sie am Lader noch sieht.

| Takt | Display gesperrt | Nachricht spätestens nach etwa |
|---|---|---|
| 60 s | 3 bis 4 s pro Minute | 1 Minute |
| 120 s | 3 bis 4 s alle 2 Minuten | 2 Minuten |
| 300 s | 3 bis 4 s alle 5 Minuten | 5 Minuten |

LED: Dauerlicht = Pause, schnelles Blinken = Stopp läuft.

Nicht gemeldet werden Vorgänge mit 0 mAh und solche, nach denen vor der nächsten Abfrage schon der nächste gestartet wurde.

## Speicherplätze (ab Version 16)

Der Polaron EX hat 20 Speicherplätze je Ausgang. Auf der Statusseite unter **Speicherplätze**:

1. **Auslesen:** „Alle auslesen“ drücken, dauert eine halbe bis 3 Minuten. An beiden Ausgängen darf nichts laufen. Danach die Sicherung herunterladen.
2. **Testen, ohne angeschlossenen Akku:** unter „Von Hand einstellen“ einen Platz wählen und am Lader prüfen, ob er stimmt.
3. **Hinterlegen:** unter **Akkus** bei jedem Akku auf „Speicherplatz“ gehen.
4. **Einschalten:** „Beim Auflegen einstellen“ geht erst nach einem erfolgreichen Test.

Das Einstellen dauert ab Version 18 etwa 10 Sekunden, je nach Lader auch bis zu 30. Währenddessen nichts am Lader starten. Es geschieht nur an einem Ausgang, an dem nichts läuft. Vorher und nachher werden die betroffenen Plätze gelesen und verglichen. Hat sich einer verändert, erscheint eine Warnung, und das automatische Einstellen wird abgeschaltet.

> **Vor jedem Start am Lader prüfen:** Akkutyp, Zellenzahl und Strom. Ein vertauschter Aufkleber oder ein falsch hinterlegter Platz kann einen Akku in Brand setzen.

Die Sicherung enthält Akkutyp, Zellenzahl und Kapazität, nicht aber Ströme, Abschaltspannungen und Zyklen. Wird ein Platz am Lader geändert, muss neu ausgelesen werden.

## Akkuverwaltung (ab Version 17)

Freiwillig: Unter **Einstellungen** lässt sich die Adresse eines eigenen Servers eintragen. Dann kommen Namen und Speicherplätze der Akkus von dort, und jeder beendete Vorgang wird mit Kurve, Zellspannungen und Innenwiderständen dorthin übertragen. Fällt der Server aus, arbeitet der D1 Mini mit seiner Kopie weiter und reicht bis zu 60 Vorgänge nach. Ein fertiger Server gehört nicht zu diesem Projekt, die Schnittstelle steht oben in [`verwaltung.h`](firmware/polaron_d1mini/verwaltung.h).

## Fehlersuche

| Anzeichen | Mögliche Ursache |
|---|---|
| „Der Lader antwortet nicht“ | Widerstände falsch gesteckt, `D4` und `D7` vertauscht, Stecker sitzt nicht |
| WIFI-Meldung bleibt stehen | Stecker des D1 Mini ziehen, sonst Lader aus- und einschalten |
| Hochladen schlägt fehl | Kabel an `D4` abziehen |
| Statusseite lädt, aber keine Nachricht | Meldeweg unter Einstellungen prüfen, bei n8n auch, ob der Workflow aktiv ist, „Testnachricht senden“ |
| Update wird mit „stromlos machen“ abgelehnt | Nach dem Aufspielen per USB einmal Strom trennen |
| „Läuft seit“ springt auf 0, obwohl der Lader an war | D1 Mini ist neu gestartet, der Grund steht daneben |

**Steckbrett:** Beide Enden eines Widerstands dürfen nicht in derselben Fünferreihe stecken, sonst ist er überbrückt.

Die kleine LED auf dem D1 Mini hängt an `D4` und blitzt bei jedem Senden kurz auf.

## Alternative über USB

Mit einem Rechner oder Raspberry Pi am USB-Anschluss des Laders geht es ohne Löten, und der Touchscreen bleibt frei. Benötigt `pip install pyserial`.

- `usb/polaron_test.py` zeigt die Werte live an.
- `usb/polaron_monitor.py` meldet an denselben n8n-Webhook. Adresse oben im Skript eintragen.

Antwortet der Lader über USB nicht, Kabel ab- und wieder anstecken. Nicht gleichzeitig mit dem D1 Mini betreiben, sonst kommen Meldungen doppelt.

## Aufbau

```
firmware/polaron_d1mini/   Firmware für den D1 Mini
n8n/                       Workflow zum Importieren
gehaeuse/                  Gehäuse zum Drucken (STL) mit Anleitung
nfc/                       NFC-Leser (optional): Anschluss und Testprogramm
usb/                       Python-Skripte für den USB-Weg
werkzeuge/                 Skripte, mit denen das Protokoll ermittelt wurde
.github/workflows/         baut die .bin bei Pull Request und Release
docs/                      Anschlussplan, Protokoll, WLAN-Modul
```

- [Gehäuse zum Drucken](gehaeuse/README.md)
- [Protokoll, Status- und Fehlercodes](docs/protokoll.md)
- [Das originale WLAN-Modul S8503](docs/wlan-modul.md)

Der USB-Teil beruht auf dem Quellcode von [GNU DataExplorer](https://www.nongnu.org/dataexplorer/).

## Lizenz

[GNU General Public License, Version 3](LICENSE). Der Code darf benutzt, geändert und weitergegeben werden. Wer ihn weitergibt, auch verändert, muss ihn unter derselben Lizenz und mit Quellcode weitergeben. Es gibt keine Gewährleistung.

„Graupner“ und „Polaron“ sind Bezeichnungen der jeweiligen Rechteinhaber und dienen hier nur zur Beschreibung.

## English summary

Monitor a Graupner Polaron EX charger with a D1 Mini (ESP8266). The board plugs into the `EXT.MODULE` socket, which is meant for the original S8503 Wi-Fi module. It polls both outputs, shows them on a local web page and sends a push notification when charging ends or an error occurs, either directly via Pushover, via an n8n webhook, or both. The original module, the app and a cloud account are not needed.

The firmware mostly reads from the charger. Two commands change something: stop, and selecting one of the charger's memories (optional, off by default when placing a battery on the reader). It cannot start a charge and does not change charging currents or voltages.

> **Safety**
> - Never leave charging batteries unattended. A notification does not replace supervision.
> - The stop function takes a few seconds and is **not an emergency stop**. In case of smoke, heat or a swollen battery, cut the power to the charger immediately.
> - The web page, stop function and firmware update have **no password**. Use them only on your own network and never expose them to the internet.
> - Never power the D1 Mini from USB and the charger at the same time.
> - Measure before connecting: about 5 V between `+5V` and `GND`, at most 3.3 V on `TX/RX`. The series resistors are required.
> - Build and use at your own risk, without any warranty. This is a private hobby project, not affiliated with Graupner.

**Status:** tested on one Polaron EX with firmware 2.100. Tested on the device up to version 15: web page, charts, notifications via n8n, stop from the web page, update over Wi-Fi and battery detection via NFC. Direct Pushover, the push button, memory selection (version 16) and the server connection (version 17) have not been tested yet.

**Getting started:** see the [wiring diagram](docs/anschluss.svg), then download the firmware from [Releases](../../releases) or build it from `firmware/polaron_d1mini`. For the first setup, join the Wi-Fi network `Polaron-Setup` (password `polaron123`). The web page, notifications and detailed documentation are in German.

**License:** [GPL-3.0](LICENSE)
