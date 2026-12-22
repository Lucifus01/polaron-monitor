// Graupner Polaron EX -> n8n, mit einem D1 Mini (ESP8266) an der Modulbuchse
//
// Anschluss:  WLAN-Modul RX -> D7,  TX -> D4,  GND -> G,  +5V -> 5V
//             Am WLAN-Modul bleibt RST mit GND verbunden.
// Der Lader wird nur gelesen, nie gesteuert.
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
#include "polaron.h"

static const char WEBHOOK_VORGABE[] = "http://n8n.example:5678/webhook/polaron";
static const int FEHLVERSUCHE = 6;             // danach "Verbindung verloren"
static const uint32_t PAUSE_MS = 5 * 60000UL;     // Dauer einer Pause in ms

ESP8266WebServer web(80);
Ausgang ausgang1(1), ausgang2(2);
Werte werte1, werte2;
std::deque<Meldung> offen;
String webhook = WEBHOOK_VORGABE, letzteMeldung = "noch keine";
bool neuEingerichtet = false, habeDaten = false, wartet = false, pausiert = false;
int intervall = 60, fehlversuche = 0;          // Sekunden zwischen zwei Abfragen beim Laden
uint32_t naechste = 0, pauseSeit = 0;
uint8_t puffer[700];
size_t fuell = 0;
uint32_t letzterBlock = 0, letzteAbfrage = 0, antwortUm = 0, abfrageUm = 0, sendeUm = 0;

void merke(const Meldung &m) {
  if (offen.size() < 10) offen.push_back(m);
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
  auto laeuft = [](const Werte &w) { return w.status != 0 && w.status != 5 && w.status != 6; };
  // Neuen Status gleich noch einmal pruefen, im Leerlauf dreimal so selten fragen
  uint32_t s = neu ? 0 : (laeuft(werte1) || laeuft(werte2)) ? intervall : 3 * intervall;
  naechste = millis() + s * 1000;
  Meldung m;
  if (ausgang1.pruefe(werte1, m)) merke(m);
  if (ausgang2.pruefe(werte2, m)) merke(m);
}

// Ist die naechste Abfrage dran?
bool faellig() {
  if (pausiert && millis() - pauseSeit > PAUSE_MS) weiter();
  return !pausiert && !wartet && (int32_t)(millis() - naechste) >= 0;
}

void lader() {
  while (Serial.available()) {
    if (fuell == sizeof puffer) fuell = 0;
    puffer[fuell++] = Serial.read();
    const size_t f = sizeof FRAGE - 1;
    if (fuell >= f && !memcmp(puffer + fuell - f, FRAGE, f)) {
      fuell = 0;
      antwortUm = millis() + 20;         // dem Lader Zeit zum Umschalten lassen
      if (faellig()) abfrageUm = millis() + 330;
    } else if (fuell >= 2 && puffer[fuell - 1] == 0x06 && puffer[fuell - 2] == 0x0D) {
      if (const uint8_t *n = findeBlock(puffer, fuell)) {
        verarbeite(n);
        fuell = 0;
      }
    }
  }
  uint32_t jetzt = millis();
  if (antwortUm && (int32_t)(jetzt - antwortUm) >= 0) {
    antwortUm = 0;
    sende((const uint8_t *)ANTWORT, sizeof ANTWORT - 1);
  }
  if (!antwortUm && ((abfrageUm && (int32_t)(jetzt - abfrageUm) >= 0) ||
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

void seite() {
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
    return t;
  };
  String s = F("<!DOCTYPE html><html lang=de><meta charset=utf-8><meta http-equiv=refresh content=5>"
               "<meta name=viewport content='width=device-width'><title>Polaron</title>"
               "<style>body{font:17px sans-serif;max-width:32em;margin:2em auto;padding:0 1em}"
               "button{font:inherit;padding:.5em 1em;margin:.3em 0}</style><h1>Polaron</h1>");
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
  s += F("<form method=post action=/takt>Abfrage beim Laden alle ");
  for (int t : {30, 60, 120, 300}) {
    s += F("<button name=s value=");
    s += String(t);
    s += t == intervall ? F(" disabled>") : F(">");
    s += String(t);
    s += F(" s</button> ");
  }
  s += F("</form>");
  s += F("<hr><p>Letzte Meldung: ");
  s += html(letzteMeldung);
  s += F("<br>Ziel: ");
  s += html(webhook);
  s += F("<br>WLAN: ");
  s += String(WiFi.RSSI());
  s += F(" dBm</p><form method=post action=/test>"
       "<button>Testnachricht senden</button></form><form method=post action=/neu>"
       "<button>WLAN und n8n-Adresse neu einrichten</button></form>");
  web.send(200, "text/html", s);
}

void zurueck() {
  web.sendHeader("Location", "/");
  web.send(303);
}

void testmeldung() {
  Meldung m;
  m.art = "test";
  m.titel = "Polaron: D1 Mini bereit";
  m.text = std::string("Statusseite: http://") + WiFi.localIP().toString().c_str();
  merke(m);
}

void setup() {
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

  web.on("/", HTTP_GET, seite);
  web.on("/test", HTTP_POST, [] { testmeldung(); zurueck(); });
  web.on("/pause", HTTP_POST, [] {
    pausiert = true;
    pauseSeit = millis();
    abfrageUm = 0;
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
  lader();
  web.handleClient();
  MDNS.update();
  if (!antwortUm && !abfrageUm && !wartet) melden();
}
