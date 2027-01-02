// ============================================================================
//  VERSION 22  (02.01.2027)
// ============================================================================
#define VERSION "22"
#pragma message "Polaron D1 Mini, Firmware-Version " VERSION

// Graupner Polaron EX -> Pushover und/oder n8n, mit einem D1 Mini (ESP8266) an der Modulbuchse
//
// Aenderungen:
//  22  Piepser fuer aktive Summer (mit Transistor) statt passiver Piezo: kurz = gelesen, kurz und lang = ohne Namen
//  21  Weniger Befehle an den Lader, damit der Touchscreen kuerzer gesperrt ist. Zaehler in der Diagnose
//  20  Zwei Akkus kurz nacheinander: jeder bekommt den richtigen Ausgang
//  19  Piepser (freiwillig): kurzer Ton, wenn der Leser einen Akku erkannt hat
//  18  Speicherplaetze schneller lesen und einstellen: mehrere Leseschritte je Anfrage des Laders
//  17  Akkuverwaltung (freiwillig): Akkus kommen vom Server, Vorgaenge gehen samt Kurve dorthin
//  16  Speicherplaetze des Laders lesen, je Akku hinterlegen und beim Auflegen einstellen (abschaltbar)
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
//             Piepser (optional), aktiver Summer: + an 5V, - an Kollektor eines NPN-Transistors (BC547),
//               Emitter an G, Basis ueber 1 kOhm an D8
//
// Taster:     kurz = Pause an/aus,  3 Sekunden halten = beide Ausgaenge stoppen
// Zwei Befehle veraendern etwas am Lader: Der Stopp-Befehl beendet einen Vorgang oder bestaetigt
// das Ende, sonst bliebe der Touchscreen gesperrt. Er ist kein Notausschalter. Der zweite waehlt einen
// Speicherplatz (nur an einem freien Ausgang). Starten kann die Firmware nichts.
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
#include <Ticker.h>
#include <deque>
#include <memory>
#include <time.h>
#include "polaron.h"
#include "nfc.h"
#include "speicher.h"
#include "verwaltung.h"
#include "seite.h"

static const char WEBHOOK_VORGABE[] = "";      // Adresse kommt in die Einstellungen, nicht hierher
static const int FEHLVERSUCHE = 6;             // danach "Verbindung verloren"
static const uint32_t UNGEFRAGT_MS = 20000;     // fragt der Lader so lange nicht, wird er angesprochen
static const uint32_t PAUSE_MS = 5 * 60000UL;     // Dauer einer Pause in ms

static const uint32_t RESERVE_MS = 60000UL;       // so lange darf n8n ausfallen
static const char PUSHOVER_HOST[] = "api.pushover.net";

// Steht in der .bin-Datei, damit die Update-Seite Projekt und Version erkennt
static const char FIRMWARE[] = "~POLARON-D1MINI~V" VERSION "~";

static const uint8_t TASTER = D5, LED_PAUSE = D6, PIEPSER = D8;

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
static const int AKKUS_MAX = 60;

Speicher speicher;                             // Speicherplaetze des Laders
bool speicherOk = false, automatik = false;    // Umschalten hat schon geklappt; beim Auflegen einstellen
bool spWartet = false, spStatus = false;       // Antwort auf eine Speicherabfrage oder den Status steht aus
uint32_t spUm = 0, spSeit = 0, eingestelltUm = 0;
int ketteFehler = 0;                           // unbeantwortete Leseschritte in Folge, siehe speicherKette()
char eingestelltUid[UID_LAENGE] = "";
int akkuPlatz[2] = {0, 0};                     // hinterlegter Speicherplatz des zugeordneten Akkus, 0 = keiner
static const char PLAETZE[] = "/plaetze.txt";  // je Zeile: Nummer;Platz an Ausgang 1;Platz an Ausgang 2
static const char PROFILE[] = "/profile.txt";  // je Zeile: Ausgang;Platz;Daten als Hex

// Akkuverwaltung: Hauptkopie der Akkus auf einem Server, hier bleibt eine Kopie fuer Ausfaelle
String appAdresse;                             // leer = ohne, dann wird alles hier gepflegt
bool appDa = false, appUebernommen = false, appPlaetze = true;   // erreichbar; Akkus uebergeben; Plaetze zu senden
uint32_t appListeUm = 0, appSperre = 0, appStand = 0;   // naechste Liste, Pause nach Fehler, letzte Liste
char appAufgelegt[UID_LAENGE] = "";            // noch zu melden
String appInfo = "noch keine Verbindung";
int appWartend = 0;                            // Vorgaenge, die noch nicht beim Server sind
Vorgang vorgang[2];                            // letzter beendeter Vorgang je Ausgang
bool vorgangSichern[2] = {false, false}, vorgangOffen[2] = {false, false};
uint32_t vorgangUm[2] = {0, 0};
Werte betrieb[2];                              // letzte Werte, waehrend der Ausgang arbeitete
static const uint32_t APP_ZEIT = 1500;         // so lange darf der Server brauchen (ms)
static const int WARTEND_MAX = 60;
static const char VORGAENGE[] = "/v";          // Ordner, je Vorgang eine Datei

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

// Wert zu einer Akkunummer aus einer Datei mit Zeilen "Nummer;Wert", leer = nicht vorhanden
String ausDatei(const char *datei, const char *uid) {
  File f = LittleFS.open(datei, "r");
  if (!f) return "";
  while (f.available()) {
    String z = f.readStringUntil('\n');
    int p = z.indexOf(';');
    if (p > 0 && z.substring(0, p) == uid) return z.substring(p + 1);
  }
  return "";
}

String gespeicherterName(const char *uid) { return ausDatei(AKKUS, uid); }

void hinterlegtePlaetze(const char *uid, int *p) {
  String z = ausDatei(PLAETZE, uid);
  int t = z.indexOf(';');
  p[0] = t > 0 ? z.substring(0, t).toInt() : 0;
  p[1] = t > 0 ? z.substring(t + 1).toInt() : 0;
  for (int i = 0; i < 2; i++) if (p[i] < 0 || p[i] >= Speicher::PLAETZE) p[i] = 0;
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
  int p[2];
  hinterlegtePlaetze(akkuUid[i], p);
  akkuPlatz[i] = p[i];
}

