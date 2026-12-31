// Claude charm: a pocket-sized Clawd on a Waveshare ESP32-C6-Touch-LCD-1.47.
#include <Arduino.h>
#include <driver/gpio.h>
#include <esp_mac.h>
#include <esp_sleep.h>
#include "board.h"
#include "buddy.h"
#include "claude.h"
#include "link.h"
#include "motion.h"
#include "ui.h"

static constexpr uint32_t DIM_MS = 45000;       // nothing happening: dim
static constexpr uint32_t OFF_MS = 100000;      // on battery: screen off
static constexpr uint32_t DEEP_MS = 10 * 60000; // on battery, no Claude around: deep sleep until moved
static constexpr uint32_t PROMPT_MS = 3 * 60000; // an unanswered question keeps the screen on this long

static Buddy buddy;
static Ui ui;
static Claude claude;
static Motion motion;
static Touch touch;
static Battery batt;
static char bleName[16];

static uint32_t lastEvent = 0;  // last time something interesting happened
static uint32_t promptAt = 0;
static bool screenOn = true, upside = false;
static bool pocket = false;     // BOOT pressed: stay dark until it is pressed again
static float light = 0;
static uint32_t frames = 0, fpsAt = 0, renderUs = 0, flushUs = 0;
static float fps = 0;

static void screen(bool on) {
  if (on == screenOn) return;
  screenOn = on;
  if (!on) backlight(light = 0);
  displaySleep(!on);
  motionSlow(!on);
  setCpuFrequencyMhz(on ? 160 : 80);
}

// There is no power switch, so deep sleep is "off". wakeOnMotion=false needs the RST button.
static void powerDown(bool wakeOnMotion, uint32_t timerSecs = 0) {
  backlight(0);
  displaySleep(true);
  if (wakeOnMotion) motionArmWake();
  else motionPowerDown();
  while (digitalRead(pin::BOOT) == LOW) delay(10);
  digitalWrite(pin::TP_RST, LOW);  // holding touch in reset is its lowest-power state
  pinMode(pin::LCD_RST, OUTPUT);
  digitalWrite(pin::LCD_RST, HIGH);
  gpio_hold_en((gpio_num_t)pin::TP_RST);
  gpio_hold_en((gpio_num_t)pin::LCD_RST);
  if (wakeOnMotion) {
    pinMode(pin::IMU_INT1, INPUT);
    esp_sleep_enable_ext1_wakeup_io(1ULL << pin::IMU_INT1, ESP_EXT1_WAKEUP_ANY_HIGH);
  }
  if (timerSecs) esp_sleep_enable_timer_wakeup(timerSecs * 1000000ULL);
  Serial.println("[power] deep sleep");
  Serial.flush();
  delay(20);
  esp_deep_sleep_start();
}

static void send(const std::string &s) {
  if (s.empty()) return;
  linkSend(s);
  if (batt.usb) Serial.println(s.c_str());
}

static void onLine(const std::string &line) {
  const std::string oldPrompt = claude.promptId;
  const int oldRun = claude.running;
  const uint16_t oldDone = claude.finished;
  const bool wasLive = claude.live;
  send(claude.handle(line));
  if (line.find("\"unpair\"") != std::string::npos) {
    delay(100);
    linkForget();
  }
  if (claude.live && !wasLive) buddy.wave(), lastEvent = millis();
  if (claude.finished != oldDone) buddy.celebrate(), lastEvent = millis();
  if (claude.promptId != oldPrompt) promptAt = millis();
  if (claude.promptId != oldPrompt || (claude.running > 0) != (oldRun > 0)) lastEvent = millis();
}

// ---------------------------------------------------------------- USB bench commands
// JSON lines are handled exactly like Bluetooth ones; '!' lines are for testing.
static void sendShot() {
  Serial.setTxTimeoutMs(500);
  Serial.printf("SHOT %d %d\n", W, H);
  const uint8_t *p = (const uint8_t *)cv->getFramebuffer();
  for (size_t left = W * H * 2; left;) {
    const size_t n = Serial.write(p, min<size_t>(left, 1024));
    if (!n) break;
    p += n, left -= n;
  }
  Serial.println("\nEND");
  Serial.setTxTimeoutMs(5);
}

