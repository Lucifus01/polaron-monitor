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

  // Akku fuer einen Vorgang, der um "start" begann. belegt = Akku am anderen Ausgang.
  const char *nimm(uint32_t start, const char *belegt) {
    for (Auflage &x : a_) {
      if (!x.uid[0] || !strcmp(x.uid, belegt)) continue;
      if ((int32_t)(x.von - start) > 5) continue;                  // erst nach dem Start aufgelegt
      if ((int32_t)(start - x.bis) > (x.vergeben ? 10 : GUELTIG)) continue;
      x.vergeben = true;
      return x.uid;
    }
    return "";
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
  Auflage a_[MAX];
};

inline bool uidOk(const char *s) {
  size_t n = strlen(s);
  for (size_t i = 0; i < n; i++)
    if (!((s[i] >= '0' && s[i] <= '9') || (s[i] >= 'A' && s[i] <= 'F'))) return false;
  return n == 8 || n == 14 || n == 20;
}