// Wert leer = Zeile loeschen. Erst eine neue Datei schreiben, dann tauschen.
bool inDatei(const char *datei, const String &uid, const String &wert, int &anzahl) {
  anzahl = 0;
  bool ok = true;
  File neu = LittleFS.open("/akkus.neu", "w");
  if (!neu) return false;
  if (File f = LittleFS.open(datei, "r")) {
    while (f.available()) {
      String z = f.readStringUntil('\n');
      if (z.indexOf(';') <= 0 || z.startsWith((uid + ";").c_str())) continue;
      neu.print(z + "\n");
      anzahl++;
    }
    f.close();
  }
  if (wert.length()) {
    if (anzahl >= AKKUS_MAX) ok = false;
    else {
      neu.print(uid + ";" + wert + "\n");
      anzahl++;
    }
  }
  neu.close();
  return ok && LittleFS.rename("/akkus.neu", datei);
}

// Name leer = Akku loeschen
bool speichereAkku(const String &uid, const String &name) {
  int anzahl;
  bool ok = inDatei(AKKUS, uid, name, anzahl);
  if (ok) akkusDa = anzahl > 0;
  if (ok && !name.length()) inDatei(PLAETZE, uid, "", anzahl);
  for (int i = 0; i < 2; i++) setzeAkku(i, String(akkuUid[i]).c_str());
  aufgelegtName = anzeigeName(auflagen.letzte());
  return ok;
}

bool nfcGenutzt() { return leser.jemals || akkusDa; }

bool arbeitet(int status) { return status != 0 && status != 5 && status != 6; }

// Akku aufgelegt: hinterlegten Speicherplatz an einem freien Ausgang einstellen
// ---- Piepser ---- einmal kurz = Akku gelesen, danach lang = Akku noch ohne Namen
// Ein Zeitgeber schaltet den Summer aus, auch waehrend das Programm auf den Server wartet.
Ticker summerAus;
bool piepserAn = true;
uint32_t langUm = 0;                           // wann der lange Ton kommt, 0 = keiner

void summe(uint32_t ms) {
  digitalWrite(PIEPSER, HIGH);
  summerAus.once_ms(ms, [] { digitalWrite(PIEPSER, LOW); });
}

void piepse() {
  if (piepserAn) summe(120);
}

void piepserPflege() {
  if (!langUm || (int32_t)(millis() - langUm) < 0) return;
  langUm = 0;
  if (piepserAn) summe(600);
}

bool erstStatus = false;                       // nach dem Auflegen kommt zuerst eine Abfrage
char spaeterUid[UID_LAENGE] = "";              // danach den Speicherplatz einstellen
bool vonHand[2] = {false, false};              // Akku auf der Seite zugeordnet, nicht mehr tauschen
void stelleJetztEin(const char *uid);

void stelleEinFuer(const char *uid) {
  // Erst jetzt steht fest, ob der Akku einen Namen hat (auch auf dem Server)
  if (!gespeicherterName(uid).length()) langUm = max((uint32_t)(millis() + 400), (uint32_t)1);
  if (erstStatus) {                            // welcher Ausgang ist frei? Antwort abwarten
    strcpy(spaeterUid, uid);
    return;
  }
  stelleJetztEin(uid);
}

void stelleJetztEin(const char *uid) {
  int p[2];
  hinterlegtePlaetze(uid, p);
  if (!automatik || !speicher.gelesen || speicher.art != Speicher::NICHTS || (!p[0] && !p[1])) return;
  if ((arbeitet(werte1.status) && !strcmp(uid, akkuUid[0])) ||
      (arbeitet(werte2.status) && !strcmp(uid, akkuUid[1]))) return;      // laedt gerade
  if (speicher.erfolg && eingestelltUm && !strcmp(uid, eingestelltUid) && millis() - eingestelltUm < 120000) return;
  if (pausiert) {
    speicher.info = "Pause ist aktiv, der Speicherplatz wurde nicht umgestellt.";
    return;
  }
  const Werte *w[] = {&werte1, &werte2};
  for (int i = 0; i < 2; i++)
    if (p[i] && habeDaten && w[i]->status == 0 && speicher.stelleEin(i, p[i], speicherOk)) {
      if (millis() - letzterBlock < 3000) speicher.status(werte1, werte2);   // Status ist noch frisch
      strcpy(eingestelltUid, uid);
      eingestelltUm = max((uint32_t)millis(), (uint32_t)1);
      return;
    }
  speicher.info = "Kein passender Ausgang frei, der Speicherplatz wurde nicht umgestellt.";
}

void nfc() {
  char uid[UID_LAENGE];
  if (!leser.lauf(millis(), uid)) return;
  if (auflagen.gesehen(uid, millis() / 1000)) {
    aufgelegtName = anzeigeName(uid);
    gelesenUm = max((uint32_t)millis(), (uint32_t)1);
    langUm = 0;
    piepse();
    spaeterUid[0] = 0;
    // Laeuft der vorige Akku schon? Gleich nachsehen, sonst wird er mit diesem verwechselt
    erstStatus = !pausiert && habeDaten && auflagen.andererWartet(uid, millis() / 1000);
    if (erstStatus) naechste = millis();
    if (appAdresse.length()) {                 // erst den aktuellen Stand holen, siehe verwaltung()
      strcpy(appAufgelegt, uid);
    } else {
      stelleEinFuer(uid);
    }
  }
}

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
    vonHand[i] = false;
    if (erste && !arbeitet(w[i]->status)) neu[i] = false;   // alter Vorgang von vor dem Einschalten
  }
  if ((neu[0] || neu[1]) && !speicher.warnung) speicher.info = "";
  uint32_t jetzt = millis() / 1000;
  uint32_t start[] = {(uint32_t)(jetzt - dauer[0]), (uint32_t)(jetzt - dauer[1])};
  if (neu[0] && neu[1]) {
    int a = dauer[1] > dauer[0] ? 1 : 0;       // laenger laufend = zuerst gestartet
    const char *uid[2];
    auflagen.nimmBeide(start[a], start[1 - a], uid[0], uid[1]);
    setzeAkku(a, uid[0]);
    setzeAkku(1 - a, uid[1]);
    return;
  }
  for (int i = 0; i < 2; i++) {
    if (!neu[i]) continue;
    int j = 1 - i;
    bool laeuft = arbeitet(w[j]->status);
    setzeAkku(i, auflagen.nimm(start[i], laeuft ? akkuUid[j] : "", jetzt));
    if (laeuft && !vonHand[j] && auflagen.vertauscht(akkuUid[j], start[j], akkuUid[i], start[i])) {
      String a = akkuUid[i], b = akkuUid[j];
      setzeAkku(i, b.c_str());
      setzeAkku(j, a.c_str());
    }
  }
}

