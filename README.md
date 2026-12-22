# polaron-monitor

Graupner Polaron EX mit einem D1 Mini überwachen: Push-Nachricht bei Ladeende und Fehlern über n8n und Pushover.

Der D1 Mini (ESP8266) steckt an der Buchse, die sonst das Graupner-WLAN-Modul S8503 nutzt. Er fragt den Status beider Ausgänge ab und meldet Änderungen an einen n8n-Webhook. Der Lader wird **nur gelesen, nie gesteuert**.

> **Sicherheit:** Die Nachricht ersetzt keine Aufsicht. Akkus nicht unbeaufsichtigt laden. Der D1 Mini bekommt seinen Strom vom Lader: Fällt der Lader ganz aus, kommt auch keine Nachricht mehr. Graupner sieht an dieser Buchse nur das eigene Modul vor, Nachbau auf eigenes Risiko.

## Stand

- Getestet mit einem Polaron EX, Firmware 2.100.
- Verbindung, Auswertung und Statusseite laufen am Gerät. Die seltene Abfrage mit Pausenknopf ist neu und am Gerät noch nicht erprobt.

## Anschluss

![Anschlussplan](docs/anschluss.svg)

| Buchse am Polaron | D1 Mini |
|---|---|
| `GND` | `G` |
| `+5V` | `5V` (nicht `3V3`) |
| `TX/RX` | über 220 Ω + 100 Ω in Reihe an `D4` |
| `TX/RX` | über 470 Ω an `D7` |

- Pinfolge laut Aufdruck auf dem S8503: `TX/RX`, `+5V`, `GND`. Vor dem Anschließen nachmessen: 5 V zwischen Plus und Masse, höchstens 3,3 V auf der Signalleitung.
- Die Widerstände sind nötig, weil beide Seiten über dieselbe Leitung senden. Im Original sitzen dort zweimal 330 Ω.
- **USB und Lader dürfen den D1 Mini nie gleichzeitig versorgen.** Zum Aufspielen erst den Stecker am Lader ziehen.

## Firmware aufspielen

1. [Arduino IDE](https://www.arduino.cc/en/software) installieren und als zusätzliche Boardverwalter-URL eintragen: `http://arduino.esp8266.com/stable/package_esp8266com_index.json`
2. Boardpaket `esp8266` und Bibliothek `WiFiManager` (tzapu) installieren.
3. `firmware/polaron_d1mini/polaron_d1mini.ino` öffnen, Board **LOLIN(WEMOS) D1 R2 & mini** wählen, hochladen.
4. Mit dem WLAN `Polaron-Setup` verbinden (Passwort `polaron123`), eigenes WLAN (2,4 GHz) und die Adresse des n8n-Webhooks eintragen.
5. Danach kommt eine Testnachricht mit der Adresse der Statusseite.

WLAN-Zugangsdaten und Webhook-Adresse liegen nur auf dem D1 Mini, nicht im Code.

## n8n

`n8n/polaron_n8n_workflow.json` importieren, im Pushover-Knoten Zugangsdaten und User Key eintragen, Workflow aktivieren. Der Webhook hört auf den Pfad `/webhook/polaron` und erwartet:

```json
{"art": "fertig", "ausgang": 1, "titel": "Ausgang 1: Laden fertig", "text": "1289 mAh in 44:46 min, 12,68 V"}
```

`art` ist `fertig`, `beendet`, `fehler`, `verbindung` oder `test`. Fehler und Verbindungsabbrüche gehen mit hoher Priorität an Pushover.

## Bedienung

Jede Abfrage sperrt für kurze Zeit den Touchscreen des Laders („WIFI Conn“). Deshalb fragt der D1 Mini beim Laden nur einmal pro Minute ab (einstellbar: 30 bis 300 Sekunden), im Leerlauf dreimal so selten.

- **Ladevorgang starten oder stoppen:** auf der Statusseite „Pause“ drücken, kurz warten, dann am Lader bedienen. Nach 5 Minuten geht es von selbst weiter.
- **Im Notfall** den Lader ausschalten oder den Stecker des D1 Mini ziehen.

## Fehlersuche

| Anzeichen | Mögliche Ursache |
|---|---|
| „Der Lader antwortet nicht“ | Widerstände falsch gesteckt, `D4` und `D7` vertauscht, Stecker sitzt nicht |
| Hochladen schlägt fehl | Kabel an `D4` abziehen |
| Statusseite lädt, aber keine Nachricht | n8n-Workflow aktiv? Adresse auf der Statusseite prüfen, „Testnachricht senden“ |

## Alternative über USB

Ohne Basteln geht es mit einem Rechner oder Raspberry Pi am USB-Anschluss des Laders. Dabei bleibt der Touchscreen frei. Benötigt `pip install pyserial`.

- `usb/polaron_test.py` zeigt die Werte live an.
- `usb/polaron_monitor.py` meldet an denselben n8n-Webhook. Adresse oben im Skript eintragen.

Antwortet der Lader über USB nicht, Kabel ab- und wieder anstecken.

## Aufbau

```
firmware/polaron_d1mini/   Firmware für den D1 Mini
n8n/                       Workflow zum Importieren
usb/                       Python-Skripte für den USB-Weg
docs/                      Anschlussplan und Protokoll
```

Das Protokoll ist in [docs/protokoll.md](docs/protokoll.md) beschrieben. Der USB-Teil beruht auf den Angaben im Quellcode von [GNU DataExplorer](https://www.nongnu.org/dataexplorer/).
