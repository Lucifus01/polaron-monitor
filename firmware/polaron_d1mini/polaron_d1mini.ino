// ============================================================================
//  VERSION 15  (24.12.2026)
// ============================================================================
#define VERSION "15"
#pragma message "Polaron D1 Mini, Firmware-Version " VERSION

// Graupner Polaron EX -> Pushover und/oder n8n, mit einem D1 Mini (ESP8266) an der Modulbuchse
//
// Aenderungen:
//  15  NFC-Leser PN532 (freiwillig) erkennt Akkus, der Name steht auf der Seite und in der Nachricht
//  14  Kurve laeuft beim Balancieren weiter und zeigt, wann die Push-Nachricht kam
//  13  Stopp-Knopf ist gesperrt, solange der Stopp laeuft. Statusseite heisst Polaron-Monitor
//  12  Ladeende wird nur noch einmal gemeldet, auch wenn der Lader danach noch balanciert
//  11  Neue Firmware laesst sich per WLAN aufspielen (Einstellungen -> Firmware aktualisieren)
//  10  Push-Nachrichten auch ohne n8n direkt an Pushover, eigene Seite "Einstellungen"
//   9  Kurven fuer Spannung und Strom, Zellbalken, Innenwiderstand, Programm und Endegrund
//   8  Versionsnummer im Code, beim Kompilieren, auf der Statusseite und in der Testnachricht
//   7  Taster fuer Pause und Stopp, LED fuer Pause
//   6  Stopp wird am Status des Laders geprueft, Fehler lassen sich bestaetigen
//   5  Robuste Statusseite, letzter Vorgang mit Uhrzeit, Diagnose
//   4  Ladeende wird bestaetigt, Stopp-Knopf auf der Statusseite
//   3  Meldet auch Vorgaenge zwischen zwei Abfragen
//   2  Seltene Abfrage, Pausenknopf
//   1  Erste Fassung
//
// Anschluss:  Polaron TX/RX -> 220 + 100 Ohm -> D4  und  -> 470 Ohm -> D7
//             Polaron GND -> G,  +5V -> 5V
//             Taster (optional) zwischen D5 und G
//             LED (optional) von D6 ueber 470 Ohm nach G, leuchtet bei Pause
//             NFC-Leser PN532 (optional): VCC -> 3V3, GND -> G, SDA -> D2, SCL -> D1
//
// Taster:     kurz = Pause an/aus,  3 Sekunden halten = beide Ausgaenge stoppen
// Der Lader wird nur gelesen. Einzige Ausnahme ist der Stopp-Befehl: Er bestaetigt
// ein Ladeende, sonst bliebe der Touchscreen gesperrt, und dient als Notstopp.
//
// Meldewege (Statusseite -> Einstellungen):
//   nur Pushover        Nachrichten gehen direkt an api.pushover.net
//   nur n8n             Nachrichten gehen an den Webhook
//   beides              n8n zuerst, Pushover springt nach 60 Sekunden Ausfall ein
//
// Jede Abfrage sperrt fuer kurze Zeit den Touchscreen des Laders. Deshalb wird
// nur selten abgefragt, und die Statusseite hat einen Pausenknopf.
#include <ESP8266WiFi.h>
#include <ESP8266HTTPClient.h>
#include <WiFiClientSecure.h>
#include <ESP8266WebServer.h>
#include <ESP8266mDNS.h>
#include <LittleFS.h>
#include <Updater.h>
#include <WiFiManager.h>
#include <deque>
#include <memory>
#include <time.h>
#include "polaron.h"
#include "nfc.h"
#include "seite.h"

static const char WEBHOOK_VORGABE[] = "";      // Adresse kommt in die Einstellungen, nicht hierher
static const int FEHLVERSUCHE = 6;             // danach "Verbindung verloren"
static const uint32_t PAUSE_MS = 5 * 60000UL;     // Dauer einer Pause in ms

static const uint32_t RESERVE_MS = 60000UL;       // so lange darf n8n ausfallen
static const char PUSHOVER_HOST[] = "api.pushover.net";

// Steht in der .bin-Datei, damit die Update-Seite Projekt und Version erkennt
static const char FIRMWARE[] = "~POLARON-D1MINI~V" VERSION "~";

static const uint8_t TASTER = D5, LED_PAUSE = D6;

ESP8266WebServer web(80);
String zuletzt[2];                             // letzter Vorgang je Ausgang
Ausgang ausgang1(1), ausgang2(2);
Werte werte1, werte2;
Verlauf verlauf1, verlauf2;                    // Kurven, gehen beim Ausschalten verloren
std::deque<Meldung> offen;

NfcLeser leser;
Auflagen auflagen;                             // zuletzt aufgelegte Akkus
char akkuUid[2][UID_LAENGE] = {"", ""};        // Akku je Ausgang, leer = unbekannt
String akkuName[2], aufgelegtName;
bool akkusDa = false;                          // mindestens ein Akku gespeichert
uint32_t gelesenUm = 0;                        // fuer das kurze Zeichen der LED
static const char AKKUS[] = "/akkus.txt";      // je Zeile: Nummer;Name
static const int AKKUS_MAX = 40;
String webhook = WEBHOOK_VORGABE, letzteMeldung = "noch keine";
String poToken, poUser, pushoverFehler;        // Pushover: API-Token, User Key, Ablehnung
uint32_t n8nFehltSeit = 0;                     // 0 = n8n antwortet
bool jetztDirekt = false;                      // n8n faellt aus, naechster Versuch ueber Pushover
bool neuEingerichtet = false, habeDaten = false, wartet = false, pausiert = false;
int intervall = 60, fehlversuche = 0;          // Sekunden zwischen zwei Abfragen
uint32_t naechste = 0, pauseSeit = 0;
bool stoppWunsch[2] = {false, false};          // vom Knopf auf der Statusseite
int stoppVersuche[2] = {0, 0}, stoppLaeuft = 0;
uint32_t stoppUm = 0, stoppSeit = 0;
bool stoppPruefen = false;                     // nach einem Stopp erst neu lesen
bool fertigBestaetigt = false;                 // letzter Status zweimal gelesen
String stoppInfo;
String updateFehler;                           // leer = bisher alles in Ordnung
bool updateFertig = false;
KennungSuche kennung;
uint32_t neustartUm = 0, startKennung = 0;     // startKennung: neu bei jedem Start
uint8_t puffer[700];
size_t fuell = 0;
uint32_t letzterBlock = 0, letzteAbfrage = 0, antwortUm = 0, abfrageUm = 0, sendeUm = 0;

