// NFC-Test: prueft den Leser PN532 am D1 Mini (I2C), ohne Zusatzbibliothek
//
// Anschluss:  PN532 VCC -> 3V3   GND -> G   SDA -> D2   SCL -> D1
// Schalter auf dem PN532:  1 = ON, 2 = OFF  (I2C)
// Nur ueber USB betreiben, der Stecker am Ladegeraet muss abgezogen sein.
// Serieller Monitor: 115200 Baud
#include <Wire.h>

static const uint8_t ADRESSE = 0x24;
uint8_t antwort[64];
int stufe = 0, leer = 0, stumm = 0, anzahl = 0;
bool bereit = false;
String letzte;

// Wartet, bis der Leser Daten hat, und holt n Bytes ab (ohne das Bereit-Byte)
bool hole(uint8_t *d, int n, uint32_t ms) {
  uint32_t t = millis();
  while (millis() - t < ms) {
    if (Wire.requestFrom((int)ADRESSE, n + 1) == n + 1) {
      bool da = Wire.read() & 1;
      for (int i = 0; i < n; i++) d[i] = Wire.read();
      if (da) return true;
    }
    delay(5);
  }
  return false;
}

// Schickt einen Befehl. Ergebnis: Zahl der Antwortbytes in antwort[],
// -1 = Befehl nicht angenommen, -2 = keine Quittung, -3 = keine Antwort, -4 = Antwort gestoert
int befehl(const uint8_t *b, int n, uint32_t ms) {
  uint8_t len = n + 1, summe = 0xD4;
  Wire.beginTransmission(ADRESSE);
  const uint8_t kopf[] = {0x00, 0x00, 0xFF, len, (uint8_t)(~len + 1), 0xD4};
  Wire.write(kopf, sizeof kopf);
  for (int i = 0; i < n; i++) {
    Wire.write(b[i]);
    summe += b[i];
  }
  Wire.write((uint8_t)(~summe + 1));
  Wire.write((uint8_t)0x00);
  if (Wire.endTransmission() != 0) return -1;
  static const uint8_t ACK[] = {0x00, 0x00, 0xFF, 0x00, 0xFF, 0x00};
  uint8_t d[48];
  if (!hole(d, 6, 100) || memcmp(d, ACK, 6)) return -2;
  if (!hole(d, 40, ms)) return -3;
  int l = d[3];
  if (d[0] != 0 || d[1] != 0 || d[2] != 0xFF || (uint8_t)(d[3] + d[4]) != 0 || l < 2 || l > 33) return -4;
  uint8_t s = 0;
  for (int i = 0; i <= l; i++) s += d[5 + i];
  if (s != 0 || d[5] != 0xD5 || d[6] != b[0] + 1) return -4;
  memcpy(antwort, d + 7, l - 2);
  return l - 2;
}

// Empfindlichkeit des Empfaengers: 0 = Werkseinstellung, 1 = 38 dB, 2 = 43 dB, 3 = 48 dB
bool empfang(int s) {
  static const uint8_t g[] = {0x59, 0x59, 0x69, 0x79};
  const uint8_t b[] = {0x32, 0x0A, g[s], 0xF4, 0x3F, 0x11, 0x4D, 0x85, 0x61, 0x6F, 0x26, 0x62, 0x87};
  return befehl(b, sizeof b, 200) >= 0;
}

void starte() {
  Serial.println(F("\n--- NFC-Test ---"));
  const uint8_t sam[] = {0x14, 0x01, 0x14, 0x01}, ver[] = {0x02}, versuche[] = {0x32, 0x05, 0xFF, 0x01, 0x08};
  int r = -1;
  for (int i = 0; i < 5 && r < 0; i++) {
    r = befehl(sam, sizeof sam, 300);
    delay(20);
  }
  if (r < 0) {
    Serial.printf("FEHLER: Leser antwortet nicht (%d). Kabel und Schalter pruefen.\n", r);
    return;
  }
  r = befehl(ver, sizeof ver, 300);
  if (r >= 4) Serial.printf("Leser: PN5%02X, Firmware %u.%u\n", antwort[0], antwort[1], antwort[2]);
  else Serial.printf("FEHLER beim Lesen der Version (%d)\n", r);
  Serial.printf("Suche begrenzen: %s\n", befehl(versuche, sizeof versuche, 300) >= 0 ? "ok" : "FEHLER");
  // Funkfeld ein- und ausschalten: Dabei steigt der Stromverbrauch deutlich
  int fehler = 0;
  for (int i = 0; i < 20; i++) {
    const uint8_t feld[] = {0x32, 0x01, (uint8_t)(i % 2 ? 0x00 : 0x01)};
    if (befehl(feld, sizeof feld, 300) < 0 || befehl(ver, sizeof ver, 300) < 4) fehler++;
    delay(20);
  }
  Serial.printf("Funkfeld 10x ein und aus: %d Fehler\n", fehler);
  bereit = true;
  Serial.println(F("Karte jetzt flach auf die Antenne legen und liegen lassen."));
}

void setup() {
  Serial.begin(115200);
  delay(500);
  Wire.begin(D2, D1);
  delay(100);
}

void loop() {
  if (!bereit) {
    starte();
    if (!bereit) delay(3000);
    return;
  }
  const uint8_t suche[] = {0x4A, 0x01, 0x00};
  int r = befehl(suche, sizeof suche, 1500);
  if (r >= 6 && antwort[0] >= 1 && antwort[5] <= 10 && r >= 6 + antwort[5]) {
    String t;
    for (int i = 0; i < antwort[5]; i++) {
      char b[4];
      snprintf(b, sizeof b, i ? ":%02X" : "%02X", antwort[6 + i]);
      t += b;
    }
    if (t != letzte) Serial.printf("KARTE ERKANNT (%d.): %s  (Empfang Stufe %d)\n", ++anzahl, t.c_str(), stufe);
    letzte = t;
    leer = stumm = 0;
    delay(150);
    return;
  }
  if (r >= 1) leer++;
  else {
    stumm++;
    Serial.printf("Keine Antwort waehrend der Suche (%d)\n", r);
  }
  if (letzte.length() && leer >= 3) {
    Serial.println(F("Karte entfernt"));
    letzte = "";
    leer = 0;
  }
  if (stumm >= 5) {
    Serial.println(F("Der Leser faellt bei eingeschaltetem Funkfeld aus. Neustart ..."));
    stumm = 0;
    bereit = false;
  } else if (leer >= 25) {
    Serial.printf("Leser sucht, meldet aber keine Karte (Empfang Stufe %d)\n", stufe);
    leer = 0;
    stufe = (stufe + 1) % 4;
    if (!empfang(stufe)) Serial.println(F("Empfang liess sich nicht umstellen"));
  }
  delay(50);
}
