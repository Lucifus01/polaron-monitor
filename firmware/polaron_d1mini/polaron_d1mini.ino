// ============================================================================
//  VERSION 8  (22.12.2026)
// ============================================================================
#define VERSION "8"
#pragma message "Polaron D1 Mini, Firmware-Version " VERSION

// Graupner Polaron EX -> n8n, mit einem D1 Mini (ESP8266) an der Modulbuchse
//
// Aenderungen:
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
//
// Taster:     kurz = Pause an/aus,  3 Sekunden halten = beide Ausgaenge stoppen
// Der Lader wird nur gelesen. Einzige Ausnahme ist der Stopp-Befehl: Er bestaetigt
// ein Ladeende, sonst bliebe der Touchscreen gesperrt, und dient als Notstopp.
//
// Jede Abfrage sperrt fuer kurze Zeit den Touchscreen des Laders. Deshalb wird
// nur selten abgefragt, und die Statusseite hat einen Pausenknopf.
#include <ESP8266WiFi.h>
#include <ESP8266HTTPClient.h>
#include <ESP8266WebServer.h>
#include <ESP8266mDNS.h>
#include <LittleFS.h>
#include <WiFiManager.h>
#include <deque>
#include <time.h>
#include "polaron.h"
#include "seite.h"

static const char WEBHOOK_VORGABE[] = "http://n8n.example:5678/webhook/polaron";
static const int FEHLVERSUCHE = 6;             // danach "Verbindung verloren"
static const uint32_t PAUSE_MS = 5 * 60000UL;     // Dauer einer Pause in ms

static const uint8_t TASTER = D5, LED_PAUSE = D6;

ESP8266WebServer web(80);
String zuletzt[2];                             // letzter Vorgang je Ausgang
Ausgang ausgang1(1), ausgang2(2);
Werte werte1, werte2;
std::deque<Meldung> offen;
String webhook = WEBHOOK_VORGABE, letzteMeldung = "noch keine";
bool neuEingerichtet = false, habeDaten = false, wartet = false, pausiert = false;
int intervall = 60, fehlversuche = 0;          // Sekunden zwischen zwei Abfragen
uint32_t naechste = 0, pauseSeit = 0;
bool stoppWunsch[2] = {false, false};          // vom Knopf auf der Statusseite
int stoppVersuche[2] = {0, 0}, stoppLaeuft = 0;
uint32_t stoppUm = 0, stoppSeit = 0;
bool stoppPruefen = false;                     // nach einem Stopp erst neu lesen
bool fertigBestaetigt = false;                 // letzter Status zweimal gelesen
String stoppInfo;
uint8_t puffer[700];
size_t fuell = 0;
uint32_t letzterBlock = 0, letzteAbfrage = 0, antwortUm = 0, abfrageUm = 0, sendeUm = 0;

