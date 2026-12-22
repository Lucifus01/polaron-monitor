# Protokoll des Polaron EX

Ermittelt an einem Polaron EX mit Firmware 2.100. Beschrieben sind nur die Lesezugriffe, die dieses Projekt verwendet.

## Modulbuchse

- 19200 Baud, 8N1, 3,3 V, **eine gemeinsame Leitung** für beide Richtungen. Alles Gesendete kommt als Echo zurück.
- Der Lader fragt etwa alle 4 Sekunden `AT+PASS?`. Das Modul antwortet `OK+Get:` und das 8-stellige WLAN-Passwort, hier `12345678`. Vor der Antwort etwa 20 ms warten. Eine verstümmelte Antwort löst sofort eine neue Frage aus.

### Status abfragen

```
0C 00 08 A0 80 00 00 01 01 01 2A 0D
```

| Bytes | Bedeutung |
|---|---|
| `0C` | Beginn |
| `00 08` | Länge, zählt ab dem Längenfeld selbst bis vor die Prüfsumme |
| `A0` | Aktion Lesen |
| `80` | Befehl Statusdaten |
| `00 00 01 01` | Ausgang, Speicher, Zyklus 1, Zyklus 2 |
| `01 2A` | Prüfsumme: 16-Bit-Summe ab dem Längenfeld |
| `0D` | Ende |

Antwort (297 Bytes): `0C`, Länge `01 24`, 4 Bytes Kopf, 286 Bytes Nutzdaten, Prüfsumme, `0D`, `06` (Bestätigung). Alle Zahlen sind Big Endian.

Nach einer Abfrage sperrt der Lader für kurze Zeit den Touchscreen.

## USB

- CP210x, 115200 Baud, 8N1.
- Abfrage: `00`, Zähler, `FF` minus Zähler, `00 00 00 99`, CRC16-CCITT (Startwert 0, Low-Byte zuerst).
- Antwort (295 Bytes): 7 Bytes Kopf, dieselben 286 Bytes Nutzdaten, aber **Little Endian**, dann CRC.

## Nutzdaten

143 Werte zu je 16 Bit. Für Ausgang 2 zählt man 57 zum Index dazu.

| Index | Bedeutung |
|---|---|
| 0 | Firmware × 1000 |
| 1 | Produkt (20900 = Polaron EX) |
| 2 | Eingangsspannung in mV |
| 3 | Status |
| 4 | Programm oder Fehlercode |
| 5 | Zyklus |
| 6, 7 | Minuten, Sekunden |
| 12 | Spannung in mV |
| 13 | Strom in mA |
| 14 | Ladung in mAh |
| 15 | Temperatur in 0,1 °C |
| 18 | Zellenzahl |
| 19 bis 25 | Zellspannungen in mV |

### Status

| Wert | Bedeutung |
|---|---|
| 0 | Keine Aktivität |
| 1 | Laden |
| 2 | Entladen |
| 3 | Pause |
| 5 | Fertig, der Lader balanciert noch nach |
| 6 | Fehler, Code im nächsten Wert |
| 7 | Balancieren |
| 8 | Heizen |
| 9 | Motor |
| 11 | Zyklus |

### Fehlercodes

Sinngemäße Bezeichnungen. Am Gerät beobachtet wurde bisher nur Code 15.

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
