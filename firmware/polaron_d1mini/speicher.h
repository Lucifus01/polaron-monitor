// Speicherplaetze des Laders lesen und umschalten. Ohne Hardwarezugriff.
//
// Beim Umschalten verlangt der Lader die Daten des bisherigen Platzes. Sie werden deshalb
// unmittelbar vorher gelesen, und danach wird geprueft, ob beide Plaetze unveraendert sind.
// Gestartet wird nie etwas.
#pragma once
#include "polaron.h"

class Speicher {
 public:
  static const int PLAETZE = 20;               // 0 = Automatik des Laders
  static const size_t LAENGE = 8;              // Akkutyp, Zellen, mAh, mV
  enum Art { NICHTS, AUSLESEN, UMSCHALTEN };
  enum Bedarf { KEINER, PROFIL, STATUS, BEFEHL };

  uint8_t daten[2][PLAETZE][LAENGE] = {};
  bool gelesen = false;                        // daten sind vollstaendig
  int art = NICHTS;
  std::string info;                            // letztes Ergebnis im Klartext
  bool warnung = false;                        // ein Platz hat sich veraendert
  bool erfolg = false;                         // letztes Umschalten hat geklappt
  bool neueDaten = false, geschafft = false;   // von aussen abholen und zuruecksetzen

  static std::string text(const uint8_t *d, bool automatik = false) {
    static const char *t[] = {"NiCd", "NiMH", "LiIon", "LiPo", "LiHV", "LiFe", "Pb"};
    int typ = d[0] << 8 | d[1], zellen = d[2] << 8 | d[3], mAh = d[4] << 8 | d[5];
    std::string s = typ < 7 ? t[typ] : "Typ " + std::to_string(typ);
    if (automatik) return s + ", Automatik";
    return s + " " + std::to_string(zellen) + "S, " + std::to_string(mAh) + " mAh";
  }
  std::string text(int a, int platz) const {
    std::string s = "Platz " + std::to_string(platz);
    return gelesen ? s + ": " + text(daten[a][platz], platz == 0) : s;
  }
  static bool sinnvoll(const uint8_t *d) {
    int typ = d[0] << 8 | d[1], zellen = d[2] << 8 | d[3];
    return typ < 7 && zellen >= 1 && zellen <= 14;
  }

  void leseAlle() {
    if (art != NICHTS) return;
    art = AUSLESEN;
    a_ = platz_ = versuche_ = 0;
    info = "";
    warnung = false;
  }

  // kurz = die Nachkontrolle der Daten beider Plaetze entfaellt. Erst nutzen, wenn ein vollstaendig
  // geprueftes Umschalten geklappt hat: Jeder Befehl weniger sperrt den Touchscreen kuerzer.
  bool stelleEin(int a, int ziel, bool kurz = false) {
    if (art != NICHTS || !gelesen || ziel < 1 || ziel >= PLAETZE || !sinnvoll(daten[a][ziel])) return false;
    art = UMSCHALTEN;
    schritt_ = STATUS_VORHER;
    a_ = a;
    ziel_ = ziel;
    versuche_ = 0;
    kurz_ = kurz;
    abgelehnt_ = schonDa_ = erfolg = false;
    info = "";
    warnung = false;
    return true;
  }

  // Was braucht der naechste Schritt?
  Bedarf bedarf() const {
    if (art == AUSLESEN) return PROFIL;
    if (art != UMSCHALTEN) return KEINER;
    switch (schritt_) {
      case STATUS_VORHER: case STATUS_KURZ: case STATUS_NACHHER: return STATUS;
      case SENDEN: return BEFEHL;
    }
    return PROFIL;
  }

  static const size_t PUFFER = 18;
  size_t baue(uint8_t *d) {                    // Lesen (A0 06) oder Umschalten (A1 00)
    size_t n = 0;
    d[n++] = 0x0C;
    d[n++] = 0x00;
    if (bedarf() == BEFEHL) {
      const uint8_t k[] = {14, 0xA1, 0x00, (uint8_t)a_, (uint8_t)ziel_};
      for (uint8_t b : k) d[n++] = b;
      for (uint8_t b : alt_) d[n++] = b;
      gesendet_ = true;
    } else {
      const uint8_t k[] = {8, 0xA0, 0x06, (uint8_t)a_, (uint8_t)leseplatz(), 1, 1};
      for (uint8_t b : k) d[n++] = b;
    }
    uint16_t s = 0;
    for (size_t i = 1; i < n; i++) s += d[i];
    d[n++] = s >> 8;
    d[n++] = s & 0xFF;
    d[n++] = 0x0D;
    return n;
  }

  // statusAlter = wie lange der letzte Status her ist (ms)
  void profil(const uint8_t *d, uint32_t statusAlter = 60000) {
    if (bedarf() != PROFIL) return;
    versuche_ = 0;
    if (art == AUSLESEN) {
      memcpy(neu_[a_][platz_], d, LAENGE);
      if (++platz_ < PLAETZE) return;
      platz_ = 0;
      if (++a_ < 2) return;
      memcpy(daten, neu_, sizeof daten);
      gelesen = neueDaten = true;
      ende("Alle Speicherplätze sind ausgelesen.");
      return;
    }
    switch (schritt_) {
      case LIES_ALT:
        memcpy(alt_, d, LAENGE);
        schritt_ = LIES_ZIEL;
        return;
      case LIES_ZIEL:
        if (memcmp(d, daten[a_][ziel_], LAENGE)) {
          ende("Nicht umgestellt: " + text(a_, ziel_) + " wurde am Lader geändert, dort steht jetzt " +
               text(d) + ". Bitte die Speicherplätze neu auslesen.");
          return;
        }
        if (schonDa_) fertig();
        else schritt_ = kurz_ && statusAlter < 6000 ? SENDEN : STATUS_KURZ;
        return;
      case PRUEF_ALT:
        if (memcmp(d, alt_, LAENGE)) return veraendert(altPlatz_, alt_, d);
        schritt_ = PRUEF_ZIEL;
        return;
      case PRUEF_ZIEL:
        if (memcmp(d, daten[a_][ziel_], LAENGE)) return veraendert(ziel_, daten[a_][ziel_], d);
        fertig();
    }
  }