// Name eines gespeicherten Akkus, leer = unbekannt
String gespeicherterName(const char *uid) {
  File f = LittleFS.open(AKKUS, "r");
  if (!f) return "";
  while (f.available()) {
    String z = f.readStringUntil('\n');
    int p = z.indexOf(';');
    if (p > 0 && z.substring(0, p) == uid) return z.substring(p + 1);
  }
  return "";
}

String anzeigeName(const char *uid) {
  if (!uid[0]) return "";
  String n = gespeicherterName(uid);
  if (n.length()) return n;
  return String("Akku ohne Namen (") + (uid + strlen(uid) - 4) + ")";
}

void setzeAkku(int i, const char *uid) {
  strncpy(akkuUid[i], uid, UID_LAENGE - 1);
  akkuUid[i][UID_LAENGE - 1] = 0;
  akkuName[i] = anzeigeName(akkuUid[i]);
}

// Name leer = Akku loeschen. Erst eine neue Datei schreiben, dann tauschen.
bool speichereAkku(const String &uid, const String &name) {
  int anzahl = 0;
  bool ok = true;
  File neu = LittleFS.open("/akkus.neu", "w");
  if (!neu) return false;
  if (File f = LittleFS.open(AKKUS, "r")) {
    while (f.available()) {
      String z = f.readStringUntil('\n');
      if (z.indexOf(';') <= 0 || z.startsWith((uid + ";").c_str())) continue;
      neu.print(z + "\n");
      anzahl++;
    }
    f.close();
  }
  if (name.length()) {
    if (anzahl >= AKKUS_MAX) ok = false;
    else {
      neu.print(uid + ";" + name + "\n");
      anzahl++;
    }
  }
  neu.close();
  if (ok) ok = LittleFS.rename("/akkus.neu", AKKUS);
  if (ok) akkusDa = anzahl > 0;
  for (int i = 0; i < 2; i++) akkuName[i] = anzeigeName(akkuUid[i]);
  aufgelegtName = anzeigeName(auflagen.letzte());
  return ok;
}

bool nfcGenutzt() { return leser.jemals || akkusDa; }

void nfc() {
  char uid[UID_LAENGE];
  if (!leser.lauf(millis(), uid)) return;
  if (auflagen.gesehen(uid, millis() / 1000)) {
    aufgelegtName = anzeigeName(uid);
    gelesenUm = max((uint32_t)millis(), (uint32_t)1);
  }
}

bool arbeitet(int status) { return status != 0 && status != 5 && status != 6; }

// Hat ein neuer Vorgang begonnen, bekommt er den zuletzt aufgelegten Akku
void ordneZu(const uint32_t *vorher, bool erste) {
  const Werte *w[] = {&werte1, &werte2};
  const Verlauf *v[] = {&verlauf1, &verlauf2};
  bool neu[2];
  long dauer[2];
  for (int i = 0; i < 2; i++) {
    neu[i] = v[i]->nummer() != vorher[i];
    dauer[i] = w[i]->minuten * 60L + w[i]->sekunden;
    if (!neu[i]) continue;
    setzeAkku(i, "");
    if (erste && !arbeitet(w[i]->status)) neu[i] = false;   // alter Vorgang von vor dem Einschalten
  }
  int zuerst = dauer[1] > dauer[0] ? 1 : 0;    // laenger laufend = zuerst gestartet
  for (int k = 0; k < 2; k++) {
    int i = k ? 1 - zuerst : zuerst, j = 1 - i;
    if (neu[i]) setzeAkku(i, auflagen.nimm(millis() / 1000 - dauer[i], arbeitet(w[j]->status) ? akkuUid[j] : ""));
  }
}

void merke(Meldung m, bool mitAkku = true) {
  if (mitAkku && (m.ausgang == 1 || m.ausgang == 2) && akkuName[m.ausgang - 1].length()) {
    m.akku = akkuName[m.ausgang - 1].c_str();
    m.titel += ", " + m.akku;
  }
  if (m.ausgang == 1 || m.ausgang == 2) m.kurve = (m.ausgang == 1 ? verlauf1 : verlauf2).nummer();
  if (offen.size() < 10) offen.push_back(m);
  if (m.ausgang != 1 && m.ausgang != 2) return;
  String t = m.titel.c_str();
  time_t jetzt = time(nullptr);
  if (jetzt > 1700000000) {                    // Uhrzeit ist gestellt
    char b[32];
    strftime(b, sizeof b, " (%d.%m. %H:%M Uhr)", localtime(&jetzt));
    t += b;
  }
  t += "\n";
  t += m.text.c_str();
  zuletzt[m.ausgang - 1] = t;
  if (File f = LittleFS.open(m.ausgang == 1 ? "/z1.txt" : "/z2.txt", "w")) {
    f.print(t);
    f.close();
  }
}

// Empfang: Serial auf D7, Senden: Serial1 auf D4
void sende(const uint8_t *d, size_t n) {
  fuell = 0;
  Serial1.write(d, n);
}

void weiter() {
  pausiert = false;
  naechste = millis();
}

void pause() {
  pausiert = true;
  pauseSeit = millis();
  abfrageUm = 0;
}

void wuenscheStopp(int nr) {
  if (stoppWunsch[nr - 1]) return;             // laeuft schon, nicht von vorn anfangen
  stoppWunsch[nr - 1] = true;
  stoppVersuche[nr - 1] = 0;
  stoppInfo = "Stopp Ausgang " + String(nr) + " wird gesendet, das dauert einige Sekunden";
}

