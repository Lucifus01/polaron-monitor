// Protokoll und Meldelogik, ohne Hardwarezugriff
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <string>

// Leseabfrage der Graupner-App (A0 = lesen, 80 = Statusdaten).
// Dies ist der einzige Befehl, den die Firmware an den Lader schickt.
static const uint8_t ABFRAGE[] = {0x0C, 0x00, 0x08, 0xA0, 0x80, 0x00,
                                  0x00, 0x01, 0x01, 0x01, 0x2A, 0x0D};
static const char FRAGE[] = "AT+PASS?";
static const char ANTWORT[] = "OK+Get:12345678";
static const size_t NUTZDATEN = 286;

// Sucht einen gueltigen Statusblock, liefert dessen Nutzdaten oder nullptr
inline const uint8_t *findeBlock(const uint8_t *d, size_t n) {
  const size_t len = NUTZDATEN + 6, gesamt = 1 + len + 4;
  for (size_t i = 0; i + gesamt <= n; i++) {
    if (d[i] != 0x0C || (size_t)(d[i + 1] << 8 | d[i + 2]) != len) continue;
    size_t p = i + 1 + len;
    uint16_t summe = 0;
    for (size_t k = i + 1; k < p; k++) summe += d[k];
    if ((uint16_t)(d[p] << 8 | d[p + 1]) == summe && d[p + 2] == 0x0D && d[p + 3] == 0x06)
      return d + i + 7;
  }
  return nullptr;
}

struct Werte {
  int status = 0, code = 0, minuten = 0, sekunden = 0, mV = 0, mA = 0, mAh = 0, zelle[7] = {0};
};

inline int wort(const uint8_t *n, int i) { return (int16_t)(n[2 * i] << 8 | n[2 * i + 1]); }

inline Werte liesAusgang(const uint8_t *n, int nr) {
  int v = nr == 2 ? 57 : 0;
  Werte w;
  w.status = wort(n, 3 + v);
  w.code = wort(n, 4 + v);
  w.minuten = wort(n, 6 + v);
  w.sekunden = wort(n, 7 + v);
  w.mV = wort(n, 12 + v);
  w.mA = wort(n, 13 + v);
  w.mAh = wort(n, 14 + v);
  for (int i = 0; i < 7; i++) w.zelle[i] = wort(n, 19 + v + i);
  return w;
}

inline std::string statusText(int s) {
  switch (s) {
    case 0: return "Keine Aktivität";
    case 1: return "Laden";
    case 2: return "Entladen";
    case 3: return "Pause";
    case 5: return "Fertig";
    case 6: return "Fehler";
    case 7: return "Balancieren";
    case 8: return "Heizen";
    case 9: return "Motor";
    case 11: return "Zyklus";
  }
  return "Status " + std::to_string(s);
}

inline std::string fehlerText(int c) {
  static const char *t[] = {
      "Eingangsspannung", "Kein Akku", "Akku verpolt", "Akku nicht verbunden", "Kurzschluss",
      "Akkuspannung zu niedrig", "Akkuspannung zu hoch", "Temperatursensor",
      "Temperatur zu niedrig", "Temperatur zu hoch", "Lader innen zu heiß",
      "Zelle: Spannung zu hoch", "Zelle: Spannung zu niedrig", "Kalibrierung", "Kein Sensor",
      "Verbindungsfehler", "Motorstrom zu hoch", "Balancer/Zelle", "Motorstart",
      "Synchronisation"};
  return c >= 0 && c < 20 ? t[c] : "Unbekannter Fehler";
}

inline std::string komma(int tausendstel, int stellen) {
  char b[24];
  snprintf(b, sizeof b, "%.*f", stellen, tausendstel / 1000.0);
  for (char *p = b; *p; p++) if (*p == '.') *p = ',';
  return b;
}

inline std::string werteText(const Werte &w) {
  char z[8];
  snprintf(z, sizeof z, "%02d", w.sekunden);
  std::string t = std::to_string(w.mAh) + " mAh in " + std::to_string(w.minuten) + ":" + z +
                  " min, " + komma(w.mV, 2) + " V", zellen;
  for (int m : w.zelle)
    if (m > 0) zellen += (zellen.empty() ? "" : " / ") + komma(m, 3);
  return zellen.empty() ? t : t + "\nZellen: " + zellen + " V";
}

struct Meldung { std::string art, titel, text; int ausgang = 0; };

// Merkt sich einen Ausgang und erkennt Ladeende und Fehler
class Ausgang {
 public:
  explicit Ausgang(int nr) : nr_(nr) {}

  // Fehler gelten sofort, jeder andere Status erst nach zwei gleichen Lesungen
  bool pruefe(const Werte &w, Meldung &m) {
    bool bestaetigt = w.status == vorher_;
    vorher_ = w.status;
    if (w.status == 6) {
      if (w.code == fehler_) return false;
      m = {"fehler", name() + "FEHLER" + (aktiv_ >= 0 ? " beim " + statusText(aktiv_) : ""),
           fehlerText(w.code) + " (Code " + std::to_string(w.code) + ")\n" + werteText(w), nr_};
      fehler_ = w.code;
      aktiv_ = -1;
      return true;
    }
    fehler_ = -1;
    if (!bestaetigt) return false;
    int davor = stand_;
    stand_ = w.status;
    if (w.status == 5 && davor == 0 && aktiv_ < 0) {   // zwischen zwei Abfragen gelaufen
      m = {"fertig", name() + "Vorgang fertig", werteText(w), nr_};
      return true;
    }
    if (w.status != 0 && w.status != 5) {
      if (w.status != 3 || aktiv_ < 0) aktiv_ = w.status;
      return false;
    }
    if (aktiv_ < 0) return false;
    std::string vorgang = statusText(aktiv_);
    aktiv_ = -1;
    if (w.status == 5) m = {"fertig", name() + vorgang + " fertig", werteText(w), nr_};
    else m = {"beendet", name() + vorgang + " beendet", werteText(w), nr_};
    return true;
  }

  // Lader antwortet nicht mehr
  bool verloren(Meldung &m) {
    bool melden = aktiv_ >= 0;
    if (melden)
      m = {"verbindung", name() + "Verbindung verloren",
           "Der Lader antwortet beim " + statusText(aktiv_) + " nicht mehr.", nr_};
    aktiv_ = vorher_ = stand_ = -1;
    return melden;
  }

 private:
  std::string name() const { return "Ausgang " + std::to_string(nr_) + ": "; }
  int nr_, aktiv_ = -1, vorher_ = -1, fehler_ = -1, stand_ = -1;
};

inline std::string json(const Meldung &m) {
  auto q = [](const std::string &s) {
    std::string r = "\"";
    for (char c : s) {
      if (c == '\n') r += "\\n";
      else { if (c == '"' || c == '\\') r += '\\'; r += c; }
    }
    return r + "\"";
  };
  return "{\"art\":" + q(m.art) + ",\"ausgang\":" + std::to_string(m.ausgang) +
         ",\"titel\":" + q(m.titel) + ",\"text\":" + q(m.text) + "}";
}