// Beendeten Vorgang fuer die Akkuverwaltung festhalten
void haltFest(const Meldung &m, bool mitAkku) {
  bool ende = m.art == "fertig" || m.art == "beendet";
  if (!appAdresse.length() || (!ende && !m.vorgang)) return;   // Fehler ohne Vorgang, z. B. "Kein Akku"
  int i = m.ausgang - 1;
  const Verlauf &v = i ? verlauf2 : verlauf1;
  Vorgang &x = vorgang[i];
  bool derselbe = x.schluessel.size() && x.kurve == v.nummer();   // z. B. nach einer Unterbrechung
  time_t jetzt = time(nullptr);
  x.w = ergaenzt(v.letzte, betrieb[i]);
  x.art = m.vorgang;
  if (!x.art && x.w.status == 5) {             // zwischen zwei Abfragen gelaufen
    int c = x.w.code & 0xFF;
    if (c <= 2 || c == 5) x.art = 1;           // so endet nur ein Ladevorgang
  }
  x.ergebnis = m.art == "verbindung" ? "verloren" : m.art;
  x.programm = programmText(betrieb[i]);
  x.grund = m.art == "fehler" ? fehlerText((i ? werte2 : werte1).code) : endeText(x.w);
  x.uid = mitAkku ? akkuUid[i] : "";
  if (!derselbe) {
    char b[24];
    snprintf(b, sizeof b, "%08lx%08lx%d", (unsigned long)jetzt, (unsigned long)ESP.random(), i + 1);
    x.schluessel = b;
    x.ausgang = i + 1;
    x.kurve = v.nummer();
    long her = v.anzahl() ? (long)(millis() / 1000) - v.beginn() : x.w.minuten * 60L + x.w.sekunden;
    x.beginn = jetzt > 1700000000 ? (long)jetzt - her : 0;
  }
  vorgangSichern[i] = vorgangOffen[i] = true;
  vorgangUm[i] = millis();
}

