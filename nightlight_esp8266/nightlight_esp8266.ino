// Ночник на NodeMCU v3 (ESP8266)
// D1 (GPIO5) — светодиод через резистор 220 Ом
// D2 (GPIO4) — кнопка на GND (INPUT_PULLUP)
// Wi-Fi: сеть и пароль — в secret.h (образец: secret.example.h)
// Веб-страница: http://nightlight.local
// OTA: Arduino IDE -> порт "nightlight"

#include <ESP8266WiFi.h>
#include <ESP8266WebServer.h>
#include <ESP8266mDNS.h>
#include <ArduinoOTA.h>
#include <EEPROM.h>
#include <time.h>
#include "secret.h"          // WIFI_SSID / WIFI_PASS (см. secret.example.h)

ESP8266WebServer server(80);

const int PIN_LED = 5;    // D1
const int PIN_BTN = 4;    // D2

// ---------- Состояние ----------
int  brightness = 160;    // 0..255
bool power      = true;
int  mode       = 0;      // 0 обычный, 1 дыхание, 2 таймер, 3 свеча

bool schedOn    = true;
int  onH  = 21, onM  = 0;
int  offH = 23, offM = 30;

unsigned long timerUntil = 0;     // для режима «таймер»
unsigned long modeStart  = 0;
int lastAppliedPwm = -1;

// ---------- EEPROM ----------
#define EE_MAGIC 0xA7
#define EE_SIZE  16

void saveAll() {
  EEPROM.write(0, EE_MAGIC);
  EEPROM.write(1, brightness);
  EEPROM.write(2, mode);
  EEPROM.write(3, power ? 1 : 0);
  EEPROM.write(4, onH);
  EEPROM.write(5, onM);
  EEPROM.write(6, offH);
  EEPROM.write(7, offM);
  EEPROM.write(8, schedOn ? 1 : 0);
  EEPROM.commit();
}

void loadAll() {
  EEPROM.begin(EE_SIZE);
  if (EEPROM.read(0) != EE_MAGIC) { saveAll(); return; }
  brightness = constrain(EEPROM.read(1), 0, 255);
  mode       = constrain(EEPROM.read(2), 0, 3);
  power      = EEPROM.read(3) != 0;
  onH        = constrain(EEPROM.read(4), 0, 23);
  onM        = constrain(EEPROM.read(5), 0, 59);
  offH       = constrain(EEPROM.read(6), 0, 23);
  offM       = constrain(EEPROM.read(7), 0, 59);
  schedOn    = EEPROM.read(8) != 0;
}

// ---------- Свет ----------
void setPwm(int v) {
  v = constrain(v, 0, 255);
  if (v == lastAppliedPwm) return;
  lastAppliedPwm = v;
  analogWrite(PIN_LED, v);
}

void applyLight() {
  if (!power) { setPwm(0); return; }

  if (mode == 1) {                        // дыхание
    float t = (millis() % 10000) / 10000.0 * 6.2831;
    float a = (sin(t) + 1.0) / 2.0;
    int lo = brightness * 20 / 100;
    setPwm(lo + (int)((brightness - lo) * a));
    return;
  }
  if (mode == 2) {                        // таймер: гаснет за 30 минут
    if (timerUntil == 0) timerUntil = millis() + 1800000UL;
    long left = (long)timerUntil - (long)millis();
    if (left <= 0) { power = false; setPwm(0); saveAll(); timerUntil = 0; return; }
    setPwm((int)(brightness * (left / 1800000.0)));
    return;
  }
  if (mode == 3) {                        // свеча
    int flick = random(-18, 19);
    setPwm(constrain(brightness + flick, 5, 255));
    return;
  }
  setPwm(brightness);                     // обычный
}

// ---------- Кнопка ----------
void buttonHandling() {
  static bool prev = false;
  static unsigned long downT = 0, lastRamp = 0, waitStart = 0;
  static int clicks = 0;
  static bool longDone = false;

  bool pressed = digitalRead(PIN_BTN) == LOW;
  unsigned long now = millis();

  if (pressed && !prev) { downT = now; lastRamp = now; longDone = false; }

  if (pressed && now - downT > 600) {
    if (!longDone) { longDone = true; power = true; }
    if (now - lastRamp > 40) {            // плавная яркость
      lastRamp = now;
      brightness += 4;
      if (brightness > 255) brightness = 5;
      saveAll();
    }
  }

  if (!pressed && prev) {
    unsigned long hold = now - downT;
    if (hold <= 600 && hold > 20 && !longDone) { clicks++; waitStart = now; }
  }

  prev = pressed;

  if (clicks > 0 && now - waitStart > 300) {
    if (clicks == 1) { power = !power; timerUntil = 0; }
    else             { mode = (mode + 1) % 4; modeStart = millis(); if (mode == 2) timerUntil = 0; }
    clicks = 0;
    saveAll();
  }
}

// ---------- Расписание ----------
void scheduleHandling() {
  static int lastMinute = -1;
  time_t now = time(nullptr);
  struct tm* t = localtime(&now);
  if (t->tm_year < 120) return;           // время ещё не синхронизировалось

  int curMin = t->tm_hour * 60 + t->tm_min;
  if (curMin == lastMinute) return;
  lastMinute = curMin;

  if (!schedOn) return;
  if (curMin == onH * 60 + onM)  { power = true;  timerUntil = 0; saveAll(); }
  if (curMin == offH * 60 + offM) { power = false; saveAll(); }
}

// ---------- Веб ----------
String timeStr() {
  time_t now = time(nullptr);
  struct tm* t = localtime(&now);
  if (t->tm_year < 120) return "--:--";
  char b[6];
  snprintf(b, sizeof(b), "%02d:%02d", t->tm_hour, t->tm_min);
  return String(b);
}