void taster() {
  static bool roh = false, stabil = false, lang = false;
  static uint32_t rohSeit = 0, seit = 0;
  bool jetztRoh = digitalRead(TASTER) == LOW;
  uint32_t jetzt = millis();
  if (jetztRoh != roh) {
    roh = jetztRoh;
    rohSeit = jetzt;
  }
  if (roh != stabil && jetzt - rohSeit >= 50) {   // erst nach 50 ms Ruhe gueltig
    stabil = roh;
    if (stabil) {
      seit = jetzt;
      lang = false;
    } else if (!lang) {
      if (pausiert) weiter();
      else pause();
    }
  }
  if (stabil && !lang && jetzt - seit > 3000) {
    lang = true;
    wuenscheStopp(1);
    wuenscheStopp(2);
    stoppInfo = "Stopp beider Ausgänge wird gesendet, das dauert einige Sekunden";
  }
  // Dauerlicht = Pause, schnelles Blinken = Stopp laeuft
  bool stopp = stoppWunsch[0] || stoppWunsch[1];
  bool an = stopp ? (jetzt / 100) % 2 : pausiert;
  if (gelesenUm && jetzt - gelesenUm < 400) an = !pausiert;   // Akku erkannt: kurzes Zeichen
  digitalWrite(LED_PAUSE, an);
}

void verarbeite(const uint8_t *n) {
  int alt1 = werte1.status, alt2 = werte2.status;
  bool neu = !habeDaten;
  letzterBlock = millis();
  habeDaten = true;
  wartet = false;
  fehlversuche = 0;
  werte1 = liesAusgang(n, 1);
  werte2 = liesAusgang(n, 2);
  const uint32_t kurven[] = {verlauf1.nummer(), verlauf2.nummer()};
  verlauf1.nimm(werte1, millis() / 1000);
  verlauf2.nimm(werte2, millis() / 1000);
  ordneZu(kurven, neu);
  neu = neu || werte1.status != alt1 || werte2.status != alt2;
  naechste = millis() + (neu ? 0 : intervall * 1000UL);   // neuen Status gleich nochmal pruefen
  if (werte1.status != 5 && !stoppWunsch[0]) stoppVersuche[0] = 0;
  if (werte2.status != 5 && !stoppWunsch[1]) stoppVersuche[1] = 0;
  fertigBestaetigt = !neu;
  stoppPruefen = false;
  const Werte *w[] = {&werte1, &werte2};
  for (int i = 0; i < 2; i++) {                // Ob der Stopp gewirkt hat, zeigt der Status
    if (!stoppWunsch[i] || stoppVersuche[i] == 0) continue;
    if (w[i]->status == 0) {
      stoppWunsch[i] = false;
      stoppInfo = "Ausgang " + String(i + 1) + " gestoppt";
    } else if (stoppVersuche[i] >= 3) {
      stoppWunsch[i] = false;
      stoppInfo = "Ausgang " + String(i + 1) + " ließ sich NICHT stoppen. Bitte am Lader eingreifen!";
    }
  }
  Meldung m;
  // Fehler gleich beim Start: Der Akku gehoert noch zum vorigen Vorgang, also weglassen
  if (ausgang1.pruefe(werte1, m)) merke(m, werte1.status != 6 || arbeitet(alt1));
  if (ausgang2.pruefe(werte2, m)) merke(m, werte2.status != 6 || arbeitet(alt2));
}

// Ist die naechste Abfrage dran?
bool faellig() {
  if (pausiert && millis() - pauseSeit > PAUSE_MS) weiter();
  return !pausiert && !wartet && (int32_t)(millis() - naechste) >= 0;
}

// Welcher Ausgang soll gestoppt oder bestaetigt werden? 0 = keiner
int stoppFuer() {
  if (stoppPruefen) return 0;
  const Werte *w[] = {&werte1, &werte2};
  // Laeuft nur Ausgang 2, kommt er beim Stoppen zuerst dran
  if (stoppWunsch[0] && stoppWunsch[1] && werte1.status == 0 && werte2.status != 0 &&
      stoppVersuche[1] < 3) return 2;
  for (int i = 0; i < 2; i++) {
    bool fertig = habeDaten && fertigBestaetigt && w[i]->status == 5 && !balanciert(*w[i]);
    if ((stoppWunsch[i] || (fertig && !pausiert)) && stoppVersuche[i] < 3) return i + 1;
  }
  return 0;
}

// Stopp ist raus (mit oder ohne Quittung): jetzt den Status lesen
void stoppFertig() {
  stoppLaeuft = 0;
  stoppPruefen = true;
  fertigBestaetigt = false;
  naechste = millis() + 1000;            // Ergebnis gleich nachlesen
  if (pausiert) pausiert = false;
}

void lader() {
  while (Serial.available()) {
    if (fuell == sizeof puffer) fuell = 0;
    puffer[fuell++] = Serial.read();
    const size_t f = sizeof FRAGE - 1;
    if (fuell >= f && !memcmp(puffer + fuell - f, FRAGE, f)) {
      fuell = 0;
      antwortUm = millis() + 20;         // dem Lader Zeit zum Umschalten lassen
      if (stoppFuer()) stoppUm = millis() + 330;
      else if (faellig()) abfrageUm = millis() + 330;
    } else if (fuell >= 2 && puffer[fuell - 1] == 0x06 && puffer[fuell - 2] == 0x0D) {
      if (const uint8_t *n = findeBlock(puffer, fuell)) {
        verarbeite(n);
        fuell = 0;
      }
    } else if (stoppLaeuft && puffer[fuell - 1] == 0x0D) {
      if (findeQuittung(puffer, fuell)) {
        fuell = 0;
        stoppFertig();
      }
    }
  }
  uint32_t jetzt = millis();
  if (antwortUm && (int32_t)(jetzt - antwortUm) >= 0) {
    antwortUm = 0;
    sende((const uint8_t *)ANTWORT, sizeof ANTWORT - 1);
  }
  if (stoppUm && !antwortUm && (int32_t)(jetzt - stoppUm) >= 0) {
    stoppUm = 0;
    if (int nr = stoppFuer()) {
      uint8_t d[STOPP_LAENGE];
      baueStopp(d, nr, (nr == 1 ? werte1 : werte2).speicher);
      stoppVersuche[nr - 1]++;
      stoppLaeuft = nr;
      stoppSeit = jetzt;
      sende(d, sizeof d);
    }
  }
  if (stoppLaeuft && millis() - stoppSeit > 2000) stoppFertig();
  if (!antwortUm && !stoppUm && !stoppLaeuft && ((abfrageUm && (int32_t)(jetzt - abfrageUm) >= 0) ||
                     (faellig() && (int32_t)(jetzt - naechste) > 8000 && jetzt - letzteAbfrage > 8000))) {
    abfrageUm = 0;
    letzteAbfrage = jetzt;
    wartet = true;
    sende(ABFRAGE, sizeof ABFRAGE);
  }
  if (wartet && millis() - letzteAbfrage > 2000) {   // keine Antwort, bald neu versuchen
    wartet = false;
    if (++fehlversuche == FEHLVERSUCHE) {
      habeDaten = false;
      Meldung m;
      if (ausgang1.verloren(m)) merke(m);
      if (ausgang2.verloren(m)) merke(m);
    }
  }
}

