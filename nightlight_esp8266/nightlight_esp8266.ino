// Ночник на NodeMCU v3 (ESP8266) — RGB-версия
// RGB-светодиод: R — D5 (GPIO14), G — D6 (GPIO12), B — D7 (GPIO13), общий катод на GND
// Если у модуля общий анод (общий плюс) — поменяй RGB_COMMON_ANODE на 1
// Кнопка — D2 (GPIO4) на GND (INPUT_PULLUP)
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

// ---------- Железо ----------
#define RGB_COMMON_ANODE 0            // 1 — если светодиод с общим плюсом
int PIN_R = 14;                       // D5 (можно менять через /pins)
int PIN_G = 12;                       // D6
int PIN_B = 13;                       // D7
const int PIN_BTN = 4;                // D2

// ---------- Состояние ----------
int  brightness = 160;                // 0..255
bool power      = true;
int  mode       = 0;                  // 0 обычный, 1 дыхание, 2 таймер, 3 свеча
int  rC = 255, gC = 170, bC = 80;     // выбранный цвет (тёплый жёлтый)

bool schedOn    = true;
int  onH  = 21, onM  = 0;
int  offH = 23, offM = 30;

unsigned long timerUntil = 0;
bool testMode    = false;             // проверка каналов через веб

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
  EEPROM.write(9, rC);
  EEPROM.write(10, gC);
  EEPROM.write(11, bC);
  EEPROM.commit();
}

void loadAll() {
  EEPROM.begin(EE_SIZE);
  if (EEPROM.read(0) != EE_MAGIC) { saveAll(); return; }
  brightness = constrain(EEPROM.read(1), 0, 255);
  mode       = constrain(EEPROM.read(2), 0, 4);
  power      = EEPROM.read(3) != 0;
  onH        = constrain(EEPROM.read(4), 0, 23);
  onM        = constrain(EEPROM.read(5), 0, 59);
  offH       = constrain(EEPROM.read(6), 0, 23);
  offM       = constrain(EEPROM.read(7), 0, 59);
  schedOn    = EEPROM.read(8) != 0;
  rC = EEPROM.read(9);
  gC = EEPROM.read(10);
  bC = EEPROM.read(11);
}

// ---------- Свет ----------
void writeRGB(int r, int g, int b) {
  r = constrain(r, 0, 255);
  g = constrain(g, 0, 255);
  b = constrain(b, 0, 255);
#if RGB_COMMON_ANODE
  analogWrite(PIN_R, 255 - r);
  analogWrite(PIN_G, 255 - g);
  analogWrite(PIN_B, 255 - b);
#else
  analogWrite(PIN_R, r);
  analogWrite(PIN_G, g);
  analogWrite(PIN_B, b);
#endif
}

void hueToRGB(int hue, int &r, int &g, int &b) {
  hue = ((hue % 360) + 360) % 360;
  float h = hue / 60.0;
  int   i = (int)h;
  float f = h - i;
  int   q = (int)(255 * (1 - f));
  int   t = (int)(255 * f);
  switch (i) {
    case 0:  r = 255; g = t;   b = 0;   break;
    case 1:  r = q;   g = 255; b = 0;   break;
    case 2:  r = 0;   g = 255; b = t;   break;
    case 3:  r = 0;   g = q;   b = 255; break;
    case 4:  r = t;   g = 0;   b = 255; break;
    default: r = 255; g = 0;   b = q;   break;
  }
}

void applyLight() {
  if (testMode) return;                   // сейчас идёт проверка каналов
  if (!power) { writeRGB(0, 0, 0); return; }

  int scale = brightness;

  if (mode == 1) {                        // дыхание
    float t = (millis() % 10000) / 10000.0 * 6.2831;
    scale = (int)(brightness * ((sin(t) + 1.0) / 2.0));
  } else if (mode == 2) {                 // таймер: гаснет за 30 минут
    if (timerUntil == 0) timerUntil = millis() + 1800000UL;
    long left = (long)timerUntil - (long)millis();
    if (left <= 0) { power = false; writeRGB(0, 0, 0); saveAll(); timerUntil = 0; return; }
    scale = (int)(brightness * (left / 1800000.0));
  } else if (mode == 3) {                 // свеча
    scale = constrain(brightness + random(-25, 26), 0, 255);
  }

  if (mode == 4) {                        // радуга: цвета идут по кругу
    int hue = (int)((millis() / 20) % 360);   // полный круг примерно за 7 секунд
    int r, g, b;
    hueToRGB(hue, r, g, b);
    writeRGB(r * scale / 255, g * scale / 255, b * scale / 255);
    return;
  }

  writeRGB(rC * scale / 255, gC * scale / 255, bC * scale / 255);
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
    else             { mode = (mode + 1) % 5; if (mode == 2) timerUntil = 0; }
    clicks = 0;
    saveAll();
  }
}

