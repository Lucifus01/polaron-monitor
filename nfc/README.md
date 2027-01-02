# NFC-Leser (optional)

Ein Leser vom Typ PN532 erkennt Akkus an einem NFC-Aufkleber. Der Name des Akkus steht dann auf der Statusseite und in der Push-Nachricht. Die Firmware unterstützt das ab Version 15 und läuft ohne Leser genauso wie bisher.

Auf Wunsch stellt die Firmware ab Version 16 beim Auflegen den [Speicherplatz](../README.md#speicherplätze-ab-version-16) des Akkus am Lader ein. Gestartet wird nie automatisch. **Akkutyp, Zellenzahl und Strom vor dem Start immer am Lader prüfen.**

## Anschluss

![Anschlussplan des PN532 am D1 Mini](anschluss-nfc.svg)

| PN532 | D1 Mini |
|---|---|
| `GND` | `G` |
| `VCC` | `3V3` |
| `SDA` | `D2` |
| `SCL` | `D1` |

- **Schalter auf dem Leser:** 1 = ON, 2 = OFF (I²C). Steht auf der Platine etwas anderes, gilt der Aufdruck.
- **`VCC` nicht an `5V`:** `D1` und `D2` vertragen nur 3,3 V.
- Die Pins sind frei, Taster und LED bleiben, wo sie sind.

## Bedienung

1. **Akku anlegen:** Akku auf den Leser legen, auf der Statusseite **Akkus** öffnen und einen Namen vergeben. Das geht mit bis zu 40 Akkus.
2. **Vor jedem Laden:** Akku kurz auflegen, dann den Ausgang am Lader starten. Der Ausgang bekommt den Akku, der zuletzt vor dem Start auflag (höchstens 10 Minuten vorher).
3. **Zwei Akkus:** Akku 1 auflegen und starten, danach Akku 2 auflegen und starten. Das geht auch direkt nacheinander: Es gilt zuerst aufgelegt = zuerst gestartet (ab Version 20).
4. **Vergessen oder falsch zugeordnet:** auf der Seite **Akkus** von Hand ändern, am besten bevor der Vorgang endet.

- Ist eine LED angeschlossen, gibt sie beim Erkennen ein kurzes Zeichen.
- Mit [Piepser](#piepser) hört man es auch: einmal kurz = Akku gelesen, kurz und danach lang = Akku hat noch keinen Namen.
- Wartet beim Auflegen noch ein anderer Akku auf seinen Ausgang, fragt der D1 Mini den Lader gleich ab. Der Touchscreen ist dann 3 bis 4 Sekunden gesperrt.
- Immer nur einen Akku in die Nähe des Lesers bringen, die Reichweite beträgt 2 bis 3 cm.
- Nach einem Neustart des D1 Mini ist die Zuordnung eines laufenden Vorgangs weg, die Namen bleiben.

## Piepser

Freiwillig, ab Version 22: ein **aktiver Summer**, der mit 5 V läuft. Ins [Gehäuse](../gehaeuse) passt einer mit 12 mm Durchmesser. Er zieht zu viel Strom für den Pin, deshalb schaltet ihn ein NPN-Transistor (BC547, BC337 oder 2N2222).

| Von | Nach |
|---|---|
| Summer `+` (rot) | `5V` |
| Summer `−` (schwarz) | Kollektor |
| Emitter | `G` |
| Basis | 1 kΩ → `D8` |

- Die Reihenfolge der Beinchen ist je nach Transistor verschieden, bitte im Datenblatt nachsehen.
- Den Summer nie ohne Transistor an `D8` anschließen.
- Magnetische Summer (die meisten mit 12 mm) brauchen eine Diode, zum Beispiel 1N4148, direkt am Summer: Strich (Kathode) an `+`, andere Seite an `−`. Sie schützt den Transistor und schadet auch bei einem Piezo nicht.
- Unter **Einstellungen** lässt er sich testen und ausschalten.
- Ein passiver Piezo (Versionen 19 bis 21) funktioniert nicht mehr.

## Testen

1. **Stecker am Lader abziehen**, der D1 Mini läuft beim Test nur über USB.
2. `nfc_test/nfc_test.ino` mit der Arduino IDE hochladen. Eine Bibliothek ist nicht nötig.
3. Seriellen Monitor mit 115200 Baud öffnen und eine Karte oder einen Aufkleber flach auf die Antenne legen.

```
Leser: PN532, Firmware 1.6
KARTE ERKANNT (1.): 04:11:22:33:44:55:66  (Empfang Stufe 0)
```

| Ausgabe | Mögliche Ursache |
|---|---|
| `Leser antwortet nicht` | Kabel sitzt nicht, Schalter falsch |
| `Keine Antwort waehrend der Suche` | Stromversorgung reicht bei eingeschaltetem Funkfeld nicht |
| `meldet aber keine Karte` | keine Karte da, zu weit weg oder Metall in der Nähe |

Das Testprogramm ersetzt die Polaron-Firmware. Danach die Firmware wieder [per USB aufspielen](../README.md#firmware-aufspielen).

## Aufkleber

Für Akkus Aufkleber mit dem Zusatz „Anti-Metall“ oder „On-Metal“ nehmen, zum Beispiel mit NTAG213. Gewöhnliche Aufkleber lassen sich auf Metallfolie schlecht oder gar nicht lesen.
