// Protokoll und Meldelogik, ohne Hardwarezugriff
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <string>

// Leseabfrage der Graupner-App (A0 = lesen, 80 = Statusdaten).
static const uint8_t ABFRAGE[] = {0x0C, 0x00, 0x08, 0xA0, 0x80, 0x00,
                                  0x00, 0x01, 0x01, 0x01, 0x2A, 0x0D};
static const char FRAGE[] = "AT+PASS?";
static const char ANTWORT[] = "OK+Get:12345678";
static const size_t NUTZDATEN = 286;

// Stopp-Befehl der App (A3 EE). Er beendet einen Vorgang oder bestaetigt "fertig".
// Lesen und Umschalten der Speicherplaetze: siehe speicher.h. Andere Befehle gibt es nicht.
static const size_t STOPP_LAENGE = 10;
inline void baueStopp(uint8_t *d, int ausgang, uint8_t speicher) {
  const uint8_t k[] = {0x0C, 0x00, 0x06, 0xA3, 0xEE, (uint8_t)(ausgang - 1), speicher};
  uint16_t summe = 0;
  for (int i = 0; i < 7; i++) {
    d[i] = k[i];
    if (i) summe += k[i];
  }
  d[7] = summe >> 8;
  d[8] = summe & 0xFF;
  d[9] = 0x0D;
}

// Antwort auf den Stopp-Befehl: 1 = angenommen, -1 = abgelehnt, 0 = nichts gefunden
inline int findeQuittung(const uint8_t *d, size_t n) {
  for (size_t i = 0; i + 8 <= n; i++) {
    if (d[i] != 0x0C || d[i + 1] != 0 || d[i + 3] != 0) continue;
    size_t len = d[i + 2], p = i + 1 + len;        // p = Beginn der Pruefsumme
    if (len < 4 || p + 3 > n || d[p + 2] != 0x0D) continue;
    uint16_t summe = 0;
    for (size_t k = i + 1; k < p; k++) summe += d[k];
    if ((uint16_t)(d[p] << 8 | d[p + 1]) != summe) continue;
    if (d[i + 4] == 0x06) return 1;
    if (d[i + 4] == 0xEE) return -1;
  }
  return 0;
}

// Sucht einen gueltigen Statusblock, liefert dessen Nutzdaten oder nullptr
inline const uint8_t *findeBlock(const uint8_t *d, size_t n, size_t nutzdaten = NUTZDATEN) {
  const size_t len = nutzdaten + 6, gesamt = 1 + len + 4;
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
  int status = 0, code = 0, minuten = 0, sekunden = 0, speicher = 0, mV = 0, mA = 0, mAh = 0, zelle[7] = {0};
  int riZelle[7] = {0}, riAkku = 0;              // Innenwiderstand in 0,1 Milliohm
};

inline int wort(const uint8_t *n, int i) { return (int16_t)(n[2 * i] << 8 | n[2 * i + 1]); }

inline Werte liesAusgang(const uint8_t *n, int nr) {
  int v = nr == 2 ? 57 : 0;
  Werte w;
  w.status = wort(n, 3 + v);
  w.code = wort(n, 4 + v);
  w.minuten = wort(n, 6 + v);
  w.sekunden = wort(n, 7 + v);
  w.speicher = n[2 * 142 + (nr == 2 ? 1 : 0)];
  w.mV = wort(n, 12 + v);
  w.mA = wort(n, 13 + v);
  w.mAh = wort(n, 14 + v);
  for (int i = 0; i < 7; i++) {
    w.zelle[i] = wort(n, 19 + v + i);
    w.riZelle[i] = (uint16_t)wort(n, 26 + v + i);
  }
  w.riAkku = (uint16_t)wort(n, 42 + v);
  return w;
}

// Balanciert der Lader nach dem Ladeende noch? (oberes Byte: 30 = laeuft)
inline bool balanciert(const Werte &w) { return w.status == 5 && (w.code >> 8 & 0xFF) == 0x30; }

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

// Lade- oder Entladeprogramm, leer wenn unbekannt
inline std::string programmText(const Werte &w) {
  int c = w.code & 0xFF;
  if (w.status != 1 && w.status != 2) return "";
  switch (c) {
    case 0: case 1: return "Automatik";
    case 2: return "Normal";
    case 3: return "Linear";
    case 4: return w.status == 1 ? "CC-CV" : "Link";
  }
  if (w.status == 1) switch (c) {
    case 5: return "Lagern";
    case 6: return "CV-Link";
    case 8: return "Schnell";
    case 13: return "Lagern (schnell)";
  }
  return "";
}