// ---------- Расписание ----------
void scheduleHandling() {
  static int lastMinute = -1;
  time_t now = time(nullptr);
  struct tm* t = localtime(&now);
  if (t->tm_year < 120) return;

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

String hex2(int v) {
  char b[3];
  snprintf(b, sizeof(b), "%02x", constrain(v, 0, 255));
  return String(b);
}

String colorHex() { return String("#") + hex2(rC) + hex2(gC) + hex2(bC); }

struct Preset { const char* name; const char* hex; };
static const Preset presets[] = {
  {"Тёплый",     "ffaa50"},
  {"Холодный",   "bfd8ff"},
  {"Белый",      "ffffff"},
  {"Красный",    "ff0000"},
  {"Оранжевый",  "ff6a00"},
  {"Янтарь",     "ffb300"},
  {"Жёлтый",     "ffee00"},
  {"Лайм",       "b6ff00"},
  {"Зелёный",    "00ff00"},
  {"Изумруд",    "00ff9d"},
  {"Бирюзовый",  "00e5ff"},
  {"Голубой",    "00a2ff"},
  {"Синий",      "0040ff"},
  {"Индиго",     "3d00ff"},
  {"Фиолетовый", "8a00ff"},
  {"Розовый",    "ff2d95"},
};

void handleRoot() {
  String h;
  h.reserve(3600);
  h += F("<!doctype html><html><head><meta charset=utf-8>");
  h += F("<meta name=viewport content='width=device-width,initial-scale=1'>");
  h += F("<title>Ночник</title><style>body{font-family:sans-serif;background:#111;color:#eee;margin:0;padding:18px;max-width:480px}");
  h += F("h1{font-size:20px;margin:0 0 14px}.card{background:#1e1e1e;border-radius:14px;padding:14px;margin-bottom:12px}");
  h += F("a.btn,button{display:inline-block;background:#2b6cb0;color:#fff;border:0;border-radius:10px;padding:10px 14px;margin:4px 4px 0 0;font-size:15px;text-decoration:none}");
  h += F("input[type=range]{width:100%}input[type=time]{background:#2a2a2a;color:#eee;border:1px solid #444;border-radius:8px;padding:6px}");
  h += F("input[type=color]{width:100%;height:46px;border:0;border-radius:10px;background:#2a2a2a}");
  h += F(".small{color:#999;font-size:13px}</style></head><body>");

  h += F("<h1>Ночник</h1><div class=card>");
  h += F("<div>Состояние: <b>");
  h += power ? "ВКЛ" : "ВЫКЛ";
  h += F("</b> · Яркость: <b>"); h += brightness; h += F("</b> · Время: <b>"); h += timeStr(); h += F("</b></div>");
  h += F("<p><a class=btn href='/power'>Вкл/Выкл</a>");
  h += F("<a class=btn href='/mode'>Сменить режим</a></p>");
  h += F("<div class=small>Режим: ");
  const char* names[] = {"обычный", "дыхание", "таймер 30 мин", "свеча", "радуга"};
  h += names[mode];
  h += F("</div></div>");

  h += F("<div class=card><div>Яркость</div><input type=range min=0 max=255 value=");
  h += brightness;
  h += F(" oninput=\"this.nextElementSibling.textContent=this.value\" onchange=\"location.href='/set?b='+this.value\">");
  h += F("<div class=small>");
  h += brightness;
  h += F("</div></div>");

  h += F("<div class=card><div>Цвет</div><form action='/color' method=get style='margin-top:8px'>");
  h += F("<input type=color name=c value='");
  h += colorHex();
  h += F("' style='margin-bottom:8px' onchange='this.form.submit()'><button type=submit>Применить цвет</button></form>");
  h += F("<p class=small style='margin:10px 0 4px'>Быстро:</p>");
  for (unsigned int i = 0; i < sizeof(presets) / sizeof(presets[0]); i++) {
    h += F("<a class=btn href='/color?c=");
    h += presets[i].hex;
    h += F("'>");
    h += presets[i].name;
    h += F("</a>");
  }
  h += F("<p class=small style='margin:8px 0 0'>цвет применяется сразу при выборе</p><div class=small>сейчас ");
  h += colorHex();
  h += F("</div></div>");

  h += F("<div class=card><form action='/sched' method=get>");
  h += F("<div>Расписание <span class=small>");
  h += schedOn ? "включено" : "выключено";
  h += F("</span></div>");
  h += F("<div>Включить в <input type=time name=on value='");
  h += (onH < 10 ? "0" : ""); h += onH; h += ':'; h += (onM < 10 ? "0" : ""); h += onM;
  h += F("'></div><div style='margin-top:8px'>Выключить в <input type=time name=off value='");
  h += (offH < 10 ? "0" : ""); h += offH; h += ':'; h += (offM < 10 ? "0" : ""); h += offM;
  h += F("'></div><input type=hidden name=en value=1>");
  h += F("<p><button type=submit>Сохранить расписание</button>");
  h += F("<a class=btn href='/sched?en=0'>Отключить</a></p></form></div>");

  h += F("<div class=small>IP: ");
  h += WiFi.localIP().toString();
  h += F("</div>");
  h += F("<div class=card><div>Проверка каналов <span class=small>пины R"); h += PIN_R;
  h += F(" G"); h += PIN_G; h += F(" B"); h += PIN_B; h += F("</span></div>");
  h += F("<p><a class=btn href='/test?ch=r'>Красный</a>");
  h += F("<a class=btn href='/test?ch=g'>Зелёный</a>");
  h += F("<a class=btn href='/test?ch=b'>Синий</a>");
  h += F("<a class=btn href='/test?ch=off'>Стоп</a></p>");
  h += F("<div class=small><a href='/pins?r=14&g=13&b=12' style='color:#8ab4f8'>Поменять G и B местами</a> · ");
  h += F("<a href='/pins?r=14&g=12&b=13' style='color:#8ab4f8'>Вернуть как было</a></div></div>");
  h += F("</body></html>");
  server.send(200, "text/html; charset=utf-8", h);
}

void handleSet() {
  if (server.hasArg("b")) brightness = constrain(server.arg("b").toInt(), 0, 255);
  saveAll();
  server.sendHeader("Location", "/");
  server.send(303, "text/plain", "");
}

void handleColor() {
  if (server.hasArg("c")) {
    String v = server.arg("c");
    v.replace("#", "");
    v.trim();
    if (v.length() >= 6) {
      long val = strtol(v.substring(0, 6).c_str(), nullptr, 16);
      rC = (val >> 16) & 0xFF;
      gC = (val >> 8) & 0xFF;
      bC = val & 0xFF;
    }
  }
  saveAll();
  server.sendHeader("Location", "/");
  server.send(303, "text/plain", "");
}

void handleTest() {
  String ch = server.arg("ch");
  if (ch == "r" || ch == "g" || ch == "b") {
    testMode = true;
    if (ch == "r")      writeRGB(255, 0, 0);
    else if (ch == "g") writeRGB(0, 255, 0);
    else                writeRGB(0, 0, 255);
  } else {
    testMode = false;
  }
  server.sendHeader("Location", "/");
  server.send(303, "text/plain", "");
}

void handlePins() {
  if (server.hasArg("r")) PIN_R = constrain(server.arg("r").toInt(), 0, 16);
  if (server.hasArg("g")) PIN_G = constrain(server.arg("g").toInt(), 0, 16);
  if (server.hasArg("b")) PIN_B = constrain(server.arg("b").toInt(), 0, 16);
  pinMode(PIN_R, OUTPUT);
  pinMode(PIN_G, OUTPUT);
  pinMode(PIN_B, OUTPUT);
  testMode = false;
  server.sendHeader("Location", "/");
  server.send(303, "text/plain", "");
}

void handleReboot() {
  server.send(200, "text/plain", "ok");
  delay(200);
  ESP.restart();
}

void handlePower() {
  power = !power;
  timerUntil = 0;
  saveAll();
  server.sendHeader("Location", "/");
  server.send(303, "text/plain", "");
}

void handleMode() {
  mode = (mode + 1) % 5;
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
      String v = server.arg("on");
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
  pinMode(PIN_R, OUTPUT);
  pinMode(PIN_G, OUTPUT);
  pinMode(PIN_B, OUTPUT);
  analogWriteRange(255);
  analogWriteFreq(1000);
  writeRGB(0, 0, 0);

  loadAll();

  WiFi.mode(WIFI_STA);
  WiFi.hostname("nightlight");
  WiFi.begin(WIFI_SSID, WIFI_PASS);

  configTime(3 * 3600, 0, "pool.ntp.org", "time.google.com");

  server.on("/", handleRoot);
  server.on("/set", handleSet);
  server.on("/color", handleColor);
  server.on("/test", handleTest);
  server.on("/pins", handlePins);
  server.on("/reboot", handleReboot);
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
}
