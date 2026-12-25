# Protokoll des Polaron EX

Ermittelt an einem Polaron EX mit Firmware 2.100. Beschrieben ist nur, was dieses Projekt verwendet.

## Modulbuchse

- 19200 Baud, 8N1, 3,3 V, **eine gemeinsame Leitung** für beide Richtungen. Alles Gesendete kommt als Echo zurück.
- Der Lader fragt etwa alle 4 Sekunden `AT+PASS?`. Das Modul antwortet `OK+Get:` und das 8-stellige WLAN-Passwort, hier `12345678`. Vor der Antwort etwa 20 ms warten. Eine verstümmelte Antwort löst sofort eine neue Frage aus.
- Am zuverlässigsten sendet man einen Befehl kurz nach dieser Frage und Antwort.

### Aufbau der Befehle

`0C`, Länge (2 Bytes), Aktion, Befehl, weitere Bytes, Prüfsumme (2 Bytes), `0D`. Die Länge zählt ab dem Längenfeld selbst bis vor die Prüfsumme. Die Prüfsumme ist die 16-Bit-Summe über denselben Bereich. Alle Zahlen sind Big Endian.

### Status lesen (`A0 80`)

```
0C 00 08 A0 80 00 00 01 01 01 2A 0D
```

Nach dem Befehl folgen Ausgang, Speicher, Zyklus 1 und Zyklus 2. Für die Statusdaten beider Ausgänge genügt `00 00 01 01`.

Antwort (297 Bytes): `0C`, Länge `01 24`, 4 Bytes Kopf, 286 Bytes Nutzdaten, Prüfsumme, `0D`, `06`.

Nach jeder Abfrage zeigt der Lader „WIFI Conn“ und sperrt für 3 bis 4 Sekunden den Touchscreen.

### Stoppen und bestätigen (`A3 EE`)

```
0C 00 06 A3 EE 00 03 01 9A 0D
```

Nach dem Befehl folgen Ausgang (`00` oder `01`) und der aktuelle Speicherplatz aus Wert 142 der Nutzdaten. Der Befehl hat zwei Aufgaben:

- **Während eines Vorgangs** beendet er ihn.
- **Im Zustand „fertig“** bestätigt er das Ende. Ohne diese Bestätigung bleibt die WIFI-Meldung nach der ersten Abfrage dauerhaft stehen und der Touchscreen gesperrt.

Die Bestätigung des Laders wurde am Gerät bisher nicht erkannt. Die Firmware prüft den Erfolg deshalb am Status.

### Speicherplatz lesen (`A0 06`)

```
0C 00 08 A0 06 00 05 01 01 …
```

Nach dem Befehl folgen Ausgang (`00` oder `01`), Speicherplatz (0 bis 19, 0 = Automatik) und zweimal `01`. Liest nur und schaltet nicht um. Die Antwort ist wie beim Status aufgebaut, mit 8 Bytes Nutzdaten: Akkutyp, Zellenzahl, Kapazität in mAh, Spannung in mV, je 16 Bit.

Akkutyp: 0 NiCd, 1 NiMH, 2 LiIon, 3 LiPo, 4 LiHV, 5 LiFe, 6 Pb.

### Speicherplatz wählen (`A1 00`)

```
0C 00 0E A1 00 00 05 <8 Bytes> …
```

Nach dem Befehl folgen Ausgang, **neuer** Speicherplatz und die 8 Bytes des **bisherigen** Speicherplatzes. Was der Lader mit falschen Daten macht, ist nicht bekannt. Die Firmware liest sie deshalb unmittelbar vorher und vergleicht nachher beide Plätze.

Beide Befehle haben am Gerät funktioniert, das Umschalten bisher an Ausgang 1. Ab Firmware-Version 18 folgen mehrere Leseschritte direkt aufeinander, ohne die nächste Frage `AT+PASS?` abzuwarten. Das ist am Gerät noch nicht erprobt. Bleibt die Antwort zweimal aus, geht es mit einem Schritt je Frage weiter.

Es gibt weitere Befehle zum Schreiben und Starten. Sie werden hier bewusst nicht verwendet.

