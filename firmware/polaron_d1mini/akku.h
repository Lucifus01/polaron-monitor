// Welcher Akku haengt an welchem Ausgang? Ohne Hardwarezugriff.
#pragma once
#include <stdint.h>
#include <string.h>

static const size_t UID_LAENGE = 21;           // 10 Byte als Hex und Endezeichen

struct Auflage {
  char uid[UID_LAENGE] = "";
  uint32_t von = 0, bis = 0;                    // Sekunden: aufgelegt, zuletzt gesehen
  bool vergeben = false;                        // gehoert schon zu einem Vorgang
};

// Merkt sich die letzten aufgelegten Akkus. Ein Vorgang bekommt den Akku, der
// als letzter vor seinem Start auf dem Leser lag.
//
// Der Start wird aus der Laufzeit am Lader zurueckgerechnet. Sie kann verspaetet beginnen, dann
// wirkt ein Akku, der erst danach aufgelegt wurde, wie der richtige. Deshalb zaehlt bei zwei
// Akkus auch die Reihenfolge: zuerst aufgelegt = zuerst gestartet.
class Auflagen {
 public:
  static const int MAX = 4;
  static const int32_t GUELTIG = 600, WEG = 4;  // Sekunden

  // true = neu aufgelegt
  bool gesehen(const char *uid, uint32_t jetzt) {
    for (Auflage &x : a_)
      if (!strcmp(x.uid, uid) && (int32_t)(jetzt - x.bis) <= WEG) {
        x.bis = jetzt;
        return false;
      }
    for (int i = MAX - 1; i > 0; i--) a_[i] = a_[i - 1];
    a_[0] = Auflage();
    strncpy(a_[0].uid, uid, UID_LAENGE - 1);
    a_[0].von = a_[0].bis = jetzt;
    return true;
  }

  // Ein Ausgang ist gestartet. belegt = Akku am anderen Ausgang, jetzt = Zeit der Abfrage
  const char *nimm(uint32_t start, const char *belegt, uint32_t jetzt) {
    Auflage *x = suche(start, belegt, nullptr);
    if (!x) return "";
    // Gerade erst aufgelegt und der Ausgang laeuft schon: dann gehoert er zum Akku davor
    if ((int32_t)(jetzt - x->von) <= FRISCH)
      if (Auflage *y = suche(start, belegt, x)) x = y;
    x->vergeben = true;
    return x->uid;
  }

  // Beide Ausgaenge sind seit der letzten Abfrage gestartet, zuerst der mit start1
  void nimmBeide(uint32_t start1, uint32_t start2, const char *&uid1, const char *&uid2) {
    Auflage *b = suche(start2, "", nullptr), *a = suche(start1, b ? b->uid : "", nullptr);
    if (!a && b && suche(start1, "", nullptr)) {   // nur ein Akku lag auf
      a = b;
      b = nullptr;
    }
    if (a) a->vergeben = true;
    if (b) b->vergeben = true;
    uid1 = a ? a->uid : "";
    uid2 = b ? b->uid : "";
  }

  // Erst der Start des zweiten Ausgangs zeigt, dass der erste den falschen Akku bekam:
  // beide kurz nacheinander aufgelegt, und der spaetere haengt am zuerst gestarteten Ausgang.
  bool vertauscht(const char *erster, uint32_t start1, const char *zweiter, uint32_t start2) const {
    const Auflage *a = nullptr, *b = nullptr;
    for (int i = MAX - 1; i >= 0; i--) {
      if (!strcmp(a_[i].uid, erster)) a = &a_[i];
      if (!strcmp(a_[i].uid, zweiter)) b = &a_[i];
    }
    return a && b && a != b && erster[0] && zweiter[0] && (int32_t)(a->von - b->von) > 0 &&
           (int32_t)(start1 - a->von) <= 60 && (int32_t)(start2 - b->von) <= 300;
  }

  // Liegt noch ein anderer Akku ohne Vorgang vor? Dann muss der Status gleich geprueft werden.
  bool andererWartet(const char *uid, uint32_t jetzt) const {
    for (const Auflage &x : a_)
      if (x.uid[0] && !x.vergeben && strcmp(x.uid, uid) && (int32_t)(jetzt - x.bis) <= GUELTIG) return true;
    return false;
  }

  // Zuletzt aufgelegter Akku, der noch auf seinen Start wartet
  const char *wartet(uint32_t jetzt) const {
    const Auflage &x = a_[0];
    return x.uid[0] && !x.vergeben && (int32_t)(jetzt - x.bis) <= GUELTIG ? x.uid : "";
  }
  const char *letzte() const { return a_[0].uid; }
  void vergeben(const char *uid) {              // von Hand zugeordnet
    for (Auflage &x : a_) if (!strcmp(x.uid, uid)) x.vergeben = true;
  }

 private:
  static const int32_t FRISCH = 12;             // Sekunden, so lange dauert eine Abfrage hoechstens
  Auflage a_[MAX];

  // Neuester passender Akku. Mit "vor" nur solche, die davor lagen und noch frei sind.
  Auflage *suche(uint32_t start, const char *belegt, const Auflage *vor) {
    bool dran = !vor;
    for (Auflage &x : a_) {
      if (&x == vor) {
        dran = true;
        continue;
      }
      if (!dran || !x.uid[0] || !strcmp(x.uid, belegt)) continue;
      if (vor && (x.vergeben || !strcmp(x.uid, vor->uid))) continue;
      if ((int32_t)(x.von - start) > 5) continue;                  // erst nach dem Start aufgelegt
      if ((int32_t)(start - x.bis) > (x.vergeben ? 10 : GUELTIG)) continue;
      return &x;
    }
    return nullptr;
  }
};

inline bool uidOk(const char *s) {
  size_t n = strlen(s);
  for (size_t i = 0; i < n; i++)
    if (!((s[i] >= '0' && s[i] <= '9') || (s[i] >= 'A' && s[i] <= 'F'))) return false;
  return n == 8 || n == 14 || n == 20;
}
