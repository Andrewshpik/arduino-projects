// Микрофон (цифровой выход) + OLED: глаза, брови, рот.
// Хлопки: 1 — удивление, 2 — машет рукой, 3+ — хмурится (демо «не понял»).

#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

#define OLED_SDA 21
#define OLED_SCL 22
#define SCREEN_W 128
#define SCREEN_H 64
Adafruit_SSD1306 display(SCREEN_W, SCREEN_H, &Wire, -1);

// Модуль с компаратором: в тишине ~4095, при звуке ~0.
const int micPin = 34;
const int SOUND_ON  = 1500;
const int SOUND_OFF = 3000;

// Выражения лица
enum Face { FACE_NORMAL, FACE_LISTENING, FACE_CONFUSED, FACE_HAPPY };

Face face = FACE_NORMAL;
unsigned long faceUntil = 0;   // когда вернуться к обычному лицу (0 = не возвращать)

bool waveActive = false;
unsigned long waveEnd = 0;

String banner = "";
unsigned long bannerUntil = 0;

void setFace(Face f, unsigned long durationMs) {
  face = f;
  faceUntil = durationMs ? millis() + durationMs : 0;
}

// Вызывать, когда робот не понял команду (для будущего распознавания речи)
void commandNotUnderstood() {
  setFace(FACE_CONFUSED, 2500);
  banner = "Huh?";
  bannerUntil = millis() + 2500;
}

void areYouHappy() {
  setFace(FACE_HAPPY, 1500);
}

void waveHand() {
  waveActive = true;
  waveEnd = millis() + 2500;
}

void setup() {
  Wire.begin(OLED_SDA, OLED_SCL);
  display.begin(SSD1306_SWITCHCAPVCC, 0x3C);
  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);
  display.setCursor(0, 0);
  display.println("Clap robot");
  display.display();
  delay(400);
}

void loop() {
  clapHandling();
  drawFace();
}

// ---------------- Хлопки ----------------

bool soundStarted() {
  static bool active = false;
  int v = analogRead(micPin);
  if (!active && v < SOUND_ON) { active = true; return true; }
  if (active && v > SOUND_OFF) active = false;
  return false;
}

void reactToClaps(int n) {
  if (n == 1) {
    areYouHappy();
    banner = "1 clap";
    bannerUntil = millis() + 1500;
  } else if (n == 2) {
    waveHand();
    areYouHappy();
    banner = "2 claps";
    bannerUntil = millis() + 1500;
  } else {
    commandNotUnderstood();          // демо: «не понял»
  }
}

void clapHandling() {
  static int clapCount = 0;
  static unsigned long firstClap = 0;
  unsigned long now = millis();

  if (soundStarted()) {
    delay(30);
    if (clapCount == 0) firstClap = now;
    clapCount++;
  }

  if (clapCount > 0 && now - firstClap > 1200) {
    reactToClaps(clapCount);
    clapCount = 0;
  }
}

// ---------------- Рисование лица ----------------

// Дуга рта: up=true — улыбка, up=false — хмурый рот
void drawMouthArc(int cx, int cy, int w, int h, bool smile) {
  for (int x = -w; x <= w; x++) {
    float k = (float)(x * x) / (float)(w * w);
    int dy = (int)(h * k);
    int y = smile ? (cy + h - dy) : (cy + dy);
    display.drawPixel(cx + x, y, SSD1306_WHITE);
    if (h > 2) display.drawPixel(cx + x, y + 1, SSD1306_WHITE);
  }
}

void drawOpenMouth(int cx, int cy, int w, int h) {
  display.fillRoundRect(cx - w, cy - h, w * 2, h * 2, h, SSD1306_WHITE);
}

