// NFC-Leser PN532 ueber I2C (SDA = D2, SCL = D1, Schalter 1 = ON, 2 = OFF). Freiwillig.
//
// Arbeitet in kleinen Schritten von wenigen Millisekunden, damit der Lader nie auf
// eine Antwort warten muss. Ohne Leser passiert nichts, faellt er aus, wird er neu gestartet.
#pragma once
#include <Arduino.h>
#include <Wire.h>
#include "akku.h"

class NfcLeser {
 public:
  bool bereit = false, jemals = false;          // jemals = seit dem Einschalten einmal gefunden
  int neustarts = 0;

  void start() {
    Wire.begin(D2, D1);
    Wire.setClockStretchLimit(50000);
  }

  // Ein Schritt. true = Aufkleber gelesen, seine Nummer steht dann in uid.
  bool lauf(uint32_t jetzt, char *uid) {
    if ((int32_t)(jetzt - weiter_) < 0) return false;
    if (phase_ == SENDEN) {
      if (!sende()) { fehler(jetzt); return false; }
      phase_ = QUITTUNG;
      seit_ = jetzt;
      weiter_ = jetzt + 2;
      return false;
    }
    uint8_t d[40];
    if (!lies(d, phase_ == QUITTUNG ? 6 : 40)) {
      if (jetzt - seit_ > (phase_ == QUITTUNG ? 100u : 1500u)) fehler(jetzt);
      else weiter_ = jetzt + (phase_ == QUITTUNG ? 5 : 20);
      return false;
    }
    if (phase_ == QUITTUNG) {
      static const uint8_t ACK[] = {0x00, 0x00, 0xFF, 0x00, 0xFF, 0x00};
      if (memcmp(d, ACK, 6)) { fehler(jetzt); return false; }
      phase_ = ANTWORT;
      seit_ = jetzt;
      weiter_ = jetzt + 5;
      return false;
    }
    int n = pruefe(d);                          // Bytes ab d + 7
    if (n < 0) { fehler(jetzt); return false; }
    phase_ = SENDEN;
    weiter_ = jetzt + 5;
    bool gelesen = false;
    if (schritt_ == SUCHE) {
      gelesen = nummer(d + 7, n, uid);
    } else if (schritt_ == VERSUCHE) {
      bereit = jemals = true;
      versuche_ = 0;
    } else if (schritt_ == FELD_AUS) {
      weiter_ = jetzt + 400;                    // Pause bis zur naechsten Suche
    }
    schritt_ = schritt_ == FELD_AUS ? SUCHE : schritt_ + 1;
    return gelesen;
  }

 private:
  enum { SENDEN, QUITTUNG, ANTWORT };
  enum { EINRICHTEN, VERSION_LESEN, VERSUCHE, SUCHE, FELD_AUS };
  static const uint8_t ADRESSE = 0x24;
  int phase_ = SENDEN, schritt_ = EINRICHTEN, versuche_ = 0;
  uint32_t weiter_ = 0, seit_ = 0;
  uint8_t befehl_ = 0;

  void fehler(uint32_t jetzt) {
    phase_ = SENDEN;
    if (schritt_ > VERSUCHE) {                  // lief schon: Leser neu einrichten
      neustarts++;
      versuche_ = 0;
      weiter_ = jetzt + 200;
    } else if (++versuche_ < 4) {               // schlaeft anfangs noch
      weiter_ = jetzt + 30;
    } else {
      bereit = false;
      versuche_ = 0;
      weiter_ = jetzt + 5000;
    }
    schritt_ = EINRICHTEN;
  }

  bool sende() {
    static const uint8_t b[][5] = {{0x14, 0x01, 0x14, 0x01}, {0x02}, {0x32, 0x05, 0xFF, 0x01, 0x08},
                                   {0x4A, 0x01, 0x00}, {0x32, 0x01, 0x00}};
    static const uint8_t l[] = {4, 1, 5, 3, 3};
    const uint8_t n = l[schritt_], len = n + 1;
    uint8_t summe = 0xD4;
    befehl_ = b[schritt_][0];
    Wire.beginTransmission(ADRESSE);
    const uint8_t kopf[] = {0x00, 0x00, 0xFF, len, (uint8_t)(~len + 1), 0xD4};
    Wire.write(kopf, sizeof kopf);
    for (int i = 0; i < n; i++) {
      Wire.write(b[schritt_][i]);
      summe += b[schritt_][i];
    }
    Wire.write((uint8_t)(~summe + 1));
    Wire.write((uint8_t)0x00);
    return Wire.endTransmission() == 0;
  }

  // Erstes Byte sagt, ob der Leser Daten hat
  bool lies(uint8_t *d, int n) {
    if (Wire.requestFrom((int)ADRESSE, n + 1) != n + 1) return false;
    bool da = Wire.read() & 1;
    for (int i = 0; i < n; i++) d[i] = Wire.read();
    return da;
  }

  int pruefe(const uint8_t *d) const {
    int l = d[3];
    if (d[0] || d[1] || d[2] != 0xFF || (uint8_t)(d[3] + d[4]) || l < 2 || l > 33) return -1;
    uint8_t s = 0;
    for (int i = 0; i <= l; i++) s += d[5 + i];
    return s || d[5] != 0xD5 || d[6] != befehl_ + 1 ? -1 : l - 2;
  }

  static bool nummer(const uint8_t *a, int n, char *uid) {
    if (n < 6 || a[0] < 1) return false;
    int l = a[5];
    if ((l != 4 && l != 7 && l != 10) || n < 6 + l) return false;
    if (l == 4 && a[6] == 0x08) return false;   // Zufallsnummer, z. B. Handy oder Bankkarte
    for (int i = 0; i < l; i++) sprintf(uid + 2 * i, "%02X", a[6 + i]);
    return true;
  }
};