int sendeN8n(const Meldung &m) {
  WiFiClient client;
  HTTPClient http;
  http.setTimeout(4000);
  if (!http.begin(client, webhook)) return -1;
  http.addHeader("Content-Type", "application/json");
  int code = http.POST(String(json(m).c_str()));
  http.end();
  return code;
}

// Verschluesselt, aber ohne Pruefung des Zertifikats: Ein fest eingebautes Zertifikat
// wuerde irgendwann ablaufen, und dann kaemen keine Nachrichten mehr.
int sendePushover(const Meldung &m) {
  static bool kleinePuffer = false;            // Server erlaubt kurze Datenpakete
  if (!kleinePuffer)
    kleinePuffer = BearSSL::WiFiClientSecure::probeMaxFragmentLength(PUSHOVER_HOST, 443, 1024);
  std::unique_ptr<BearSSL::WiFiClientSecure> client(new BearSSL::WiFiClientSecure);
  client->setInsecure();
  if (kleinePuffer) client->setBufferSizes(1024, 1024);
  else client->setBufferSizes(ESP.getMaxFreeBlockSize() > 26000 ? 16384 : 6144, 1024);
  HTTPClient http;
  http.setTimeout(8000);
  if (!http.begin(*client, String("https://") + PUSHOVER_HOST + "/1/messages.json")) return -1;
  http.addHeader("Content-Type", "application/x-www-form-urlencoded");
  int code = http.POST(String(pushoverDaten(m, poToken.c_str(), poUser.c_str()).c_str()));
  http.end();
  return code;
}

// Zugestellte Nachricht aus der Liste nehmen und in der Kurve eintragen
void zugestellt(const Meldung &m) {
  if (m.ausgang == 1 || m.ausgang == 2)
    (m.ausgang == 1 ? verlauf1 : verlauf2).gemeldet(m.kurve, millis() / 1000);
  offen.pop_front();
}

bool pushoverBereit() {
  return poToken.length() && poUser.length() && !pushoverFehler.length();
}

void melden() {
  if (offen.empty() || WiFi.status() != WL_CONNECTED || (int32_t)(millis() - sendeUm) < 0) return;
  const Meldung m = offen.front();
  String name = m.titel.c_str();
  bool n8n = webhook.length() && !m.direkt;
  if (!n8n && !pushoverBereit()) {
    letzteMeldung = name + " (nicht gesendet: ";
    if (pushoverFehler.length()) letzteMeldung += pushoverFehler;
    else letzteMeldung += "kein Meldeweg eingerichtet";
    letzteMeldung += ")";
    offen.pop_front();
    return;
  }
  if (n8n && !(jetztDirekt && pushoverBereit())) {
    int code = sendeN8n(m);
    if (code >= 200 && code < 300) {
      n8nFehltSeit = 0;
      letzteMeldung = name + " (über n8n zugestellt)";
      zugestellt(m);
      return;
    }
    if (!n8nFehltSeit) n8nFehltSeit = max((uint32_t)millis(), (uint32_t)1);
    letzteMeldung = name + " (n8n-Fehler " + String(code) + ", neuer Versuch folgt)";
    jetztDirekt = pushoverBereit() && millis() - n8nFehltSeit >= RESERVE_MS;
    sendeUm = millis() + (jetztDirekt ? 500 : 10000);
    return;
  }
  jetztDirekt = false;
  int code = sendePushover(m);
  if (code >= 200 && code < 300) {
    letzteMeldung = name + " (direkt über Pushover zugestellt)";
    zugestellt(m);
    return;
  }
  sendeUm = millis() + 10000;
  if (code >= 400 && code < 500) {             // derselbe Versuch wuerde wieder abgelehnt
    pushoverFehler = code == 429 ? "Monatslimit bei Pushover erreicht"
                                 : "Pushover lehnt ab, bitte Schlüssel prüfen";
    pushoverFehler += " (Code " + String(code) + ")";
    letzteMeldung = name + " (nicht gesendet: " + pushoverFehler + ")";
    if (!n8n) offen.pop_front();
    return;
  }
  letzteMeldung = name + " (Pushover-Fehler " + String(code) + (m.direkt ? ")" : ", neuer Versuch folgt)");
  if (m.direkt) offen.pop_front();             // Test nicht endlos wiederholen
}

String html(String s) {
  s.replace("&", "&amp;");
  s.replace("<", "&lt;");
  s.replace("\"", "&quot;");
  s.replace("\n", "<br>");
  return s;
}

// Zellen und Innenwiderstand als Rohwerte, gezeichnet wird im Browser
String liste(const int *w) {
  String t;
  for (int i = 0; i < 7; i++) {
    if (i) t += ",";
    t += String(w[i]);
  }
  return t;
}

// Punkte einer Kurve als p: [Sekunden, mV, mA], zugestellte Nachrichten als m: Sekunden
void kurve() {
  const Verlauf &v = web.arg("a").toInt() == 2 ? verlauf2 : verlauf1;
  String s;
  s.reserve(v.anzahl() * 20 + 40);
  s += F("{\"p\":[");
  for (int i = 0; i < v.anzahl(); i++) {
    s += i ? F(",[") : F("[");
    s += String((long)v[i].s);
    s += ",";
    s += String((int)v[i].mV);
    s += ",";
    s += String((int)v[i].mA);
    s += "]";
  }
  s += F("],\"m\":[");
  for (int i = 0; i < v.marken; i++) {
    if (i) s += ",";
    s += String((long)v.marke[i]);
  }
  s += F("]}");
  web.send(200, "application/json", s);
}