void merke(Meldung m, bool mitAkku = true) {
  if (mitAkku && (m.ausgang == 1 || m.ausgang == 2) && akkuName[m.ausgang - 1].length()) {
    m.akku = akkuName[m.ausgang - 1].c_str();
    m.titel += ", " + m.akku;
  }
  if (m.ausgang == 1 || m.ausgang == 2) m.kurve = (m.ausgang == 1 ? verlauf1 : verlauf2).nummer();
  if (m.ausgang == 1 || m.ausgang == 2) haltFest(m, mitAkku);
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
// Jeder Befehl verlaengert die Sperre des Touchscreens. Zaehler je Minute, [0] = laufende Minute
uint8_t befehle[6] = {0}, fragen[6] = {0};
uint32_t zaehlMinute = 0;
int kettenAussetzer = 0;

void zaehle(uint8_t *z) {
  uint32_t m = millis() / 60000;
  for (; zaehlMinute != m; zaehlMinute++) {
    if (m - zaehlMinute > 6) zaehlMinute = m - 6;
    for (int i = 5; i > 0; i--) {
      befehle[i] = befehle[i - 1];
      fragen[i] = fragen[i - 1];
    }
    befehle[0] = fragen[0] = 0;
  }
  if (z && z[0] < 255) z[0]++;
}

void sende(const uint8_t *d, size_t n) {
  if (d != (const uint8_t *)ANTWORT) zaehle(befehle);
  fuell = 0;
  Serial1.write(d, n);
}

void weiter() {
  pausiert = false;
  naechste = millis();
}

void pause() {
  if (!speicher.abbruch("Pause gedrückt.")) return;   // Umschalten laeuft, gleich fertig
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
  if (verlauf1.nummer() != kurven[0]) betrieb[0] = Werte();
  if (verlauf2.nummer() != kurven[1]) betrieb[1] = Werte();
  if (arbeitet(werte1.status)) betrieb[0] = ergaenzt(werte1, betrieb[0]);
  if (arbeitet(werte2.status)) betrieb[1] = ergaenzt(werte2, betrieb[1]);
  neu = neu || werte1.status != alt1 || werte2.status != alt2;
  // Nur ein neues "Fertig" gleich nochmal pruefen, denn es wird danach bestaetigt
  bool nochmal = neu && (werte1.status == 5 || werte2.status == 5);
  naechste = millis() + (nochmal ? 0 : intervall * 1000UL);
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
  spStatus = false;
  speicher.status(werte1, werte2);
  if (erstStatus) {
    erstStatus = false;
    if (spaeterUid[0] && millis() - gelesenUm < 30000) stelleJetztEin(String(spaeterUid).c_str());
    spaeterUid[0] = 0;
  }
  Meldung m;
  // Fehler gleich beim Start: Der Akku gehoert noch zum vorigen Vorgang, also weglassen
  if (ausgang1.pruefe(werte1, m)) merke(m, werte1.status != 6 || arbeitet(alt1));
  if (ausgang2.pruefe(werte2, m)) merke(m, werte2.status != 6 || arbeitet(alt2));
  // Nach dem Balancieren stehen Kapazitaet, Kurve und Zeitpunkt der Nachricht endgueltig fest
  for (int i = 0; i < 2; i++) {
    if (!vorgangOffen[i] || vorgangSichern[i] || balanciert(*w[i]) || millis() - vorgangUm[i] < 30000) continue;
    vorgangOffen[i] = false;
    const Verlauf &v = i ? verlauf2 : verlauf1;
    if (v.nummer() != vorgang[i].kurve) continue;
    vorgang[i].w = ergaenzt(v.letzte, betrieb[i]);
    vorgangSichern[i] = true;
  }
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

void schreibe(const char *datei, const String &wert);

void speichereProfile() {
  File f = LittleFS.open("/profile.neu", "w");
  if (!f) return;
  for (int a = 0; a < 2; a++)
    for (int p = 0; p < Speicher::PLAETZE; p++) {
      char z[32];
      int n = snprintf(z, sizeof z, "%d;%d;", a, p);
      for (uint8_t b : speicher.daten[a][p]) n += snprintf(z + n, sizeof z - n, "%02X", b);
      f.print(String(z) + "\n");
    }
  f.close();
  LittleFS.rename("/profile.neu", PROFILE);
}

void ladeProfile() {
  File f = LittleFS.open(PROFILE, "r");
  if (!f) return;
  int n = 0;
  while (f.available()) {
    String z = f.readStringUntil('\n');
    int a, p, stelle = 0;
    if (sscanf(z.c_str(), "%d;%d;%n", &a, &p, &stelle) < 2 || a < 0 || a > 1 || p < 0 ||
        p >= Speicher::PLAETZE || z.length() != stelle + 2 * Speicher::LAENGE) continue;
    for (size_t k = 0; k < Speicher::LAENGE; k++)
      speicher.daten[a][p][k] = strtoul(z.substring(stelle + 2 * k, stelle + 2 * k + 2).c_str(), nullptr, 16);
    n++;
  }
  f.close();
  speicher.gelesen = n == 2 * Speicher::PLAETZE;
}

// Ergebnisse des Speicher-Ablaufs sichern
void speicherPflege() {
  if (speicher.art == Speicher::NICHTS) {      // abgebrochen: spaete Antwort verwerfen
    spWartet = false;
    ketteFehler = 0;
  }
  if (speicher.neueDaten) {
    speicher.neueDaten = false;
    appPlaetze = true;
    speichereProfile();
  }
  if (speicher.geschafft) {
    speicher.geschafft = false;
    if (!speicherOk) schreibe("/sp_ok.txt", "1");
    speicherOk = true;
  }
  if (speicher.warnung && (automatik || speicherOk)) {   // nichts mehr von selbst umstellen
    automatik = speicherOk = false;
    schreibe("/auto.txt", "0");
    schreibe("/sp_ok.txt", "0");
  }
}

bool speicherSenden() {
  int b = speicher.bedarf();
  return !pausiert && !wartet && !spWartet && (b == Speicher::PROFIL || b == Speicher::BEFEHL);
}

// Den naechsten Leseschritt gleich anhaengen, statt auf die naechste Anfrage des Laders zu warten
// (etwa 4 s). Der Umschaltbefehl und der Status danach warten weiterhin auf die Anfrage.
// Antwortet der Lader zweimal nicht, geht es wie frueher mit einem Schritt je Anfrage weiter.
void speicherKette(bool auchStatus) {
  if (pausiert || antwortUm || stoppUm || stoppLaeuft || ketteFehler >= 2 || stoppFuer() || faellig()) return;
  int b = speicher.bedarf();
  if (b == Speicher::PROFIL) {
    spUm = millis() + 330;
  } else if (b == Speicher::STATUS && auchStatus) {
    spStatus = true;
    naechste = millis();
    abfrageUm = millis() + 330;
  }
}

void lader() {
  while (Serial.available()) {
    if (fuell == sizeof puffer) fuell = 0;
    puffer[fuell++] = Serial.read();
    const size_t f = sizeof FRAGE - 1;
    if (fuell >= f && !memcmp(puffer + fuell - f, FRAGE, f)) {
      fuell = 0;
      zaehle(fragen);
      antwortUm = millis() + 20;         // dem Lader Zeit zum Umschalten lassen
      if (stoppFuer()) stoppUm = millis() + 330;
      else if (faellig()) abfrageUm = millis() + 330;
      else if (speicherSenden()) spUm = millis() + 330;
    } else if (fuell >= 2 && puffer[fuell - 1] == 0x06 && puffer[fuell - 2] == 0x0D) {
      if (const uint8_t *n = findeBlock(puffer, fuell)) {
        verarbeite(n);
        fuell = 0;
        speicherKette(false);
      } else if (spWartet && speicher.bedarf() == Speicher::PROFIL) {
        if (const uint8_t *p = findeBlock(puffer, fuell, Speicher::LAENGE)) {
          spWartet = false;
          ketteFehler = 0;
          speicher.profil(p, millis() - letzterBlock);
          fuell = 0;
          speicherKette(true);
        }
      }
    } else if (spWartet && speicher.bedarf() == Speicher::BEFEHL && puffer[fuell - 1] == 0x0D) {
      if (int q = findeQuittung(puffer, fuell)) {
        spWartet = false;
        speicher.quittung(q);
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
  if (spUm && !antwortUm && (int32_t)(jetzt - spUm) >= 0) {
    spUm = 0;
    if (speicherSenden()) {
      uint8_t d[Speicher::PUFFER];
      size_t n = speicher.baue(d);
      spWartet = true;
      spSeit = jetzt;
      sende(d, n);
    }
  }
  if (spWartet && millis() - spSeit > 2000) {
    spWartet = false;
    if (speicher.bedarf() == Speicher::BEFEHL) speicher.quittung(0);
    else {
      ketteFehler++;
      kettenAussetzer++;
      speicher.keineAntwort();
    }
  }
  if (speicher.bedarf() == Speicher::STATUS && !spStatus) {   // frischen Status holen
    spStatus = true;
    naechste = millis();
  }
  if (!antwortUm && !stoppUm && !stoppLaeuft && !spUm && !spWartet && ((abfrageUm && (int32_t)(jetzt - abfrageUm) >= 0) ||
                     (faellig() && (int32_t)(jetzt - naechste) > UNGEFRAGT_MS && jetzt - letzteAbfrage > UNGEFRAGT_MS))) {
    abfrageUm = 0;
    letzteAbfrage = jetzt;
    wartet = true;
    sende(ABFRAGE, sizeof ABFRAGE);
  }
  if (wartet && millis() - letzteAbfrage > 2000) {   // keine Antwort, bald neu versuchen
    wartet = false;
    if (++fehlversuche == FEHLVERSUCHE) {
      habeDaten = false;
      speicher.abbruch("Der Lader antwortet nicht.");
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

// ---- Akkuverwaltung ----
// Anfrage an den Server, daten leer = nur lesen. Antwort: HTTP-Code, unter 0 = nicht erreichbar
int frageApp(const char *weg, const String &daten, String &antwort) {
  WiFiClient client;
  HTTPClient http;
  http.setReuse(false);
  http.setTimeout(APP_ZEIT);
  if (!http.begin(client, appAdresse + weg)) return -1;
  if (daten.length()) http.addHeader("Content-Type", "text/plain; charset=utf-8");
  int code = daten.length() ? http.POST(daten) : http.GET();
  if (code == 200 && http.getSize() < 8000) antwort = http.getString();
  http.end();
  appDa = code == 200;
  if (appDa) appSperre = 0;
  else {
    appSperre = max((uint32_t)(millis() + 60000), (uint32_t)1);   // eine Minute in Ruhe lassen
    appInfo = code < 0 ? String("nicht erreichbar") : "Fehler " + String(code);
  }
  return code;
}

// Akkus und Plaetze aus der Liste uebernehmen. Erst neue Dateien schreiben, dann tauschen.
bool uebernimmListe(const String &t) {
  if (!listeOk(t.c_str(), AKKUS_MAX)) return false;
  File a = LittleFS.open("/akkus.neu", "w"), p = LittleFS.open("/plaetze.neu", "w");
  if (!a || !p) return false;
  const char *ab = t.c_str();
  std::string z;
  AkkuZeile x;
  int n = 0;
  while (naechsteZeile(ab, z)) {
    if (!liesAkkuZeile(z, x)) continue;        // erste und letzte Zeile
    a.print(String((x.uid + ";" + x.name + "\n").c_str()));
    if (x.platz[0] || x.platz[1])
      p.print(String((x.uid + ";" + std::to_string(x.platz[0]) + ";" + std::to_string(x.platz[1]) + "\n").c_str()));
    n++;
  }
  a.close();
  p.close();
  if (!LittleFS.rename("/akkus.neu", AKKUS) || !LittleFS.rename("/plaetze.neu", PLAETZE)) return false;
  akkusDa = n > 0;
  for (int i = 0; i < 2; i++) setzeAkku(i, String(akkuUid[i]).c_str());
  aufgelegtName = anzeigeName(auflagen.letzte());
  return true;
}

// Aufgelegten Akku melden, aktuellen Stand holen, dann den Speicherplatz einstellen
void meldeAufgelegt() {
  String uid = appAufgelegt, t;
  appAufgelegt[0] = 0;
  if (frageApp("/api/d1/aufgelegt", uid, t) == 200) {
    AkkuZeile x;
    std::string z;
    const char *ab = t.c_str();
    naechsteZeile(ab, z);
    int n;
    if (liesAkkuZeile(z, x) && uid == x.uid.c_str()) {
      // Nur schreiben, wenn sich etwas geaendert hat
      if (gespeicherterName(uid.c_str()) != x.name.c_str()) speichereAkku(uid, x.name.c_str());
      int p[2];
      hinterlegtePlaetze(uid.c_str(), p);
      if (p[0] != x.platz[0] || p[1] != x.platz[1])
        inDatei(PLAETZE, uid, x.platz[0] || x.platz[1] ? String(x.platz[0]) + ";" + String(x.platz[1]) : String(), n);
      for (int i = 0; i < 2; i++) setzeAkku(i, String(akkuUid[i]).c_str());
    } else if (z == "NEU" && appUebernommen && gespeicherterName(uid.c_str()).length()) {
      speichereAkku(uid, "");                  // auf dem Server geloescht
    }
  }
  stelleEinFuer(uid.c_str());                  // ohne Server gilt die Kopie
}

// Vorgang als Datei ablegen, damit er einen Stromausfall uebersteht
void sichereVorgang(int i) {
  vorgangSichern[i] = false;
  const Verlauf &v = i ? verlauf2 : verlauf1;
  if (v.nummer() != vorgang[i].kurve) return;  // schon der naechste Vorgang
  if (appWartend >= WARTEND_MAX) {             // aeltesten verwerfen, die Namen beginnen mit der Uhrzeit
    String alt;
    Dir d = LittleFS.openDir(VORGAENGE);
    while (d.next()) if (!alt.length() || strcmp(d.fileName().c_str(), alt.c_str()) < 0) alt = d.fileName();
    if (alt.length() && LittleFS.remove(String(VORGAENGE) + "/" + alt)) appWartend--;
  }
  String s;
  s.reserve(600 + v.anzahl() * 20);
  vorgangJson(s, vorgang[i], v);
  String datei = String(VORGAENGE) + "/" + vorgang[i].schluessel.c_str();
  bool neu = !LittleFS.exists(datei);
  File f = LittleFS.open(datei.c_str(), "w");
  if (!f) return;
  bool ok = f.print(s) == s.length();
  f.close();
  if (!ok) LittleFS.remove(datei);
  if (ok && neu) appWartend++;
  else if (!ok && !neu) appWartend--;
}

void sendeVorgang() {
  Dir d = LittleFS.openDir(VORGAENGE);
  if (!d.next()) {
    appWartend = 0;
    return;
  }
  String datei = String(VORGAENGE) + "/" + d.fileName(), s, t;
  if (File f = LittleFS.open(datei.c_str(), "r")) {
    s = f.readString();
    f.close();
  }
  int code = s.length() ? frageApp("/api/d1/vorgang", s, t) : 400;
  if (code != 200 && code != 400) return;      // spaeter noch einmal
  LittleFS.remove(datei);                      // 400 = unbrauchbar, wuerde nie angenommen
  if (appWartend > 0) appWartend--;
}

void uebergibAkkus() {                         // bisherige Akkus dem Server geben, einmal je Adresse
  String s, t;
  s.reserve(2500);
  if (File f = LittleFS.open(AKKUS, "r")) {
    while (f.available()) {
      String z = f.readStringUntil('\n');
      int k = z.indexOf(';'), p[2];
      if (k <= 0) continue;
      hinterlegtePlaetze(z.substring(0, k).c_str(), p);
      s += z.substring(0, k) + ";" + String(p[0]) + ";" + String(p[1]) + ";" + z.substring(k + 1) + "\n";
    }
    f.close();
  }
  if (s.length() && frageApp("/api/d1/uebernahme", s, t) != 200) return;
  appUebernommen = true;
  schreibe("/app_ok.txt", appAdresse);
}

void sendePlaetze() {
  String s, t;
  s.reserve(1000);
  for (int a = 0; a < 2; a++)
    for (int p = 0; p < Speicher::PLAETZE; p++) {
      char z[32];
      int n = snprintf(z, sizeof z, "%d;%d;", a, p);
      for (uint8_t b : speicher.daten[a][p]) n += snprintf(z + n, sizeof z - n, "%02X", b);
      s += z;
      s += "\n";
    }
  int code = frageApp("/api/d1/plaetze", s, t);
  if (code == 200 || code == 400) appPlaetze = false;
}

// Hoechstens eine Anfrage je Durchlauf, damit der Lader nie lange warten muss
void verwaltung() {
  if (!appAdresse.length()) return;
  for (int i = 0; i < 2; i++) if (vorgangSichern[i]) return sichereVorgang(i);
  bool wlan = WiFi.status() == WL_CONNECTED;
  if (appAufgelegt[0]) {
    if (wlan) return meldeAufgelegt();
    String uid = appAufgelegt;
    appAufgelegt[0] = 0;
    return stelleEinFuer(uid.c_str());
  }
  if (!wlan || (appSperre && (int32_t)(millis() - appSperre) < 0)) return;
  if (appPlaetze && speicher.gelesen) return sendePlaetze();   // zuerst: daraus ergibt sich der Akkutyp
  if (!appUebernommen) return uebergibAkkus();
  if ((int32_t)(millis() - appListeUm) >= 0) {
    String t;
    if (frageApp("/api/d1/liste", "", t) != 200) return;
    appListeUm = millis() + 600000;
    uint32_t stand = pruefzahl(t.c_str());
    if (stand == appStand) appInfo = "verbunden";
    else if (uebernimmListe(t)) {
      appStand = stand;
      appInfo = "verbunden";
    } else appInfo = "Liste unbrauchbar";
    return;
  }
  if (appWartend > 0) sendeVorgang();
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
      t += F(" <a href=/akkus>zuordnen</a></p>");
    }
    if (speicher.gelesen && w.speicher < Speicher::PLAETZE) {
      t += F("<p><small>");
      t += html(speicher.text(nr - 1, w.speicher).c_str());
      t += F("</small></p>");
      if (arbeitet(w.status) && akkuPlatz[nr - 1] && akkuPlatz[nr - 1] != w.speicher) {
        t += F("<p><b>Achtung: F&uuml;r diesen Akku ist ");
        t += html(speicher.text(nr - 1, akkuPlatz[nr - 1]).c_str());
        t += F(" hinterlegt.</b></p>");
      }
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
  s.reserve(5200);
  if (speicher.art != Speicher::NICHTS || speicher.info.length()) {
    s += F("<p><b>");
    s += html((speicher.art != Speicher::NICHTS ? speicher.fortschritt() : speicher.info).c_str());
    s += F("</b></p>");
  }
  const char *wartend = auflagen.wartet(millis() / 1000);
  bool laeuft = (arbeitet(werte1.status) && !strcmp(wartend, akkuUid[0])) ||
                (arbeitet(werte2.status) && !strcmp(wartend, akkuUid[1]));   // liegt noch auf dem Leser
  if (wartend[0] && !laeuft) {
    s += F("<p>Aufgelegt: <b>");
    s += html(aufgelegtName);
    s += F("</b>. Gilt f&uuml;r den Ausgang, der als N&auml;chstes startet.");
    if (aufgelegtName.startsWith("Akku ohne Namen")) {
      s += F(" <a href=\"");
      s += appAdresse.length() && appDa ? html(appAdresse) + "/akku/uid/" + wartend : String("/akkus");
      s += F("\">Namen vergeben</a>");
    }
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
  zaehle(nullptr);
  s += F("<br>Befehle an den Lader je Minute, neueste zuerst: ");
  for (int i = 0; i < 6; i++) s += (i ? ", " : "") + String(befehle[i]);
  s += F(". Fragen des Laders: ");
  for (int i = 0; i < 6; i++) s += (i ? ", " : "") + String(fragen[i]);
  if (kettenAussetzer) {
    s += F(". Ohne Antwort: ");
    s += String(kettenAussetzer);
  }
  if (nfcGenutzt()) {
    s += leser.bereit ? F("<br>NFC-Leser: bereit") : F("<br>NFC-Leser: antwortet nicht");
    if (leser.neustarts) {
      s += F(", Neustarts: ");
      s += String(leser.neustarts);
    }
  }
  s += F("</p>");
  if (appAdresse.length()) {
    s += F("<p>Akkuverwaltung: ");
    s += html(appInfo);
    if (appWartend > 0) {
      s += F(", noch zu &uuml;bertragen: ");
      s += String(appWartend);
    }
    s += F("</p>");
  }
  if (nfcGenutzt() || appAdresse.length()) {
    s += F("<form action=\"");
    s += appAdresse.length() && appDa ? html(appAdresse) + "/aufgelegt" : String("/akkus");
    s += F("\"><button>Akkus</button></form>");
  }
  s += F("<form method=post action=/test>"
       "<button>Testnachricht senden</button></form>"
       "<form action=/speicher><button>Speicherpl&auml;tze</button></form>"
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
  s.reserve(3200);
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
         "<h2>Akkuverwaltung (optional)</h2><label>Adresse des Servers, leer = ohne"
         "<input name=d maxlength=100 placeholder=\"http://...:8080\" value=\"");
  s += html(appAdresse);
  s += F("\"></label><p>Dann kommen die Akkus vom Server, und jeder beendete Vorgang wird samt Kurve dorthin "
         "&uuml;bertragen.</p><h2>Piepser (optional)</h2><label><input type=checkbox name=p value=1");
  if (piepserAn) s += F(" checked");
  s += F("> Piepsen, wenn ein Akku gelesen wurde</label><button>Speichern</button></form>"
         "<form method=post action=/ton><button>Piepser testen</button></form>");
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
  bool app = appAdresse.length();              // Namen werden dann nur auf dem Server gepflegt
  if (app) {
    s += F("<p>Die Akkus werden in der <a href=\"");
    s += html(appAdresse);
    s += F("\">Akkuverwaltung</a> bearbeitet. Hier l&auml;sst sich nur die Zuordnung &auml;ndern.</p>");
  } else s += F("<h2>Zuletzt aufgelegt</h2>");
  if (app) {
  } else if (u[0]) {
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
  if (!app) s += F("<h2>Gespeichert</h2>");
  if (!app && !akkusDa) s += F("<p>Noch keine Akkus.</p>");
  if (File f = app ? File() : LittleFS.open(AKKUS, "r")) {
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
      s += F(" &middot; <a href=/platz?u=");
      s += z.substring(0, p);
      s += F(">Speicherplatz</a></small></form>");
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
    vonHand[a - 1] = true;
    if (u.length()) auflagen.vergeben(u.c_str());
    Vorgang &x = vorgang[a - 1];               // schon beendeten Vorgang mit dem richtigen Akku nachmelden
    if (x.schluessel.size() && x.kurve == (a == 2 ? verlauf2 : verlauf1).nummer()) {
      x.uid = akkuUid[a - 1];
      vorgangSichern[a - 1] = true;
    }
    akkuSeite("Zuordnung für Ausgang " + String(a) + " gespeichert.");
    return;
  }
  if (appAdresse.length()) {
    akkuSeite("Bitte in der Akkuverwaltung ändern.");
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
  else akkuSeite(speichereAkku(u, name) ? "Gespeichert." : "Nicht gespeichert: höchstens 60 Akkus.");
}

void kopf(String &s, const __FlashStringHelper *titel, const String &hinweis) {
  s += F("<!DOCTYPE html><html lang=de><meta charset=utf-8>"
         "<meta name=viewport content=\"width=device-width\"><title>Polaron-Monitor: ");
  s += titel;
  s += F("</title><style>:root{color-scheme:light dark}body{font:17px sans-serif;max-width:32em;margin:2em auto;"
         "padding:0 1em}select{font:inherit;padding:.4em;max-width:100%}button{font:inherit;padding:.5em 1em;"
         "margin:.3em 0}form{margin:.8em 0}td,th{text-align:left;padding:.2em 1em .2em 0}</style><h1>");
  s += titel;
  s += F("</h1>");
  if (hinweis.length()) {
    s += F("<p><b>");
    s += html(hinweis);
    s += F("</b></p>");
  }
}

// Auswahl der Plaetze eines Ausgangs. Platz 0 (Automatik) steht nicht zur Wahl.
void platzwahl(String &s, int a, int gewaehlt, const __FlashStringHelper *leer) {
  s += F("<select name=p");
  s += String(a + 1);
  s += F("><option value=0>");
  s += leer;
  s += F("</option>");
  for (int p = 1; p < Speicher::PLAETZE; p++) {
    if (!Speicher::sinnvoll(speicher.daten[a][p])) continue;
    s += F("<option value=");
    s += String(p);
    if (p == gewaehlt) s += F(" selected");
    s += ">" + html(speicher.text(a, p).c_str()) + "</option>";
  }
  s += F("</select>");
}

void speicherSeite(const String &hinweis) {
  web.setContentLength(CONTENT_LENGTH_UNKNOWN);
  web.send(200, "text/html; charset=utf-8", "");
  String s;
  s.reserve(2200);
  kopf(s, F("Speicherpl&auml;tze"), hinweis);
  bool laeuft = speicher.art != Speicher::NICHTS;
  s += F("<p id=i>");
  s += html((laeuft ? speicher.fortschritt() : speicher.info).c_str());
  s += F("</p>");
  if (!laeuft) {
    s += F("<form method=post action=/speicher><button name=t value=l>Alle auslesen</button><br><small>Dauert "
           "eine halbe bis 3 Minuten. Das Display des Laders ist dabei gesperrt, und es darf nichts laufen. Am Lader wird nichts "
           "ver&auml;ndert.</small></form>");
  }
  web.sendContent(s);
  s = "";
  if (speicher.gelesen) {
    if (!laeuft) {
      s += F("<h2>Von Hand einstellen</h2>");
      for (int a = 0; a < 2; a++) {
        s += F("<form method=post action=/speicher><label>Ausgang ");
        s += String(a + 1);
        s += F(": ");
        platzwahl(s, a, 0, F("bitte w&auml;hlen"));
        s += F("</label> <button name=t value=e");
        s += String(a + 1);
        s += F(">Einstellen</button></form>");
        web.sendContent(s);
        s = "";
      }
      s += F("<h2>Beim Auflegen einstellen</h2><p>");
      if (speicherOk) {
        s += automatik ? F("Eingeschaltet. ") : F("Ausgeschaltet. ");
        s += F("Liegt ein Akku auf dem Leser, wird sein Speicherplatz an einem freien Ausgang eingestellt. "
               "Gestartet wird immer am Lader.</p><form method=post action=/speicher><button name=t value=a>");
        s += automatik ? F("Ausschalten") : F("Einschalten");
        s += F("</button></form>");
      } else {
        s += F("Geht erst, wenn das Einstellen von Hand einmal geklappt hat. Bitte ohne angeschlossenen Akku testen.</p>");
      }
    }
    s += F("<h2>Ausgelesen</h2><p><a href=/speicher.txt download>Sicherung herunterladen</a></p>");
    for (int a = 0; a < 2; a++) {
      s += F("<h3>Ausgang ");
      s += String(a + 1);
      s += F("</h3><table>");
      for (int p = 0; p < Speicher::PLAETZE; p++) {
        s += F("<tr><td>");
        s += String(p);
        s += F("<td>");
        s += html(Speicher::text(speicher.daten[a][p], p == 0).c_str());
      }
      s += F("</table>");
      web.sendContent(s);
      s = "";
    }
  }
  s += F("<p><a href=/>Zur&uuml;ck zur Statusseite</a></p>");
  if (laeuft) s += F("<script>setInterval(async()=>{try{const t=await(await fetch('/sp',{cache:'no-store'})).text();"
                     "if(t)document.getElementById('i').textContent=t;else location='/speicher'}catch(e){}},2000)</script>");
  s += F("</html>");
  web.sendContent(s);
  web.sendContent("");
}

void speicherAktion() {
  String t = web.arg("t");
  if (speicher.art != Speicher::NICHTS) return speicherSeite("Bitte warten, bis der laufende Vorgang fertig ist.");
  if (t == "a") {
    if (!speicherOk || !speicher.gelesen) return speicherSeite("Erst auslesen und das Einstellen von Hand testen.");
    automatik = !automatik;
    schreibe("/auto.txt", automatik ? "1" : "0");
    return speicherSeite("");
  }
  if (!habeDaten || pausiert) return speicherSeite(pausiert ? "Bitte zuerst die Pause beenden." : "Der Lader antwortet nicht.");
  if (t == "l") {
    if (werte1.status || werte2.status) return speicherSeite("An beiden Ausgängen darf nichts laufen.");
    speicher.leseAlle();
  } else if (t == "e1" || t == "e2") {
    int a = t == "e2";
    if (!speicher.stelleEin(a, web.arg(a ? "p2" : "p1").toInt())) return speicherSeite("Bitte einen Speicherplatz wählen.");
  }
  speicherSeite("");
}

void speicherSicherung() {
  String s;
  s.reserve(2400);
  s += F("Speicherplaetze des Polaron EX. Gesichert sind Akkutyp, Zellenzahl und Kapazitaet,\r\n"
         "nicht aber Stroeme, Abschaltspannungen und Zyklen.\r\n\r\nAusgang;Platz;Inhalt;Rohdaten\r\n");
  for (int a = 0; a < 2; a++)
    for (int p = 0; p < Speicher::PLAETZE; p++) {
      s += String(a + 1) + ";" + String(p) + ";" + Speicher::text(speicher.daten[a][p], p == 0).c_str() + ";";
      char b[4];
      for (uint8_t x : speicher.daten[a][p]) {
        snprintf(b, sizeof b, "%02X", x);
        s += b;
      }
      s += "\r\n";
    }
  web.send(speicher.gelesen ? 200 : 404, "text/plain; charset=utf-8", s);
}

// Speicherplaetze eines Akkus hinterlegen
void platzSeite(const String &hinweis) {
  String u = web.arg("u"), name = uidOk(u.c_str()) ? gespeicherterName(u.c_str()) : String();
  if (!name.length()) return akkuSeite("Diesen Akku gibt es nicht.");
  String s;
  s.reserve(4200);
  kopf(s, F("Speicherplatz"), hinweis);
  s += F("<p>Akku: <b>");
  s += html(name);
  s += F("</b></p>");
  if (speicher.gelesen) {
    int p[2];
    hinterlegtePlaetze(u.c_str(), p);
    s += F("<form method=post action=/platz><input type=hidden name=u value=");
    s += u;
    s += F("><p><label>Ausgang 1: ");
    platzwahl(s, 0, p[0], F("nicht benutzen"));
    s += F("</label></p><p><label>Ausgang 2: ");
    platzwahl(s, 1, p[1], F("nicht benutzen"));
    s += F("</label></p><button>Speichern</button></form><p>Sind beide Ausg&auml;nge frei, wird Ausgang 1 eingestellt. "
           "Akkutyp und Zellenzahl m&uuml;ssen zum Akku passen.</p>");
  } else {
    s += F("<p>Bitte zuerst die <a href=/speicher>Speicherpl&auml;tze auslesen</a>.</p>");
  }
  s += F("<p><a href=/akkus>Zur&uuml;ck zu den Akkus</a></p></html>");
  web.send(200, "text/html; charset=utf-8", s);
}

void platzAktion() {
  if (appAdresse.length()) return akkuSeite("Bitte in der Akkuverwaltung ändern.");
  String u = web.arg("u");
  int p[] = {(int)web.arg("p1").toInt(), (int)web.arg("p2").toInt()}, n;
  for (int a = 0; a < 2; a++)
    if (p[a] < 0 || p[a] >= Speicher::PLAETZE || (p[a] && !Speicher::sinnvoll(speicher.daten[a][p[a]])))
      return platzSeite("Diesen Speicherplatz gibt es nicht.");
  if (!speicher.gelesen || !uidOk(u.c_str()) || !gespeicherterName(u.c_str()).length()) return platzSeite("");
  bool ok = inDatei(PLAETZE, u, p[0] || p[1] ? String(p[0]) + ";" + String(p[1]) : String(), n);
  for (int i = 0; i < 2; i++) setzeAkku(i, String(akkuUid[i]).c_str());
  platzSeite(ok ? "Gespeichert." : "Nicht gespeichert.");
}

void speichereEinstellungen() {
  String w = web.arg("w"), t = web.arg("t"), u = web.arg("u"), d = web.arg("d");
  w.trim();
  d.trim();
  while (d.length() && d[d.length() - 1] == '/') d = d.substring(0, d.length() - 1);
  if (d.length() && (!d.startsWith("http://") || d.indexOf(' ') >= 0)) {
    einstellungen("Nicht gespeichert: Die Adresse der Akkuverwaltung muss mit http:// beginnen.");
    return;
  }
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
  piepserAn = web.arg("p") == "1";
  schreibe("/piep.txt", piepserAn ? "1" : "0");
  if (!(d == appAdresse)) {
    schreibe("/app.txt", appAdresse = d);
    schreibe("/app_ok.txt", "");
    appDa = appUebernommen = false;
    appPlaetze = true;
    appStand = appSperre = 0;
    appListeUm = millis();
    appInfo = "noch keine Verbindung";
  }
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
  if (speicher.art != Speicher::NICHTS) return "Die Speicherplätze werden gerade bearbeitet. Bitte kurz warten.";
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
  pinMode(PIEPSER, OUTPUT);
  digitalWrite(PIEPSER, LOW);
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
  ladeProfile();
  if (File f = LittleFS.open("/sp_ok.txt", "r")) {
    speicherOk = f.readString() == "1";
    f.close();
  }
  if (File f = LittleFS.open("/piep.txt", "r")) {
    piepserAn = f.readString() != "0";
    f.close();
  }
  if (File f = LittleFS.open("/auto.txt", "r")) {
    automatik = speicherOk && speicher.gelesen && f.readString() == "1";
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
  if (File f = LittleFS.open("/app.txt", "r")) {
    appAdresse = f.readString();
    f.close();
  }
  if (File f = LittleFS.open("/app_ok.txt", "r")) {
    appUebernommen = appAdresse.length() && f.readString() == appAdresse;
    f.close();
  }
  LittleFS.mkdir(VORGAENGE);
  for (Dir d = LittleFS.openDir(VORGAENGE); d.next();) appWartend++;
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
  web.on("/ton", HTTP_POST, [] {
    summe(120);                                // auch bei ausgeschaltetem Piepser
    einstellungen("Der Piepser sollte gerade einmal kurz zu hören gewesen sein.");
  });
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
  web.on("/speicher", HTTP_GET, [] { speicherSeite(""); });
  web.on("/speicher", HTTP_POST, speicherAktion);
  web.on("/speicher.txt", HTTP_GET, speicherSicherung);
  web.on("/sp", HTTP_GET, [] { web.send(200, "text/plain; charset=utf-8", speicher.fortschritt().c_str()); });
  web.on("/platz", HTTP_GET, [] { platzSeite(""); });
  web.on("/platz", HTTP_POST, platzAktion);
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
  piepserPflege();
  lader();
  if (!antwortUm && !stoppUm && !spUm && !neustartUm) nfc();
  speicherPflege();
  web.handleClient();
  MDNS.update();
  if (!antwortUm && !abfrageUm && !wartet && !stoppUm && !stoppLaeuft && !spUm && !spWartet) {
    verwaltung();
    melden();
  }
}