void drawBrows(int cx1, int cx2, int y, Face f) {
  int half = 10;
  if (f == FACE_CONFUSED) {
    // внутренние концы опущены — недовольное лицо
    display.drawLine(cx1 - half, y - 4, cx1 + half, y + 4, SSD1306_WHITE);
    display.drawLine(cx2 - half, y + 4, cx2 + half, y - 4, SSD1306_WHITE);
  } else if (f == FACE_LISTENING) {
    // приподняты
    display.drawLine(cx1 - half, y - 6, cx1 + half, y - 6, SSD1306_WHITE);
    display.drawLine(cx2 - half, y - 6, cx2 + half, y - 6, SSD1306_WHITE);
  } else if (f == FACE_HAPPY) {
    display.drawLine(cx1 - half, y - 2, cx1 + half, y - 5, SSD1306_WHITE);
    display.drawLine(cx2 - half, y - 5, cx2 + half, y - 2, SSD1306_WHITE);
  } else {
    display.drawLine(cx1 - half, y, cx1 + half, y, SSD1306_WHITE);
    display.drawLine(cx2 - half, y, cx2 + half, y, SSD1306_WHITE);
  }
}

void drawFace() {
  static unsigned long lastRefresh = 0;
  if (millis() - lastRefresh < 50) return;
  lastRefresh = millis();

  int sound = analogRead(micPin);
  bool loud = (sound < SOUND_ON);

  if (faceUntil && millis() > faceUntil) {
    face = FACE_NORMAL;
    faceUntil = 0;
  }

  Face shown = face;
  if (shown == FACE_NORMAL && loud) shown = FACE_LISTENING;

  // моргание и «удивлённое» расширение глаз
  static unsigned long reactUntil = 0;
  static int expanded = 3;
  if (loud && millis() >= reactUntil) {
    reactUntil = millis() + 400;
    expanded = 9;
  }
  if (millis() >= reactUntil && expanded > 3) {
    expanded -= 2;
    if (expanded < 3) expanded = 3;
  }

  display.clearDisplay();

  const int eyeY = 32;
  const int eyeR = 11;
  const int eyeDX = 24;
  const int cx1 = SCREEN_W / 2 - eyeDX;
  const int cx2 = SCREEN_W / 2 + eyeDX;

  drawBrows(cx1, cx2, 10, shown);

  bool blink = (millis() / 200) % 20 == 0 || loud;
  if (shown == FACE_CONFUSED) blink = false;   // хмурится — глаза открыты

  if (!blink) {
    display.fillCircle(cx1, eyeY, eyeR, SSD1306_WHITE);
    display.fillCircle(cx2, eyeY, eyeR, SSD1306_WHITE);
    display.fillCircle(cx1, eyeY, expanded, SSD1306_BLACK);
    display.fillCircle(cx2, eyeY, expanded, SSD1306_BLACK);
  } else {
    display.drawLine(cx1 - 8, eyeY, cx1 + 8, eyeY, SSD1306_WHITE);
    display.drawLine(cx2 - 8, eyeY, cx2 + 8, eyeY, SSD1306_WHITE);
  }

  // рот
  int mouthY = 50;
  if (shown == FACE_LISTENING) {
    drawOpenMouth(SCREEN_W / 2, mouthY + 2, 7, 4);
  } else if (shown == FACE_CONFUSED) {
    drawMouthArc(SCREEN_W / 2, mouthY + 1, 14, 5, false);   // уголки вниз
  } else if (shown == FACE_HAPPY) {
    drawMouthArc(SCREEN_W / 2, mouthY - 3, 14, 5, true);    // улыбка
  } else {
    drawMouthArc(SCREEN_W / 2, mouthY - 1, 10, 3, true);    // лёгкая улыбка
  }

  // машущая рука
  if (waveActive) {
    if (millis() >= waveEnd) {
      waveActive = false;
    } else {
      int wx = SCREEN_W - 14;
      int wy = 44;
      int handOffset = (millis() / 120) % 3;
      display.drawLine(wx - 4, wy, wx + 4, wy, SSD1306_WHITE);
      display.fillCircle(wx + handOffset - 1, wy - 6, 3, SSD1306_WHITE);
    }
  }

  // верхняя плашка
  display.setCursor(0, 0);
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);
  if (banner.length() > 0 && millis() < bannerUntil) {
    display.print(banner);
  } else if (loud) {
    display.print("<< LISTENING >>");
  }

  display.display();
}