void merke(const Meldung &m) {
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
  digitalWrite(LED_PAUSE, stopp ? (jetzt / 100) % 2 : pausiert);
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
  if (ausgang1.pruefe(werte1, m)) merke(m);
  if (ausgang2.pruefe(werte2, m)) merke(m);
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

void melden() {
  if (offen.empty() || WiFi.status() != WL_CONNECTED || (int32_t)(millis() - sendeUm) < 0) return;
  WiFiClient client;
  HTTPClient http;
  http.setTimeout(4000);
  int code = -1;
  if (http.begin(client, webhook)) {
    http.addHeader("Content-Type", "application/json");
    code = http.POST(String(json(offen.front()).c_str()));
    http.end();
  }
  letzteMeldung = offen.front().titel.c_str();
  if (code >= 200 && code < 300) {
    letzteMeldung += " (zugestellt)";
    offen.pop_front();
  } else {
    letzteMeldung += " (n8n-Fehler " + String(code) + ", neuer Versuch folgt)";
    sendeUm = millis() + 10000;
  }
}

String html(String s) {
  s.replace("&", "&amp;");
  s.replace("<", "&lt;");
  s.replace("\"", "&quot;");
  s.replace("\n", "<br>");
  return s;
}

void inhalt() {
  auto block = [](int nr, const Werte &w) {
    std::string s = statusText(w.status);
    if (w.status == 6) s += ": " + fehlerText(w.code);
    String t = F("<h2>Ausgang ");
    t += String(nr);
    t += F("</h2><p><b>");
    t += html(s.c_str());
    t += F("</b><br>");
    if (w.status) {
      t += html(werteText(w).c_str());
      t += F("<br>");
      t += komma(w.mA, 2).c_str();
      t += F(" A");
    }
    t += F("</p>");
    if (zuletzt[nr - 1].length()) {
      t += F("<p><small>Zuletzt:<br>");
      t += html(zuletzt[nr - 1]);
      t += F("</small></p>");
    }
    if (w.status != 0) {
      t += F("<form method=post action=/stopp onsubmit=\"return confirm('Wirklich stoppen oder bestätigen?')\">"
             "<button name=a value=");
      t += String(nr);
      t += F(">Ausgang ");
      t += String(nr);
      t += w.status == 5 || w.status == 6 ? F(" best&auml;tigen</button></form>") : F(" stoppen</button></form>");
    }
    return t;
  };
  String s;
  s.reserve(3500);
  if (habeDaten) {
    s += block(1, werte1);
    s += block(2, werte2);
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
  s += F("<br>Ziel: ");
  s += html(webhook);
  s += F("<br>WLAN: ");
  s += String(WiFi.RSSI());
  s += F(" dBm<br>Firmware-Version " VERSION ", l&auml;uft seit ");
  s += String(millis() / 60000);
  s += F(" min, letzter Neustart: ");
  s += html(ESP.getResetReason());
  s += F(", frei: ");
  s += String(ESP.getFreeHeap());
  s += F(" Byte</p><form method=post action=/test>"
       "<button>Testnachricht senden</button></form><form method=post action=/neu>"
       "<button>WLAN und n8n-Adresse neu einrichten</button></form><!--ende-->");
  web.send(200, "text/html; charset=utf-8", s);
}

void zurueck() {
  web.sendHeader("Location", "/");
  web.send(303);
}

void testmeldung() {
  Meldung m;
  m.art = "test";
  m.titel = "Polaron: D1 Mini bereit (Version " VERSION ")";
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

  LittleFS.begin();
  if (File f = LittleFS.open("/webhook.txt", "r")) {
    webhook = f.readString();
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
  WiFiManagerParameter ziel("ziel", "Adresse des n8n-Webhooks", webhook.c_str(), 120);
  wm.setDebugOutput(false);
  wm.addParameter(&ziel);
  wm.setConnectTimeout(30);
  wm.setConfigPortalTimeout(300);
  wm.setSaveConfigCallback([] { neuEingerichtet = true; });
  if (!wm.autoConnect("Polaron-Setup", "polaron123")) ESP.restart();
  if (neuEingerichtet) {
    webhook = ziel.getValue();
    webhook.trim();
    if (File f = LittleFS.open("/webhook.txt", "w")) {
      f.print(webhook);
      f.close();
    }
    testmeldung();
  }
  WiFi.setAutoReconnect(true);
  MDNS.begin("polaron");
  configTime("CET-1CEST,M3.5.0,M10.5.0/3", "pool.ntp.org", "fritz.box");

  web.on("/", HTTP_GET, [] { web.send_P(200, "text/html; charset=utf-8", SEITE); });
  web.on("/inhalt", HTTP_GET, inhalt);
  web.on("/test", HTTP_POST, [] { testmeldung(); zurueck(); });
  web.on("/pause", HTTP_POST, [] {
    pause();
    zurueck();
  });
  web.on("/stopp", HTTP_POST, [] {
    int nr = web.arg("a").toInt();
    if (nr == 1 || nr == 2) wuenscheStopp(nr);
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
  web.begin();
  naechste = millis();
}

void loop() {
  taster();
  lader();
  web.handleClient();
  MDNS.update();
  if (!antwortUm && !abfrageUm && !wartet && !stoppUm && !stoppLaeuft) melden();
}
