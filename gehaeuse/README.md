# Gehäuse für den D1 Mini

Gehäuse für D1 Mini, Taster, LED, Piepser und NFC-Leser PN532, konstruiert in Fusion 360. Außenmaß 50,7 × 57,4 × 41 mm.

<img src="../docs/gehaeuse.jpg" alt="Links das geschlossene Gehäuse mit Schallloch, Kabelausgang und Loch für den Taster, rechts der Blick ins offene Gehäuse mit dem Ring für den Summer" width="700">

> **Noch nicht probegedruckt.** Vor dem Druck die eigenen Bauteile nachmessen, vor allem den Lochabstand des PN532.

## Dateien

Alle Teile liegen bereits in Drucklage, Maße in Millimetern.

| Datei | Teil | Lage auf dem Druckbett |
|---|---|---|
| `gehaeuse.stl` | Unterteil | Boden unten |
| `deckel.stl` | Deckel | Außenseite unten |

## Bauteile

- **Taster:** 12 × 12 × 7,3 mm (Bauform Omron B3F-4055) mit runder Steckkappe A24, Rand höchstens 13 mm
- **D1 Mini:** ohne Stiftleisten nach unten, unter der Platine sind nur 4 mm Platz. Kabel anlöten oder Stiftleisten nach oben einlöten.
- **LED:** 5 mm
- **Piepser:** aktiver Summer, 23 mm Durchmesser, 12 mm hoch, mit Kabel

## Schrauben

| Anzahl | Schraube | Wofür |
|---|---|---|
| 2 | M3 × 10 | Deckel |
| 4 | M3 × 6 | PN532 unter dem Deckel, Lochabstand 27,8 × 25,2 mm |

## Zusammenbau

1. Kabel an den Taster löten, an zwei schräg gegenüberliegende Beinchen.
2. Taster **ohne Kappe** von oben in den Halter schieben, Stößel zur Rückwand, Beinchen oben und unten. Dann die Kappe von außen durch das Loch aufdrücken.
3. D1 Mini einklipsen, USB-Buchse zur Öffnung.
4. LED (5 mm) in das Loch im Deckel stecken, PN532 unter den Deckel schrauben.
5. Summer mit dem Schallloch zur Wand in den Ring schieben, die Befestigungsohren bleiben hinten außerhalb. Sitzt er locker, mit einem Tropfen Heißkleber sichern. Den Transistor ins Kabel löten und mit Schrumpfschlauch isolieren.
6. Deckel mit den beiden Zungen einhängen und festschrauben.

Der Taster sitzt an der Seite, damit oben ein Akku zum Einlesen aufliegen kann. Das Gehäuse lässt sich auch ohne NFC-Leser oder Piepser verwenden.