// Warum der Vorgang zu Ende ist, nur bei Status "Fertig"
inline std::string endeText(const Werte &w) {
  static const char *t[] = {
      "Delta-Peak", "Zero-Peak", "voll (CC-CV)", "Spannung erreicht", "Temperaturgrenze",
      "CV-Schnellladung beendet", "Kapazitätsgrenze", "Zellen angeglichen", "Spannung stabil",
      "Zeitgrenze", "Heizen beendet", "Motorlauf beendet", "Lagerspannung erreicht",
      "Balancieren", "Lagerspannung erreicht (schnell)"};
  int c = w.code & 0xFF;
  return w.status == 5 && c < 15 ? t[c] : "";
}

inline std::string komma(int tausendstel, int stellen) {
  char b[24];
  snprintf(b, sizeof b, "%.*f", stellen, tausendstel / 1000.0);
  for (char *p = b; *p; p++) if (*p == '.') *p = ',';
  return b;
}

inline std::string werteText(const Werte &w, bool mitZellen = true) {
  char z[8];
  snprintf(z, sizeof z, "%02d", w.sekunden);
  std::string t = std::to_string(w.mAh) + " mAh in " + std::to_string(w.minuten) + ":" + z +
                  " min, " + komma(w.mV, 2) + " V", zellen;
  std::string ende = endeText(w);
  if (mitZellen && !ende.empty()) t += "\nEnde: " + ende;
  for (int m : w.zelle)
    if (mitZellen && m > 0) zellen += (zellen.empty() ? "" : " / ") + komma(m, 3);
  return zellen.empty() ? t : t + "\nZellen: " + zellen + " V";
}

struct Meldung { std::string art, titel, text; int ausgang = 0; bool direkt = false;
                 uint32_t kurve = 0;             // Nummer der Kurve, zu der sie gehoert
                 std::string akku;
                 int vorgang = 0; };             // Status waehrend des Vorgangs, 0 = unbekannt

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
      m.vorgang = aktiv_ > 0 ? aktiv_ : 0;
      fehler_ = w.code;
      aktiv_ = -1;
      return true;
    }
    fehler_ = -1;
    if (!bestaetigt) return false;
    int davor = stand_;
    stand_ = w.status;
    // Der Lader behaelt Dauer und mAh des letzten Vorgangs. Haben sie sich geaendert,
    // ist zwischen zwei Abfragen ein kompletter Vorgang gelaufen.
    long spur = (w.minuten * 60L + w.sekunden) * 40000L + w.mAh;
    bool neueWerte = w.mAh > 0 && spur != spur_;   // beim Start loescht er sie schrittweise
    // Beim Balancieren nach dem Ende steigen die mAh weiter, die Dauer bleibt stehen.
    // Das ist noch derselbe Vorgang.
    bool neuerVorgang = neueWerte && (spur / 40000L != spur_ / 40000L || spur < spur_);
    spur_ = spur;
    if (aktiv_ < 0 && ((w.status == 5 && (davor == 0 || (davor == 5 && neuerVorgang))) ||
                       (w.status == 0 && davor == 0 && neueWerte))) {
      m = {"fertig", name() + (w.status == 5 ? "Vorgang fertig" : "Vorgang beendet"),
           werteText(w), nr_};
      return true;
    }
    if (w.status != 0 && w.status != 5) {
      if (w.status != 3 || aktiv_ < 0) aktiv_ = w.status;
      return false;
    }
    if (aktiv_ < 0) return false;
    std::string vorgang = statusText(aktiv_);
    int art = aktiv_;
    aktiv_ = -1;
    if (w.status == 5) m = {"fertig", name() + vorgang + " fertig", werteText(w), nr_};
    else m = {"beendet", name() + vorgang + " beendet", werteText(w), nr_};
    m.vorgang = art;
    return true;
  }

  // Lader antwortet nicht mehr
  bool verloren(Meldung &m) {
    bool melden = aktiv_ >= 0;
    if (melden)
      m = {"verbindung", name() + "Verbindung verloren",
           "Der Lader antwortet beim " + statusText(aktiv_) + " nicht mehr.", nr_};
    if (melden) m.vorgang = aktiv_;
    aktiv_ = vorher_ = stand_ = -1;
    return melden;
  }

 private:
  std::string name() const { return "Ausgang " + std::to_string(nr_) + ": "; }
  int nr_, aktiv_ = -1, vorher_ = -1, fehler_ = -1, stand_ = -1;
  long spur_ = 0;
};

// Zeichnet Spannung und Strom eines Vorgangs auf (nur im Arbeitsspeicher).
// Ist der Platz voll, faellt jeder zweite Punkt weg und der Abstand waechst.
class Verlauf {
 public:
  static const int MAX = 120;
  struct Punkt { int32_t s; int16_t mV, mA; };