static const char *wokeBy() {
  switch (esp_sleep_get_wakeup_cause()) {
    case ESP_SLEEP_WAKEUP_EXT1: return "motion";
    case ESP_SLEEP_WAKEUP_TIMER: return "timer";
    default: return "reset";
  }
}

static uint32_t testKey = 0, testKeyUntil = 0;

static void onCommand(const char *s) {
  float a[3], w[3] = {0, 0, 0};
  int x, y, ms;
  if (!strcmp(s, "!shot")) sendShot();
  else if (!strcmp(s, "!info")) {
    Serial.printf("fps %.1f render %luus flush %luus heap %lu min %lu\n", fps, (unsigned long)renderUs,
                  (unsigned long)flushUs, (unsigned long)ESP.getFreeHeap(), (unsigned long)ESP.getMinFreeHeap());
    Serial.printf("batt %dmV %d%% usb %d  ble '%s' conn %d sec %d  screen %d upside %d  woke by %s\n", batt.mv, batt.pct, batt.usb,
                  bleName, linkConnected(), linkSecure(), screenOn, upside, wokeBy());
    Serial.printf("clawd x %.0f y %.0f angle %.0f dizzy %d scared %d\n", buddy.x(), buddy.y(),
                  buddy.angle() * RAD_TO_DEG, buddy.dizzy(), buddy.scared());
    motionDiag(Serial);
    linkDiag(Serial);
  } else if (sscanf(s, "!tilt %f %f %f %d", &a[0], &a[1], &a[2], &ms) == 4) {
    for (float &v : a) v = -v;  // given as the direction of "down"
    motionInject(a, w, ms);
  } else if (sscanf(s, "!spin %f %d", &w[2], &ms) == 2) {
    a[0] = 0, a[1] = 0, a[2] = -1;
    motionInject(a, w, ms);
  } else if (sscanf(s, "!touch %d %d %d", &x, &y, &ms) == 3) touchInject(x, y, ms);
  else if (!strcmp(s, "!key")) testKey = 482913, testKeyUntil = millis() + 4000;
  else if (sscanf(s, "!sleep %d", &ms) == 1) powerDown(true, ms);  // also wakes after that many seconds
  else Serial.println("?");
}

static void pumpSerial() {
  static std::string acc;
  while (Serial.available()) {
    const char c = Serial.read();
    if (c != '\n') {
      if (c != '\r' && acc.size() < 5000) acc += c;
      continue;
    }
    if (acc[0] == '{') onLine(acc);
    else if (acc[0] == '!') onCommand(acc.c_str());
    acc.clear();
  }
}

// ---------------------------------------------------------------- main

void setup() {
  gpio_hold_dis((gpio_num_t)pin::TP_RST);
  gpio_hold_dis((gpio_num_t)pin::LCD_RST);
  Serial.setTxTimeoutMs(5);
  Serial.setRxBufferSize(6000);  // whole JSON lines
  Serial.begin(115200);
  pinMode(pin::BOOT, INPUT_PULLUP);

  uint8_t mac[6];
  esp_read_mac(mac, ESP_MAC_BT);
  snprintf(bleName, sizeof bleName, "Claude-%02X%02X", mac[4], mac[5]);

  displayBegin();
  const bool imu = motionBegin();
  claude.begin(bleName);
  linkBegin(bleName);
  batt = batteryRead();
  buddy.begin();
  lastEvent = fpsAt = millis();
  Serial.printf("[charm] %s up, imu %s, heap %lu\n", bleName, imu ? "ok" : "MISSING", (unsigned long)ESP.getFreeHeap());
}

static void bootButton(uint32_t now) {
  static uint32_t downAt = 0;
  const bool down = digitalRead(pin::BOOT) == LOW;
  if (down && !downAt) downAt = now;
  if (down && now - downAt > 2000) {
    screen(true);
    backlight(0.7f);
    cv->fillScreen(col::BG);
    ui.message("Bye!", "RST wakes me up");
    cv->flush();
    delay(1200);
    powerDown(false);
  }
  if (!down && downAt) {
    if (now - downAt > 30) {
      pocket = screenOn;
      lastEvent = now;
    }
    downAt = 0;
  }
}