## USB

- CP210x, 115200 Baud, 8N1. Der Touchscreen bleibt dabei frei.
- Abfrage: `00`, Zähler, `FF` minus Zähler, `00 00 00 99`, CRC16-CCITT über die letzten vier Bytes (Startwert 0, Low-Byte zuerst).
- Antwort (295 Bytes): 7 Bytes Kopf, dieselben 286 Bytes Nutzdaten, aber **Little Endian**, dann CRC.
- Diese Abfrage funktioniert an der Modulbuchse nicht.

## Nutzdaten

143 Werte zu je 16 Bit. Bis Wert 32 gilt für Ausgang 2: Index + 57.

| Index | Bedeutung |
|---|---|
| 0 | Firmware × 1000 |
| 1 | Produkt (20900 = Polaron EX) |
| 2 | Eingangsspannung in mV |
| 3 | Status |
| 4 | Programm, Endegrund oder Fehlercode, je nach Status |
| 5 | Zyklus |
| 6, 7 | Minuten, Sekunden |
| 12 | Spannung in mV |
| 13 | Strom in mA |
| 14 | Ladung in mAh |
| 15, 16 | Temperatur in 0,1 °C, Vorzeichen (0 = negativ) |
| 17 | Einheit (0 = °C, 1 = °F) |
| 18 | Zellenzahl |
| 19 bis 25 | Zellspannungen in mV |
| 26 bis 32 | Innenwiderstände der Zellen in 0,1 mΩ |
| 42 (Ausgang 2: 99) | Innenwiderstand des Akkus in 0,1 mΩ |
| 142 | aktueller Speicherplatz: oberes Byte Ausgang 1, unteres Byte Ausgang 2 |

Dauer und mAh bleiben nach dem Ende stehen, bis ein neuer Vorgang startet. Ausnahme: Balanciert der Lader nach dem Ende noch, steigen die mAh im Status „Fertig“ langsam weiter, bei gleicher Dauer. Daran, dass sich die Dauer ändert oder die mAh sinken, erkennt die Firmware Vorgänge, die zwischen zwei Abfragen gelaufen sind. Ohne laufenden Vorgang sind Spannung und Strom nicht aussagekräftig.

### Status (Wert 3)

| Wert | Bedeutung |
|---|---|
| 0 | Keine Aktivität |
| 1 | Laden |
| 2 | Entladen |
| 3 | Pause |
| 5 | Fertig |
| 6 | Fehler |
| 7 | Balancieren |
| 8 | Heizen |
| 9 | Motor |
| 11 | Zyklus |

Am Gerät beobachtet wurden 0, 1, 2, 5 und 6.

### Fertig: Grund und Balancieren (Wert 4 bei Status 5)

Das obere Byte zeigt das Balancieren an: `00` = keines, `10` = beendet, `30` = läuft noch. Das untere Byte ist der Grund. Beobachtet wurden 2 (Konstantspannung erreicht) und 12 (Lagerspannung erreicht).

### Fehlercodes (Wert 4 bei Status 6)

Sinngemäße Bezeichnungen. Am Gerät beobachtet wurde bisher nur Code 15, ausgelöst durch das Abziehen des Akkus.

| Code | Bedeutung | Code | Bedeutung |
|---|---|---|---|
| 0 | Eingangsspannung | 10 | Lader innen zu heiß |
| 1 | Kein Akku | 11 | Zelle: Spannung zu hoch |
| 2 | Akku verpolt | 12 | Zelle: Spannung zu niedrig |
| 3 | Akku nicht verbunden | 13 | Kalibrierung |
| 4 | Kurzschluss | 14 | Kein Sensor |
| 5 | Akkuspannung zu niedrig | 15 | Verbindungsfehler |
| 6 | Akkuspannung zu hoch | 16 | Motorstrom zu hoch |
| 7 | Temperatursensor | 17 | Balancer/Zelle |
| 8 | Temperatur zu niedrig | 18 | Motorstart |
| 9 | Temperatur zu hoch | 19 | Synchronisation |