  void nimm(const Werte &w, int32_t jetzt) {
    if (w.status == 6) { lief_ = false; return; }   // Kurve bis zum Fehler behalten
    int32_t dauer = w.minuten * 60L + w.sekunden;
    bool aktiv = w.status != 0 && w.status != 5;
    if (aktiv) {
      bool vonVorn = lief_ && w.status == letzte.status && w.status != 11 &&
                     dauer < dauer_ && w.mAh < letzte.mAh;
      if (!lief_ || vonVorn) {
        leeren();
        start_ = jetzt - dauer;
      }
      punkt(w, jetzt - start_, false);
    } else if (lief_) {
      nach_ = w.status == 5;
      if (nach_) punkt(w, jetzt - start_, true);
    } else if (w.mAh > 0 && (dauer != dauer_ || w.mAh < letzte.mAh)) {
      leeren();                                     // Vorgang zwischen zwei Abfragen
    } else if (w.status == 0) {
      nach_ = false;
      return;                                       // nichts los, letzten Vorgang behalten
    } else if (nach_ && n_ && balanciert(w)) {
      punkt(w, jetzt - start_, false);              // fertig, aber der Lader arbeitet noch
    }
    lief_ = aktiv;
    dauer_ = dauer;
    letzte = w;
    habe = true;
  }

  // Nachricht zugestellt: Zeitpunkt in der Kurve merken, falls es noch dieselbe ist
  void gemeldet(uint32_t nummer, int32_t jetzt) {
    if (nummer != nummer_ || !n_ || marken == MARKEN) return;
    marke[marken++] = jetzt - start_;
    stand_++;
  }
  static const int MARKEN = 3;
  int32_t marke[MARKEN];
  int marken = 0;
  uint32_t nummer() const { return nummer_; }
  int32_t beginn() const { return start_; }         // gilt nur, wenn es Punkte gibt

  int anzahl() const { return n_; }
  uint32_t stand() const { return stand_; }          // aendert sich mit jeder Aenderung
  const Punkt &operator[](int i) const { return p_[i]; }

  Werte letzte;                                     // letzte Werte des Vorgangs
  bool habe = false;

 private:
  void leeren() { nach_ = false; n_ = marken = 0; nummer_++; abstand_ = 5; stand_++; }
  void punkt(const Werte &w, int32_t s, bool schluss) {
    if (n_ && s - p_[n_ - 1].s < abstand_) {
      if (!schluss) return;
      n_--;
    }
    if (n_ == MAX) {
      for (int i = 0; i < MAX / 2; i++) p_[i] = p_[2 * i];
      n_ = MAX / 2;
      abstand_ = (p_[n_ - 1].s - p_[0].s) / (n_ - 1) * 9 / 10;
    }
    p_[n_++] = {s, (int16_t)w.mV, (int16_t)w.mA};
    stand_++;
  }
  Punkt p_[MAX];
  int n_ = 0;
  int32_t start_ = 0, abstand_ = 5, dauer_ = -1;
  uint32_t stand_ = 0, nummer_ = 0;
  bool lief_ = false, nach_ = false;                // nach_: Kurve laeuft nach dem Ende weiter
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
         ",\"titel\":" + q(m.titel) + ",\"text\":" + q(m.text) + (m.akku.empty() ? "" : ",\"akku\":" + q(m.akku)) + "}";
}

// Schluessel von Pushover: 30 Zeichen, nur Buchstaben und Ziffern
inline bool schluesselOk(const char *s) {
  size_t n = strlen(s);
  for (size_t i = 0; i < n; i++)
    if (!((s[i] >= '0' && s[i] <= '9') || (s[i] >= 'A' && s[i] <= 'Z') || (s[i] >= 'a' && s[i] <= 'z')))
      return false;
  return n == 30;
}

inline std::string urlKodiert(const std::string &s) {
  std::string r;
  char b[4];
  for (unsigned char c : s) {
    if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
        c == '-' || c == '_' || c == '.') r += (char)c;
    else { snprintf(b, sizeof b, "%%%02X", c); r += b; }
  }
  return r;
}

// Formulardaten fuer https://api.pushover.net/1/messages.json
inline std::string pushoverDaten(const Meldung &m, const char *token, const char *user) {
  bool wichtig = m.art == "fehler" || m.art == "verbindung";
  return std::string("token=") + token + "&user=" + user + "&title=" + urlKodiert(m.titel) +
         "&message=" + urlKodiert(m.text) + (wichtig ? "&priority=1" : "");
}

// Jede Firmware dieses Projekts traegt diese Kennung. Eine Datei ohne sie wird beim
// Update per WLAN abgelehnt, zum Beispiel die Firmware eines anderen Geraets.
static const char KENNUNG[] = "~POLARON-D1MINI~";

class KennungSuche {
 public:
  void start() { k_ = 0; gefunden = false; }
  void lies(const uint8_t *d, size_t n) {      // darf in beliebigen Stuecken kommen
    const size_t ende = sizeof KENNUNG - 1;
    for (size_t i = 0; i < n && !gefunden; i++) {
      if (d[i] == (uint8_t)KENNUNG[k_]) k_++;
      else k_ = d[i] == (uint8_t)KENNUNG[0] ? 1 : 0;
      gefunden = k_ == ende;
    }
  }
  bool gefunden = false;

 private:
  size_t k_ = 0;
};
