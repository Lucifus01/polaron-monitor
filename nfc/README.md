# NFC-Leser (optional)

Ein Leser vom Typ PN532 soll Akkus an einem NFC-Aufkleber erkennen. **Die Firmware wertet ihn noch nicht aus.** Bisher gibt es den Anschluss und ein Testprogramm.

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