void inhalt() {
  auto block = [](int nr, const Werte &w, const Verlauf &v) {
    std::string s = statusText(w.status);
    if (w.status == 6) s += ": " + fehlerText(w.code);
    std::string zusatz = w.status == 5 ? endeText(w) : programmText(w);
    if (!zusatz.empty()) s += ": " + zusatz;
    if (balanciert(w)) s += ", balanciert noch";
    String t = F("<h2>Ausgang ");
    t += String(nr);
    t += F("</h2>");
    if (w.status && nfcGenutzt()) {
      t += F("<p>Akku: ");
      t += akkuName[nr - 1].length() ? "<b>" + html(akkuName[nr - 1]) + "</b>" : String("nicht zugeordnet");
      t += F(" <a href=/akkus>&auml;ndern</a></p>");
    }
    t += F("<p><b>");
    t += html(s.c_str());
    t += F("</b><br>");
    if (w.status) {
      t += html(werteText(w, false).c_str());
      t += F(", ");
      t += komma(w.mA, 2).c_str();
      t += F(" A");
    }
    t += F("</p>");
    if (v.habe) {
      if (w.status == 0 || w.status == 6) t += F("<h3>Letzter Vorgang</h3>");
      t += F("<div class=z data-z=\"");
      t += liste(v.letzte.zelle);
      t += F("\" data-r=\"");
      t += liste(v.letzte.riZelle);
      t += F("\" data-a=");
      t += String(v.letzte.riAkku);
      t += F("></div><div class=k data-a=");
      t += String(nr);
      t += F(" data-n=");
      t += String(v.anzahl() > 1 ? v.stand() : 0);
      t += F("></div>");
    }
    if (zuletzt[nr - 1].length()) {
      t += F("<p><small>Zuletzt:<br>");
      t += html(zuletzt[nr - 1]);
      t += F("</small></p>");
    }
    bool ende = w.status == 5 || w.status == 6;
    if (w.status != 0 && stoppWunsch[nr - 1]) {
      t += F("<p><button disabled>Ausgang ");
      t += String(nr);
      t += ende ? F(" wird best&auml;tigt ...") : F(" wird gestoppt ...");
      t += F("</button><br><small>Das dauert einige Sekunden.</small></p>");
    } else if (w.status != 0) {
      // Nach dem Bestaetigen sofort sperren, aber erst wenn der Browser den Wert gelesen hat
      t += F("<form method=post action=/stopp onsubmit=\"if(!confirm('Wirklich stoppen oder bestätigen?'))return false;"
             "setTimeout(()=>{this.a.disabled=true;this.a.textContent='Wird gesendet ...'})\"><button name=a value=");
      t += String(nr);
      t += F(">Ausgang ");
      t += String(nr);
      t += ende ? F(" best&auml;tigen</button></form>") : F(" stoppen</button></form>");
    }
    return t;
  };
  String s;
  s.reserve(4800);
  const char *wartend = auflagen.wartet(millis() / 1000);
  bool laeuft = (arbeitet(werte1.status) && !strcmp(wartend, akkuUid[0])) ||
                (arbeitet(werte2.status) && !strcmp(wartend, akkuUid[1]));   // liegt noch auf dem Leser
  if (wartend[0] && !laeuft) {
    s += F("<p>Aufgelegt: <b>");
    s += html(aufgelegtName);
    s += F("</b>. Gilt f&uuml;r den Ausgang, der als N&auml;chstes startet.");
    if (aufgelegtName.startsWith("Akku ohne Namen")) s += F(" <a href=/akkus>Namen vergeben</a>");
    s += F("</p>");
  }
  if (habeDaten) {
    s += block(1, werte1, verlauf1);
    s += block(2, werte2, verlauf2);
    s += F("<p>Stand: vor ");
    s += String((millis() - letzterBlock) / 1000);
    s += F(" Sekunden</p>");
  } else if (!pausiert) {
    s += F("<p><b>Der Lader antwortet nicht.</b></p>");
  }
  if (pausiert) {
    s += F("<p><b>Pause:</b> Der Lader ist frei bedienbar. Weiter in ");
    s += String((PAUSE_MS - min((uint32_t)(millis() - pauseSeit), PAUSE_MS)) / 1000);
    s += F(" Sekunden.</p><form method=post action=/weiter><button>Jetzt weiter abfragen</button></form>");
  } else {
    s += F("<form method=post action=/pause><button>Pause (5 Minuten Lader bedienen)</button></form>");
  }
  s += F("<form method=post action=/takt>Abfrage alle ");
  for (int t : {30, 60, 120, 300}) {
    s += F("<button name=s value=");
    s += String(t);
    s += t == intervall ? F(" disabled>") : F(">");
    s += String(t);
    s += F(" s</button> ");
  }
  s += F("</form>");
  if (stoppInfo.length()) {
    s += F("<p>");
    s += html(stoppInfo);
    s += F("</p>");
  }
  s += F("<hr><p>Letzte Meldung: ");
  s += html(letzteMeldung);
  s += F("<br>Meldeweg: ");
  bool po = poToken.length() && poUser.length();
  if (webhook.length()) s += po ? F("n8n, bei Ausfall direkt Pushover") : F("n8n");
  else s += po ? F("direkt Pushover") : F("<b>keiner eingerichtet</b>");
  if (pushoverFehler.length()) {
    s += F("<br><b>");
    s += html(pushoverFehler);
    s += F("</b>");
  }
  s += F("<br>WLAN: ");
  s += String(WiFi.RSSI());
  s += F(" dBm<br>Firmware-Version " VERSION ", l&auml;uft seit ");
  s += String(millis() / 60000);
  s += F(" min, letzter Neustart: ");
  s += html(ESP.getResetReason());
  s += F(", frei: ");
  s += String(ESP.getFreeHeap());
  s += F(" Byte");
  if (nfcGenutzt()) {
    s += leser.bereit ? F("<br>NFC-Leser: bereit") : F("<br>NFC-Leser: antwortet nicht");
    if (leser.neustarts) {
      s += F(", Neustarts: ");
      s += String(leser.neustarts);
    }
  }
  s += F("</p>");
  if (nfcGenutzt()) s += F("<form action=/akkus><button>Akkus</button></form>");
  s += F("<form method=post action=/test>"
       "<button>Testnachricht senden</button></form>"
       "<form action=/einstellungen><button>Einstellungen</button></form><!--ende-->");
  web.send(200, "text/html; charset=utf-8", s);
}

void zurueck() {
  web.sendHeader("Location", "/");
  web.send(303);
}

