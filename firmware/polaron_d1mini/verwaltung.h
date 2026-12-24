// Datenaustausch mit der Akkuverwaltung (freiwillig). Ohne Hardwarezugriff.
//
//   GET  /api/d1/liste       -> "AKKUS;Anzahl", je Akku "Nummer;Platz1;Platz2;Name", "ENDE"
//   POST /api/d1/aufgelegt   Nummer -> Zeile des Akkus oder "NEU"
//   POST /api/d1/uebernahme  bisher nur hier gespeicherte Akkus, Zeilen wie oben
//   POST /api/d1/plaetze     Speicherplaetze, je Zeile "Ausgang;Platz;Daten als Hex"
//   POST /api/d1/vorgang     beendeter Vorgang mit Kurve als JSON
#pragma once
#include <stdlib.h>
#include "akku.h"
#include "polaron.h"

struct AkkuZeile { std::string uid, name; int platz[2] = {0, 0}; };

// "Nummer;Platz1;Platz2;Name" pruefen und zerlegen
inline bool liesAkkuZeile(const std::string &z, AkkuZeile &a) {
  size_t p[3], ab = 0;
  for (size_t &x : p) {
    x = z.find(';', ab);
    if (x == std::string::npos) return false;
    ab = x + 1;
  }
  a.uid = z.substr(0, p[0]);
  a.name = z.substr(p[2] + 1);
  for (int i = 0; i < 2; i++) {
    std::string t = z.substr(p[i] + 1, p[i + 1] - p[i] - 1);
    if (t.empty() || t.size() > 2 || t.find_first_not_of("0123456789") != std::string::npos) return false;
    a.platz[i] = atoi(t.c_str());
    if (a.platz[i] > 19) return false;
  }
  if (!uidOk(a.uid.c_str()) || a.name.empty() || a.name.size() > 160) return false;
  for (unsigned char c : a.name) if (c < 32) return false;
  return true;
}

// Naechste Zeile aus einer Antwort holen, ab rueckt weiter
inline bool naechsteZeile(const char *&ab, std::string &z) {
  if (!*ab) return false;
  const char *e = strchr(ab, '\n');
  z.assign(ab, e ? (size_t)(e - ab) : strlen(ab));
  ab = e ? e + 1 : ab + strlen(ab);
  if (!z.empty() && z.back() == '\r') z.pop_back();
  return true;
}

// Liste nur annehmen, wenn sie vollstaendig und fehlerfrei angekommen ist
inline bool listeOk(const char *t, int hoechstens) {
  std::string z;
  AkkuZeile a;
  if (!naechsteZeile(t, z) || z.compare(0, 6, "AKKUS;")) return false;
  int n = atoi(z.c_str() + 6), da = 0;
  while (naechsteZeile(t, z)) {
    if (z == "ENDE") return n == da && n <= hoechstens;
    if (!liesAkkuZeile(z, a)) return false;
    da++;
  }
  return false;
}

inline uint32_t pruefzahl(const char *s) {
  uint32_t h = 2166136261u;
  while (*s) h = (h ^ (uint8_t)*s++) * 16777619u;
  return h;
}

// Beendeter Vorgang. Der Schluessel bleibt gleich, wenn er noch einmal gesendet wird.
struct Vorgang {
  std::string schluessel, uid, ergebnis, grund, programm;
  int ausgang = 0, art = 0;                    // art = Status waehrend des Vorgangs
  uint32_t kurve = 0;                          // Nummer der Kurve
  long beginn = 0;                             // Uhrzeit, 0 = unbekannt
  Werte w;
};

inline const char *artText(int status) {
  switch (status) {
    case 1: return "laden";
    case 2: return "entladen";
    case 7: return "balancieren";
    case 8: return "heizen";
    case 9: return "motor";
    case 11: return "zyklus";
  }
  return "unbekannt";
}

// Am Ende eines Vorgangs fehlen manchmal Werte, dann gelten die letzten aus dem Betrieb
inline Werte ergaenzt(Werte w, const Werte &betrieb) {
  if (w.riAkku <= 0) w.riAkku = betrieb.riAkku;
  if (w.mV <= 0) w.mV = betrieb.mV;
  bool zellen = false, ri = false;
  for (int i = 0; i < 7; i++) {
    zellen = zellen || w.zelle[i] > 0;
    ri = ri || w.riZelle[i] > 0;
  }
  for (int i = 0; i < 7; i++) {
    if (!zellen) w.zelle[i] = betrieb.zelle[i];
    if (!ri) w.riZelle[i] = betrieb.riZelle[i];
  }
  return w;
}

// Der Text enthaelt nur eigene Woerter und Zahlen, Sonderzeichen muessen nicht ersetzt werden
template <class T> void vorgangJson(T &s, const Vorgang &v, const Verlauf &k) {
  char b[200];
  auto liste = [&](const char *name, const int *w) {
    s += name;
    for (int i = 0; i < 7; i++) {
      snprintf(b, sizeof b, i ? ",%d" : "%d", w[i]);
      s += b;
    }
    s += "]";
  };
  s += "{\"schluessel\":\""; s += v.schluessel.c_str();
  s += "\",\"uid\":\""; s += v.uid.c_str();
  s += "\",\"art\":\""; s += artText(v.art);
  s += "\",\"ergebnis\":\""; s += v.ergebnis.c_str();
  s += "\",\"grund\":\""; s += v.grund.c_str();
  s += "\",\"programm\":\""; s += v.programm.c_str();
  snprintf(b, sizeof b, "\",\"ausgang\":%d,\"beginn\":%ld,\"dauer\":%ld,\"mah\":%d,\"mv\":%d,\"platz\":%d,\"ri_akku\":%d",
           v.ausgang, v.beginn, v.w.minuten * 60L + v.w.sekunden, v.w.mAh, v.w.mV, v.w.speicher, v.w.riAkku);
  s += b;
  liste(",\"zellen\":[", v.w.zelle);
  liste(",\"ri\":[", v.w.riZelle);
  s += ",\"kurve\":[";
  for (int i = 0; i < k.anzahl(); i++) {
    snprintf(b, sizeof b, "%s[%ld,%d,%d]", i ? "," : "", (long)k[i].s, k[i].mV, k[i].mA);
    s += b;
  }
  s += "],\"marken\":[";
  for (int i = 0; i < k.marken; i++) {
    snprintf(b, sizeof b, "%s%ld", i ? "," : "", (long)k.marke[i]);
    s += b;
  }
  s += "]}";
}