  void status(const Werte &w1, const Werte &w2) {
    if (art == AUSLESEN) {
      if (w1.status || w2.status) ende("Auslesen abgebrochen: An beiden Ausgängen darf nichts laufen.");
      return;
    }
    if (bedarf() != STATUS) return;
    const Werte &w = a_ ? w2 : w1;
    if (schritt_ != STATUS_NACHHER && w.status != 0) {
      ende("Nicht umgestellt: Ausgang " + std::to_string(a_ + 1) + " ist nicht frei.");
      return;
    }
    if (schritt_ == STATUS_VORHER) {
      if (w.speicher >= PLAETZE) return ende("Nicht umgestellt: unbekannter Speicherplatz.");
      altPlatz_ = w.speicher;
      schonDa_ = altPlatz_ == ziel_;
      schritt_ = schonDa_ ? LIES_ZIEL : LIES_ALT;
    } else if (schritt_ == STATUS_KURZ) {
      if (w.speicher != altPlatz_) ende("Nicht umgestellt: Der Speicherplatz wurde gerade am Lader geändert.");
      else schritt_ = SENDEN;
    } else if (w.speicher == ziel_) {
      versuche_ = 0;
      if (kurz_) fertig();
      else schritt_ = PRUEF_ALT;
    } else if (++versuche_ >= 2) {
      ende("Nicht umgestellt: Der Lader hat Platz " + std::to_string(ziel_) +
           (abgelehnt_ ? " abgelehnt." : " nicht übernommen."));
    }
  }

  // Umschaltbefehl ist raus. antwort: 1 = angenommen, -1 = abgelehnt, 0 = keine erkannt
  void quittung(int antwort) {
    if (bedarf() != BEFEHL) return;
    abgelehnt_ = antwort < 0;
    versuche_ = 0;
    schritt_ = STATUS_NACHHER;                 // was wirklich gilt, sagt der Status
  }

  void keineAntwort() {
    if (art == NICHTS || ++versuche_ < 5) return;
    if (art == UMSCHALTEN && schritt_ >= STATUS_NACHHER) {
      warnung = true;
      ende("Platz " + std::to_string(ziel_) + " wurde gesendet, ließ sich aber nicht prüfen. Bitte am Lader kontrollieren.");
    } else {
      ende("Abgebrochen: Der Lader antwortet nicht auf die Abfrage der Speicherplätze.");
    }
  }

  // false = geht nicht mehr, der Umschaltbefehl ist schon unterwegs
  bool abbruch(const char *grund) {
    if (art == UMSCHALTEN && gesendet_) return false;
    if (art != NICHTS) ende(std::string("Abgebrochen: ") + grund);
    return true;
  }

  std::string fortschritt() const {
    if (art == AUSLESEN)
      return "Speicherplätze werden gelesen: " + std::to_string(a_ * PLAETZE + platz_) + " von " +
             std::to_string(2 * PLAETZE);
    if (art == UMSCHALTEN)
      return "Ausgang " + std::to_string(a_ + 1) + " wird auf " + text(a_, ziel_) + " eingestellt. Bitte noch nicht starten.";
    return "";
  }

 private:
  enum { STATUS_VORHER, LIES_ALT, LIES_ZIEL, STATUS_KURZ, SENDEN, STATUS_NACHHER, PRUEF_ALT, PRUEF_ZIEL };
  int schritt_ = 0, a_ = 0, platz_ = 0, ziel_ = 0, altPlatz_ = 0, versuche_ = 0;
  bool abgelehnt_ = false, schonDa_ = false, gesendet_ = false, kurz_ = false;
  uint8_t alt_[LAENGE] = {}, neu_[2][PLAETZE][LAENGE] = {};

  int leseplatz() const {
    if (art == AUSLESEN) return platz_;
    return schritt_ == LIES_ALT || schritt_ == PRUEF_ALT ? altPlatz_ : ziel_;
  }
  void ende(const std::string &t) {
    info = t;
    art = NICHTS;
    gesendet_ = false;
  }
  void fertig() {
    geschafft = !schonDa_;
    erfolg = true;
    ende("Ausgang " + std::to_string(a_ + 1) + " steht auf " + text(a_, ziel_) +
         ". Bitte am Lader prüfen und dort starten.");
  }
  void veraendert(int platz, const uint8_t *soll, const uint8_t *ist) {
    warnung = true;
    ende("ACHTUNG: Platz " + std::to_string(platz) + " an Ausgang " + std::to_string(a_ + 1) +
         " hat sich beim Umschalten verändert. Vorher: " + text(soll) + ". Jetzt: " + text(ist) +
         ". Nicht laden, erst am Lader berichtigen.");
  }
};