void schreibe(const char *datei, const String &wert) {
  if (File f = LittleFS.open(datei, "w")) {
    f.print(wert);
    f.close();
  }
}

// Gespeicherte Schluessel werden nie angezeigt, nur ob welche da sind
void einstellungen(const String &hinweis) {
  String s;
  s.reserve(2800);
  s += F("<!DOCTYPE html><html lang=de><meta charset=utf-8>"
         "<meta name=viewport content=\"width=device-width\"><title>Polaron-Monitor: Einstellungen</title>"
         "<style>:root{color-scheme:light dark}body{font:17px sans-serif;max-width:32em;margin:2em auto;"
         "padding:0 1em}input:not([type=checkbox]){font:inherit;width:100%;box-sizing:border-box;padding:.4em}"
         "button{font:inherit;padding:.5em 1em;margin:.3em 0}label{display:block;margin:.8em 0}</style>"
         "<h1>Einstellungen</h1>");
  if (hinweis.length()) {
    s += F("<p><b>");
    s += html(hinweis);
    s += F("</b></p>");
  }
  bool po = poToken.length() && poUser.length();
  s += F("<form method=post action=/einstellungen autocomplete=off><h2>Pushover</h2><p>");
  s += po ? F("Schl&uuml;ssel sind gespeichert. Felder leer lassen, um sie zu behalten.")
          : F("Noch nicht eingerichtet. Beide Schl&uuml;ssel gibt es auf pushover.net.");
  s += F("</p><label>User Key<input name=u maxlength=40></label>"
         "<label>API-Token der Anwendung<input name=t maxlength=40></label>");
  if (po) s += F("<label><input type=checkbox name=l value=1> Pushover-Schl&uuml;ssel l&ouml;schen</label>");
  s += F("<h2>n8n (optional)</h2><label>Adresse des Webhooks, leer = ohne n8n"
         "<input name=w maxlength=120 value=\"");
  s += html(webhook);
  s += F("\"></label><p>Sind n8n und Pushover eingetragen, geht alles &uuml;ber n8n. Antwortet n8n eine Minute "
         "lang nicht, schickt der D1 Mini die Nachricht selbst an Pushover.</p>"
         "<button>Speichern</button></form>");
  if (po) s += F("<form method=post action=/testdirekt><button>Pushover direkt testen</button></form>");
  s += F("<h2>Firmware</h2><p>Installiert ist Version " VERSION ".</p><form action=/update>"
         "<button>Firmware aktualisieren</button></form>"
         "<h2>WLAN</h2><form method=post action=/neu onsubmit=\"return confirm('WLAN-Zugang wirklich l&ouml;schen?')\">"
         "<button>WLAN neu einrichten</button></form><p><a href=/>Zur&uuml;ck zur Statusseite</a></p></html>");
  web.send(200, "text/html; charset=utf-8", s);
}

// Akkus benennen und zuordnen. Wird in Stuecken gesendet, damit der Speicher reicht.
void akkuSeite(const String &hinweis) {
  web.setContentLength(CONTENT_LENGTH_UNKNOWN);
  web.send(200, "text/html; charset=utf-8", "");
  String s;
  s.reserve(1800);
  s += F("<!DOCTYPE html><html lang=de><meta charset=utf-8>"
         "<meta name=viewport content=\"width=device-width\"><title>Polaron-Monitor: Akkus</title>"
         "<style>:root{color-scheme:light dark}body{font:17px sans-serif;max-width:32em;margin:2em auto;"
         "padding:0 1em}input,select{font:inherit;padding:.4em;max-width:100%;box-sizing:border-box}"
         "button{font:inherit;padding:.5em 1em;margin:.3em 0}form{margin:.6em 0}small{opacity:.7}</style>"
         "<h1>Akkus</h1>");
  if (hinweis.length()) {
    s += F("<p><b>");
    s += html(hinweis);
    s += F("</b></p>");
  }
  const char *u = auflagen.letzte();
  s += F("<h2>Zuletzt aufgelegt</h2>");
  if (u[0]) {
    s += F("<form method=post action=/akku><p>Nummer ");
    s += u;
    s += F("</p><input type=hidden name=u value=");
    s += u;
    s += F("><input name=n maxlength=30 placeholder=\"Name, z. B. 3S 1800 Nr. 2\" aria-label=Name value=\"");
    s += html(gespeicherterName(u));
    s += F("\"> <button name=t value=n>Speichern</button></form>");
  } else {
    s += leser.bereit ? F("<p>Bitte einen Akku auf den Leser legen. Die Seite aktualisiert sich von selbst.</p>")
                      : F("<p>Der NFC-Leser antwortet nicht.</p>");
  }
  web.sendContent(s);
  s = F("<h2>Zuordnung</h2>");
  for (int i = 0; i < 2; i++) {
    s += F("<form method=post action=/akku><input type=hidden name=a value=");
    s += String(i + 1);
    s += F("><label>Ausgang ");
    s += String(i + 1);
    s += F(": <select name=u><option value=\"\">nicht zugeordnet</option>");
    if (akkuUid[i][0] && !gespeicherterName(akkuUid[i]).length()) {
      s += F("<option selected value=");
      s += akkuUid[i];
      s += ">" + html(akkuName[i]) + "</option>";
    }
    if (File f = LittleFS.open(AKKUS, "r")) {
      while (f.available()) {
        String z = f.readStringUntil('\n');
        int p = z.indexOf(';');
        if (p <= 0) continue;
        String nr = z.substring(0, p);
        s += "<option value=" + nr;
        if (nr == akkuUid[i]) s += " selected";
        s += ">" + html(z.substring(p + 1)) + "</option>";
        if (s.length() > 1400) {
          web.sendContent(s);
          s = "";
        }
      }
      f.close();
    }
    s += F("</select></label> <button name=t value=z>&Uuml;bernehmen</button></form>");
  }
  s += F("<h2>Gespeichert</h2>");
  if (!akkusDa) s += F("<p>Noch keine Akkus.</p>");
  if (File f = LittleFS.open(AKKUS, "r")) {
    while (f.available()) {
      String z = f.readStringUntil('\n');
      int p = z.indexOf(';');
      if (p <= 0) continue;
      s += F("<form method=post action=/akku><input type=hidden name=u value=");
      s += z.substring(0, p);
      s += F("><input name=n maxlength=30 aria-label=Name value=\"");
      s += html(z.substring(p + 1));
      s += F("\"> <button name=t value=n>Umbenennen</button> <button name=t value=l "
             "onclick=\"return confirm('Akku wirklich l&ouml;schen?')\">L&ouml;schen</button><br><small>");
      s += z.substring(0, p);
      s += F("</small></form>");
      if (s.length() > 1200) {
        web.sendContent(s);
        s = "";
      }
    }
    f.close();
  }
  // Neu laden, sobald ein anderer Akku aufliegt, aber nicht mitten in einer Eingabe
  s += F("<p><a href=/>Zur&uuml;ck zur Statusseite</a></p><script>let t=0;document.oninput=()=>t=1;setInterval(async()=>{"
         "try{const u=await(await fetch('/nfc',{cache:'no-store'})).text();if(!t&&u!='");
  s += u;
  s += F("')location='/akkus'}catch(e){}},2000)</script></html>");
  web.sendContent(s);
  web.sendContent("");
}