void loop() {
  static uint32_t prev = millis(), battAt = 0, upsideAt = 0;
  static bool wasLinked = false;
  static uint32_t seenMove = 0;
  const uint32_t start = millis();
  const float dt = constrain((start - prev) / 1000.0f, 0.005f, 0.08f);
  prev = start;

  pumpSerial();
  std::string line;
  while (linkReadLine(line)) onLine(line);
  linkTick();
  claude.tick();
  if (wasLinked && !linkConnected()) claude.drop();
  wasLinked = linkConnected();
  if (start - battAt > 3000) battAt = start, batt = batteryRead();
  motionGet(motion, touch);
  bootButton(start);

  const uint32_t key = linkPasskey() ? linkPasskey() : (int32_t)(testKeyUntil - start) > 0 ? testKey : 0;

  // What counts as activity. A sleeping screen needs a real nudge, not table vibrations.
  const bool moving = motion.ok && motion.lastMoveMs != seenMove && start - motion.lastMoveMs < 200;
  seenMove = motion.lastMoveMs;
  if (moving || touch.down || key || (!claude.promptId.empty() && start - promptAt < PROMPT_MS)) {
    if (moving && start - lastEvent > 20000 && screenOn) buddy.wave();
    lastEvent = start;
  }
  const uint32_t idle = start - lastEvent;
  const bool nap = motion.faceDown && claude.promptId.empty() && !key;
  screen(!nap && !pocket && (batt.usb || idle < OFF_MS));
  if (!screenOn) {
    if (!batt.usb && !linkConnected() && idle > DEEP_MS) powerDown(true);
    delay(40);
    return;
  }
  const float target = idle > DIM_MS ? 0.32f : 0.85f;
  if (fabsf(target - light) > 0.005f) backlight(light += constrain(target - light, -dt * 1.2f, dt * 3.0f));

  // Keep the picture the right way up, whichever end the charm hangs from.
  const bool wrongWay = motion.ok && (upside ? motion.gy > 0.6f : motion.gy < -0.6f) && !motion.shaking;
  if (!wrongWay) upsideAt = start;
  if (start - upsideAt > 450 && !touch.down) {
    upside = !upside;
    upsideAt = start;
    displayFlip(upside);
    buddy.flip();
  }
  if (upside) {
    motion.gx = -motion.gx, motion.gy = -motion.gy, motion.lx = -motion.lx, motion.ly = -motion.ly;
    motion.wx = -motion.wx, motion.wy = -motion.wy;
    touch.x = W - 1 - touch.x, touch.y = H - 1 - touch.y;
  }

  switch (ui.touch(claude, touch.down, touch.x, touch.y)) {
    case Ui::Tap::Allow: send(claude.decide(true)); buddy.love(); break;
    case Ui::Tap::Deny: send(claude.decide(false)); buddy.hop(12); break;
    default: break;
  }
  Touch forBuddy = touch;
  if (ui.cardUp() && touch.y > 130) forBuddy.down = false;

  Mood mood = Mood::Idle;
  if (!claude.promptId.empty() || claude.waiting > 0) mood = Mood::Attention;
  else if (claude.live && claude.running > 0) mood = Mood::Busy;
  else if (idle > (claude.live ? 120000u : 25000u)) mood = Mood::Sleep;

  if (key || !claude.promptId.empty()) buddy.floorAt(134, 0.82f);
  else buddy.floorAt(246, 1.0f);
  buddy.update(dt, motion, forBuddy, mood);

  const uint32_t t0 = micros();
  uint16_t *fb = cv->getFramebuffer();
  cv->fillScreen(col::BG);
  if (key) {
    ui.passkey(key);
    buddy.draw(fb);
  } else {
    buddy.draw(fb);
    ui.draw(claude, batt, linkConnected(), bleName, dt);
  }
  const uint32_t t1 = micros();
  cv->flush();
  renderUs = t1 - t0, flushUs = micros() - t1;

  frames++;
  if (start - fpsAt >= 1000) fps = frames * 1000.0f / (start - fpsAt), frames = 0, fpsAt = start;
  const uint32_t used = millis() - start;
  const uint32_t frame = batt.usb ? 25 : 33;  // 40 fps on USB, 30 on battery
  delay(used < frame ? frame - used : 1);
}