void handleRoot() {
  String h;
  h.reserve(2200);
  h += F("<!doctype html><html><head><meta charset=utf-8>");
  h += F("<meta name=viewport content='width=device-width,initial-scale=1'>");
  h += F("<title>Ночник</title><style>body{font-family:sans-serif;background:#111;color:#eee;margin:0;padding:18px;max-width:480px}");
  h += F("h1{font-size:20px;margin:0 0 14px}.card{background:#1e1e1e;border-radius:14px;padding:14px;margin-bottom:12px}");
  h += F("a.btn,button{display:inline-block;background:#2b6cb0;color:#fff;border:0;border-radius:10px;padding:10px 14px;margin:4px 4px 0 0;font-size:15px;text-decoration:none}");
  h += F("input[type=range]{width:100%}input[type=time]{background:#2a2a2a;color:#eee;border:1px solid #444;border-radius:8px;padding:6px}");
  h += F(".small{color:#999;font-size:13px}</style></head><body>");

  h += F("<h1>Ночник</h1><div class=card>");
  h += F("<div>Состояние: <b>");
  h += power ? "ВКЛ" : "ВЫКЛ";
  h += F("</b> · Яркость: <b>"); h += brightness; h += F("</b> · Время: <b>"); h += timeStr(); h += F("</b></div>");
  h += F("<p><a class=btn href='/power'>Вкл/Выкл</a>");
  h += F("<a class=btn href='/mode'>Сменить режим</a></p>");
  h += F("<div class=small>Режим: ");
  const char* names[] = {"обычный", "дыхание", "таймер 30 мин", "свеча"};
  h += names[mode];
  h += F("</div></div>");

  h += F("<div class=card><form action='/set' method=get>");
  h += F("<div>Яркость</div><input type=range name=b min=0 max=255 value=");
  h += brightness;
  h += F(" onchange=\"location.href='/set?b='+this.value\"></form></div>");

  h += F("<div class=card><form action='/sched' method=get>");
  h += F("<div>Расписание <span class=small>");
  h += schedOn ? "включено" : "выключено";
  h += F("</span></div>");
  h += F("<div>Включить в <input type=time name=on value='");
  h += (onH < 10 ? "0" : ""); h += onH; h += ':'; h += (onM < 10 ? "0" : ""); h += onM;
  h += F("'></div><div style='margin-top:8px'>Выключить в <input type=time name=off value='");
  h += (offH < 10 ? "0" : ""); h += offH; h += ':'; h += (offM < 10 ? "0" : ""); h += offM;
  h += F("'></div><input type=hidden name=en value=1>");
  h += F("<p><button type=submit>Сохранить</button>");
  h += F("<a class=btn href='/sched?en=0'>Отключить</a></p></form></div>");

  h += F("<div class=small>IP: ");
  h += WiFi.localIP().toString();
  h += F("</div></body></html>");
  server.send(200, "text/html; charset=utf-8", h);
}

void handleSet() {
  if (server.hasArg("b")) brightness = constrain(server.arg("b").toInt(), 0, 255);
  saveAll();
  server.sendHeader("Location", "/");
  server.send(303, "text/plain", "");
}

void handlePower() {
  power = !power;
  timerUntil = 0;
  saveAll();
  server.sendHeader("Location", "/");
  server.send(303, "text/plain", "");
}

void handleMode() {
  mode = (mode + 1) % 4;
  modeStart = millis();
  if (mode == 2) timerUntil = 0;
  saveAll();
  server.sendHeader("Location", "/");
  server.send(303, "text/plain", "");
}

void handleSched() {
  if (server.hasArg("en") && server.arg("en") == "0") {
    schedOn = false;
  } else {
    schedOn = true;
    if (server.hasArg("on")) {
      String v = server.arg("on");     // "HH:MM"
      int c = v.indexOf(':');
      if (c > 0) { onH = constrain(v.substring(0, c).toInt(), 0, 23);
                   onM = constrain(v.substring(c + 1).toInt(), 0, 59); }
    }
    if (server.hasArg("off")) {
      String v = server.arg("off");
      int c = v.indexOf(':');
      if (c > 0) { offH = constrain(v.substring(0, c).toInt(), 0, 23);
                   offM = constrain(v.substring(c + 1).toInt(), 0, 59); }
    }
  }
  saveAll();
  server.sendHeader("Location", "/");
  server.send(303, "text/plain", "");
}

// ---------- setup ----------
void setup() {
  pinMode(PIN_BTN, INPUT_PULLUP);
  pinMode(PIN_LED, OUTPUT);
  analogWriteRange(255);
  analogWriteFreq(1000);
  analogWrite(PIN_LED, 0);

  loadAll();

  WiFi.mode(WIFI_STA);
  WiFi.hostname("nightlight");
  WiFi.begin(WIFI_SSID, WIFI_PASS);

  configTime(3 * 3600, 0, "pool.ntp.org", "time.google.com");

  server.on("/", handleRoot);
  server.on("/set", handleSet);
  server.on("/power", handlePower);
  server.on("/mode", handleMode);
  server.on("/sched", handleSched);
  server.begin();

  ArduinoOTA.setHostname("nightlight");
  ArduinoOTA.begin();

  MDNS.begin("nightlight");
  MDNS.addService("http", "tcp", 80);
}

void loop() {
  ArduinoOTA.handle();
  server.handleClient();
  MDNS.update();
  buttonHandling();
  scheduleHandling();
  applyLight();

  static unsigned long lastCandle = 0;
  if (mode == 3 && millis() - lastCandle > 60) lastCandle = millis();
}
