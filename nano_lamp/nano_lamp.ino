// Ночник на таблетке: D9 через резистор, кнопка D2/GND
// Короткое - вкл/выкл (плавно)
// Удержание - плавная яркость: держишь идёт вверх, отпустил-нажал снова идёт вниз
// Двойное - смена режима: 0 обычный, 1 таймер30, 2 засыпание, 3 дыхание
// Память EEPROM + плавный старт + дыхание без полного погасания

#include <EEPROM.h>

int led = 9;
int button = 2;

int target = 160;          // целевая яркость
int current = 0;

bool on = false;
int mode = 0;              // 0 обычный, 1 таймер, 2 засыпание, 3 дыхание
unsigned long modeStart = 0;

int sleepMin[] = {5, 15, 30};
int sleepIdx = 0;

bool holding = false;
int holdDir = 1;
unsigned long holdRamp = 0;

#define EE_MAGIC 0xB3
#define EE_ADDR_MAGIC 0
#define EE_ADDR_TARGET 1
#define EE_ADDR_MODE   2
#define EE_ADDR_SLEEP  3
#define EE_ADDR_WASON  4

void saveAll() {
  EEPROM.write(EE_ADDR_MAGIC, EE_MAGIC);
  EEPROM.write(EE_ADDR_TARGET, target);
  EEPROM.write(EE_ADDR_MODE, mode);
  EEPROM.write(EE_ADDR_SLEEP, sleepIdx);
  EEPROM.write(EE_ADDR_WASON, on ? 1 : 0);
}

void loadAll() {
  if (EEPROM.read(EE_ADDR_MAGIC) != EE_MAGIC) return;
  target = constrain(EEPROM.read(EE_ADDR_TARGET), 5, 255);
  mode = constrain(EEPROM.read(EE_ADDR_MODE), 0, 3);
  sleepIdx = constrain(EEPROM.read(EE_ADDR_SLEEP), 0, 2);
  if (EEPROM.read(EE_ADDR_WASON)) {
    on = true;
    modeStart = millis();
    fadeTo(target);        // плавный старт
  }
}

void setup() {
  pinMode(led, OUTPUT);
  pinMode(button, INPUT_PULLUP);
  loadAll();
  if (!on) analogWrite(led, 0);
}

void loop() {
  buttonHandling();
  applyMode();
}

void applyMode() {
  if (mode == 3) {                     // дыхание, не гаснет до 0
    unsigned long t = millis() % 10000;
    float x = (float)t / 10000.0 * 6.2831;
    float amp = (sin(x) + 1.0) / 2.0;
    int minL = target * 20 / 100;
    if (minL < 5) minL = 5;
    analogWrite(led, minL + (int)((target - minL) * amp));
    return;
  }
  if (mode == 2) {                     // засыпание
    unsigned long dt = millis() - modeStart;
    if (dt >= sleepMin[sleepIdx] * 60000UL) {
      on = false; current = 0; analogWrite(led, 0); saveAll(); return;
    }
    float k = 1.0 - (float)dt / (sleepMin[sleepIdx] * 60000.0);
    analogWrite(led, (int)(target * k));
    return;
  }
  if (mode == 1) {                     // таймер 30 мин
    if (millis() - modeStart > 1800000UL) {
      on = false; current = 0; analogWrite(led, 0); saveAll(); return;
    }
  }
  if (!on) analogWrite(led, 0);
  else analogWrite(led, current);
}

void buttonHandling() {
  bool pressed = digitalRead(button) == LOW;
  static bool prev = false;
  static unsigned long downT = 0;
  static int shortClicks = 0;
  static unsigned long waitStart = 0;
  unsigned long now = millis();

  if (pressed) {
    if (!prev) {
      downT = now;
      holdRamp = now;
    } else if (now - downT > 600 && now - holdRamp >= 20) {
      // удержание: плавная яркость
      if (!on) { on = true; modeStart = millis(); }
      holdRamp = now;
      if (mode == 2) {
        // в засыпании удержание меняет длительность (однократно)
        if (now - downT >= 700 && now - downT <= 900) {
          sleepIdx = (sleepIdx + 1) % 3;
          blink(sleepMin[sleepIdx] / 5);
          saveAll();
        }
      } else {
        current += holdDir;
        if (current > 255) { current = 255; holdDir = -1; }
        if (current < 5)   { current = 5;   holdDir = 1;  }
        target = current;
        analogWrite(led, current);
      }
    }
  } else {
    if (prev) {
      unsigned long hold = now - downT;
      if (hold > 600) {                 // отпустили удержание
        if (mode != 2) saveAll();
        shortClicks = 0;
        waitStart = 0;
      } else if (hold > 20) {           // короткое нажатие
        shortClicks++;
        waitStart = now;
      }
    }
  }
  prev = pressed;

  if (shortClicks > 0 && now - waitStart >= 250) {
    if (shortClicks == 1) togglePower();
    else changeMode();
    shortClicks = 0;
  }
}

void togglePower() {
  on = !on;
  if (on) {
    modeStart = millis();
    if (current == 0) current = 5;
    fadeTo(target);
  } else {
    fadeTo(0);
  }
  saveAll();
}

void changeMode() {
  mode = (mode + 1) % 4;   // 4 режима
  modeStart = millis();
  if (mode == 3) target = 20;
  if (!on) on = true;
  if (mode == 2) blink(3);          // засыпание
  else if (mode == 1) blink(2);     // таймер 30
  else if (mode == 3) blink(1);     // дыхание
  fadeTo(target);
  saveAll();
}

void fadeTo(int newTarget) {
  if (newTarget > current) {
    while (current < newTarget) { current++; analogWrite(led, current); delay(3); }
  } else {
    while (current > newTarget) { current--; analogWrite(led, current); delay(3); }
  }
}

void blink(int n) {
  for (int i = 0; i < n; i++) {
    analogWrite(led, 255); delay(120);
    analogWrite(led, 0);    delay(120);
  }
}