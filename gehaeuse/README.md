# Gehäuse für den D1 Mini

Gehäuse für D1 Mini, Taster, LED und NFC-Leser PN532, konstruiert in Fusion 360. Außenmaß 50,7 × 57,4 × 35 mm.

<img src="../docs/gehaeuse.jpg" alt="Links das geschlossene Gehäuse mit Knopf in der Rückwand und LED-Loch im Deckel, rechts der Blick ins offene Gehäuse" width="700">

> **Noch nicht probegedruckt.** Vor dem Druck die eigenen Bauteile nachmessen, vor allem den Lochabstand des PN532, die Höhe des Tasters und die Stiftleisten am D1 Mini.

## Dateien

Alle Teile liegen bereits in Drucklage, Maße in Millimetern.

| Datei | Teil | Lage auf dem Druckbett |
|---|---|---|
| `gehaeuse.stl` | Unterteil | Boden unten |
| `deckel.stl` | Deckel | Außenseite unten |
| `knopf.stl` | Knopf | breiter Rand unten |

## Schrauben

| Anzahl | Schraube | Wofür |
|---|---|---|
| 2 | M3 × 10 | Deckel |
| 4 | M3 × 6 | PN532 unter dem Deckel, Lochabstand 27,8 × 25,2 mm |

## Zusammenbau

1. Knopf von innen in die Rückwand stecken, dahinter den Taster einsetzen.
2. D1 Mini einklipsen, USB-Buchse zur Öffnung.
3. LED (5 mm) in das Loch im Deckel stecken, PN532 unter den Deckel schrauben.
4. Deckel mit den beiden Zungen einhängen und festschrauben.

Der Knopf sitzt an der Seite, damit oben ein Akku zum Einlesen aufliegen kann. Die Firmware wertet den NFC-Leser noch nicht aus; das Gehäuse lässt sich auch ohne ihn verwenden.