void akkuAktion() {
  String u = web.arg("u"), n = web.arg("n"), t = web.arg("t");
  int a = web.arg("a").toInt();
  if (t == "z" && (a == 1 || a == 2) && (!u.length() || uidOk(u.c_str()))) {
    setzeAkku(a - 1, u.c_str());
    if (u.length()) auflagen.vergeben(u.c_str());
    akkuSeite("Zuordnung für Ausgang " + String(a) + " gespeichert.");
    return;
  }
  if (!uidOk(u.c_str())) {
    akkuSeite("Ungültige Nummer.");
    return;
  }
  if (t == "l") {
    akkuSeite(speichereAkku(u, "") ? "Gelöscht." : "Löschen fehlgeschlagen.");
    return;
  }
  String name;                                 // ohne Steuerzeichen, sie wuerden die Datei stoeren
  for (size_t i = 0; i < n.length() && i < 90; i++) if ((uint8_t)n[i] >= 32) name += n[i];
  name.trim();
  if (!name.length()) akkuSeite("Bitte einen Namen eingeben.");
  else akkuSeite(speichereAkku(u, name) ? "Gespeichert." : "Nicht gespeichert: höchstens 40 Akkus.");
}

void speichereEinstellungen() {
  String w = web.arg("w"), t = web.arg("t"), u = web.arg("u");
  w.trim();
  t.trim();
  u.trim();
  if (w.length() && !w.startsWith("http://")) {
    einstellungen("Nicht gespeichert: Die Adresse von n8n muss mit http:// beginnen.");
    return;
  }
  if ((t.length() && !schluesselOk(t.c_str())) || (u.length() && !schluesselOk(u.c_str()))) {
    einstellungen("Nicht gespeichert: Ein Pushover-Schlüssel hat genau 30 Buchstaben und Ziffern.");
    return;
  }
  bool loeschen = web.arg("l") == "1";
  if (loeschen || t.length()) schreibe("/po_token.txt", poToken = loeschen ? String() : t);
  if (loeschen || u.length()) schreibe("/po_user.txt", poUser = loeschen ? String() : u);
  schreibe("/webhook.txt", webhook = w);
  pushoverFehler = "";
  n8nFehltSeit = 0;
  jetztDirekt = false;
  sendeUm = millis();
  einstellungen((poToken.length() > 0) != (poUser.length() > 0)
                    ? "Gespeichert, aber es fehlt noch einer der beiden Pushover-Schlüssel."
                    : "Gespeichert.");
}

// Waehrend eines Vorgangs kein Update: Kurve und Meldung gingen beim Neustart verloren
String updateSperre() {
  const Werte *w[] = {&werte1, &werte2};
  for (int i = 0; i < 2; i++) {
    int s = w[i]->status;
    if (habeDaten && ((s != 0 && s != 5 && s != 6) || balanciert(*w[i])))
      return "Ausgang " + String(i + 1) + " arbeitet gerade. Ein Update geht erst, wenn er fertig ist.";
  }
  return "";
}

uint32_t updatePlatz() { return (ESP.getFreeSketchSpace() - 0x1000) & 0xFFFFF000; }

void version() {
  String s = F("{\"version\":\"" VERSION "\",\"firmware\":\"");
  s += FIRMWARE;
  s += F("\",\"start\":");
  s += String((unsigned long)startKennung);
  s += F(",\"platz\":");
  s += String((unsigned long)updatePlatz());
  s += F(",\"sperre\":\"");
  s += updateSperre();
  s += F("\"}");
  web.send(200, "application/json", s);
}

// Nimmt die Datei stueckweise an. Umgeschaltet wird erst nach dem letzten Stueck.
void updateEmpfang() {
  HTTPUpload &u = web.upload();
  if (u.status == UPLOAD_FILE_START) {
    updateFertig = false;
    kennung.start();
    updateFehler = updateSperre();
    // Fremde Webseiten koennen diese Kopfzeile nicht mitschicken
    if (web.header("X-Polaron") != "1") updateFehler = "Bitte die Update-Seite benutzen.";
    if (!updateFehler.length() && !Update.begin(updatePlatz()))
      updateFehler = "Update nicht möglich (Code " + String((int)Update.getError()) +
                     "). Bitte den D1 Mini einmal stromlos machen.";
  } else if (u.status == UPLOAD_FILE_WRITE) {
    if (updateFehler.length()) return;
    if (u.totalSize == 0 && u.currentSize && u.buf[0] != 0xE9) updateFehler = "Das ist keine Firmware-Datei.";
    else if (Update.write(u.buf, u.currentSize) != u.currentSize)
      updateFehler = "Fehler beim Schreiben (Code " + String((int)Update.getError()) + ").";
    kennung.lies(u.buf, u.currentSize);
    if (updateFehler.length()) Update.end();   // verwirft das Empfangene
  } else if (u.status == UPLOAD_FILE_END) {
    if (updateFehler.length()) return;
    if (!kennung.gefunden) {
      Update.end();
      updateFehler = "Das ist keine Firmware für den Polaron-Monitor.";
    } else if (Update.end(true)) {
      updateFertig = true;
    } else {
      updateFehler = "Die Datei ist fehlerhaft (Code " + String((int)Update.getError()) + ").";
    }
  } else if (u.status == UPLOAD_FILE_ABORTED) {
    Update.end();
    updateFehler = "Übertragung abgebrochen.";
  }
}

void updateAntwort() {
  if (updateFertig) {
    web.send(200, "text/plain; charset=utf-8", "ok");
    neustartUm = millis() + 1000;
    return;
  }
  if (!updateFehler.length()) updateFehler = "Es kam keine Datei an.";
  web.send(400, "text/plain; charset=utf-8", updateFehler + " Die bisherige Version bleibt installiert.");
  updateFehler = "";
}

void testmeldung(bool direkt) {
  Meldung m;
  m.direkt = direkt;
  m.art = "test";
  m.titel = "Polaron-Monitor bereit (Version " VERSION ")";
  m.text = std::string("Statusseite: http://") + WiFi.localIP().toString().c_str();
  merke(m);
}

void setup() {
  pinMode(TASTER, INPUT_PULLUP);
  pinMode(LED_PAUSE, OUTPUT);
  Serial.setRxBufferSize(512);
  Serial.begin(19200);
  Serial.swap();                         // Empfang von RX auf D7 legen
  Serial1.begin(19200);                  // Senden auf D4

  leser.start();
  LittleFS.begin();
  if (File f = LittleFS.open(AKKUS, "r")) {
    akkusDa = f.available() > 0;
    f.close();
  }
  if (File f = LittleFS.open("/webhook.txt", "r")) {
    webhook = f.readString();
    f.close();
  }
  if (File f = LittleFS.open("/po_token.txt", "r")) {
    poToken = f.readString();
    f.close();
  }
  if (File f = LittleFS.open("/po_user.txt", "r")) {
    poUser = f.readString();
    f.close();
  }
  if (File f = LittleFS.open("/takt.txt", "r")) {
    int t = f.readString().toInt();
    intervall = constrain(t, 30, 300);
    f.close();
  }
  for (int i = 0; i < 2; i++) {
    if (File f = LittleFS.open(i == 0 ? "/z1.txt" : "/z2.txt", "r")) {
      zuletzt[i] = f.readString();
      f.close();
    }
  }
  WiFi.mode(WIFI_STA);
  WiFi.hostname("polaron");
  WiFiManager wm;
  WiFiManagerParameter ziel("ziel", "n8n-Webhook (optional)", webhook.c_str(), 120);
  WiFiManagerParameter user("user", "Pushover User Key (optional)", "", 40);
  WiFiManagerParameter token("token", "Pushover API-Token (optional)", "", 40);
  wm.setDebugOutput(false);
  wm.addParameter(&user);
  wm.addParameter(&token);
  wm.addParameter(&ziel);
  wm.setConnectTimeout(30);
  wm.setConfigPortalTimeout(300);
  wm.setSaveConfigCallback([] { neuEingerichtet = true; });
  if (!wm.autoConnect("Polaron-Setup", "polaron123")) ESP.restart();
  if (neuEingerichtet) {
    webhook = ziel.getValue();
    webhook.trim();
    schreibe("/webhook.txt", webhook);
    String u = user.getValue(), k = token.getValue();
    u.trim();
    k.trim();
    if (schluesselOk(u.c_str())) schreibe("/po_user.txt", poUser = u);
    if (schluesselOk(k.c_str())) schreibe("/po_token.txt", poToken = k);
    testmeldung(false);
  }
  WiFi.setAutoReconnect(true);
  MDNS.begin("polaron");
  configTime("CET-1CEST,M3.5.0,M10.5.0/3", "pool.ntp.org", "fritz.box");

  web.on("/", HTTP_GET, [] { web.send_P(200, "text/html; charset=utf-8", SEITE); });
  web.on("/inhalt", HTTP_GET, inhalt);
  web.on("/kurve", HTTP_GET, kurve);
  web.on("/test", HTTP_POST, [] { testmeldung(false); zurueck(); });
  web.on("/testdirekt", HTTP_POST, [] { testmeldung(true); zurueck(); });
  web.on("/einstellungen", HTTP_GET, [] { einstellungen(""); });
  web.on("/einstellungen", HTTP_POST, speichereEinstellungen);
  web.on("/pause", HTTP_POST, [] {
    pause();
    zurueck();
  });
  web.on("/stopp", HTTP_POST, [] {
    int nr = web.arg("a").toInt();
    if ((nr == 1 && werte1.status != 0) || (nr == 2 && werte2.status != 0)) wuenscheStopp(nr);
    zurueck();
  });
  web.on("/weiter", HTTP_POST, [] { weiter(); zurueck(); });
  web.on("/takt", HTTP_POST, [] {
    int t = web.arg("s").toInt();
    intervall = constrain(t, 30, 300);
    if (File f = LittleFS.open("/takt.txt", "w")) {
      f.print(intervall);
      f.close();
    }
    naechste = millis() + intervall * 1000UL;
    zurueck();
  });
  web.on("/neu", HTTP_POST, [] {
    web.send(200, "text/plain; charset=utf-8",
             "Einrichtung gestartet. Bitte mit dem WLAN \"Polaron-Setup\" verbinden.");
    delay(500);
    WiFi.disconnect(true);
    ESP.eraseConfig();                   // loescht die gespeicherten Zugangsdaten
    delay(500);
    ESP.restart();
  });
  web.on("/akkus", HTTP_GET, [] { akkuSeite(""); });
  web.on("/akku", HTTP_POST, akkuAktion);
  web.on("/nfc", HTTP_GET, [] { web.send(200, "text/plain", auflagen.letzte()); });
  web.on("/version", HTTP_GET, version);
  web.on("/update", HTTP_GET, [] { web.send_P(200, "text/html; charset=utf-8", UPDATE_SEITE); });
  web.on("/update", HTTP_POST, updateAntwort, updateEmpfang);
  web.collectHeaders("X-Polaron");
  startKennung = ESP.random();
  web.begin();
  naechste = millis();
}

void loop() {
  if (neustartUm && (int32_t)(millis() - neustartUm) >= 0) ESP.restart();
  taster();
  lader();
  if (!antwortUm && !stoppUm && !neustartUm) nfc();
  web.handleClient();
  MDNS.update();
  if (!antwortUm && !abfrageUm && !wartet && !stoppUm && !stoppLaeuft) melden();
}
