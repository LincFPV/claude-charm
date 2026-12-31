#include "motion.h"
#include <Wire.h>
#include "board.h"

static constexpr uint8_t IMU = 0x6B, TP = 0x63;
static constexpr float ACC_LSB = 4096.0f;  // +-8 g
static constexpr float GYR_LSB = 16.0f;    // +-2048 dps
static constexpr float D2R = 0.01745329f;

static SemaphoreHandle_t lock;
static TaskHandle_t task;
static Motion pub;
static Touch pubTouch;
static volatile bool slowMode = false, stopReq = false, stopped = false;
static volatile bool tpIrq = false;

static float injA[3], injW[3];
static volatile uint32_t injUntil = 0;
static Touch injT;
static volatile uint32_t injTUntil = 0;

static float rawA[3], rawW[3], bias[3];
static uint8_t imuId = 0, tpId[3];
static uint32_t tpCount = 0;
static int16_t tpX = 0, tpY = 0;
static uint32_t i2cErr = 0;
static double corr[3], corrN[3];  // gyro-vs-accel agreement, for checking axis signs

static bool wr(uint8_t dev, uint8_t reg, uint8_t v) {
  Wire.beginTransmission(dev);
  Wire.write(reg);
  Wire.write(v);
  return Wire.endTransmission() == 0;
}

static bool rd(uint8_t dev, uint8_t reg, uint8_t *buf, size_t n) {
  Wire.beginTransmission(dev);
  Wire.write(reg);
  if (Wire.endTransmission() != 0) return false;
  if (Wire.requestFrom(dev, (uint8_t)n) != n) return false;
  Wire.readBytes(buf, n);
  return true;
}

static void IRAM_ATTR onTouchIrq() { tpIrq = true; }

static bool imuBegin() {
  for (int i = 0; i < 5 && imuId != 0x05; i++) {
    rd(IMU, 0x00, &imuId, 1);
    if (imuId != 0x05) delay(10);
  }
  if (imuId != 0x05) return false;
  wr(IMU, 0x60, 0xB0);  // soft reset
  delay(30);
  wr(IMU, 0x02, 0x40);  // address auto-increment
  wr(IMU, 0x03, 0x24);  // accel +-8 g, 500 Hz
  wr(IMU, 0x04, 0x74);  // gyro +-2048 dps, 500 Hz
  wr(IMU, 0x06, 0x57);  // low-pass: accel ~67 Hz, gyro ~27 Hz
  wr(IMU, 0x08, 0x03);  // both on
  delay(60);
  return true;
}

static void fuse(const float a[3], const float wIn[3], float dt, uint32_t now) {
  static Motion m;
  static float pa[3];
  static float shake = 0, spin = 0, still = 0, refG[3];
  static uint32_t fallT = 0, faceT = 0, knockT = 0;
  static bool primed = false;

  const float mag = sqrtf(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
  float g[3] = {m.gx, m.gy, m.gz};
  if (!primed && mag > 0.5f) {
    for (int i = 0; i < 3; i++) refG[i] = g[i] = -a[i] / mag, pa[i] = a[i];
    primed = true;
  }

  // Gyro zero drifts with temperature; re-learn it whenever we are at rest.
  float w[3], jerk = 0;
  for (int i = 0; i < 3; i++) {
    w[i] = wIn[i] - bias[i];
    jerk += (a[i] - pa[i]) * (a[i] - pa[i]);
  }
  jerk = sqrtf(jerk);
  const float wm = sqrtf(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]);
  still = (jerk < 0.03f && fabsf(mag - 1) < 0.08f && wm < (still > 1 ? 4.0f : 12.0f)) ? still + dt : 0;
  if (still > 0.6f)
    for (int i = 0; i < 3; i++) bias[i] += (wIn[i] - bias[i]) * 0.02f;

  // Rotate gravity with the gyro (fast, smooth), pull towards the accelerometer (no drift).
  const float r[3] = {w[0] * D2R, w[1] * D2R, w[2] * D2R};
  const float pg[3] = {-(r[1] * g[2] - r[2] * g[1]), -(r[2] * g[0] - r[0] * g[2]), -(r[0] * g[1] - r[1] * g[0])};
  if (wm > 40 && fabsf(mag - 1) < 0.25f)
    for (int i = 0; i < 3; i++) {
      const float da = -(a[i] - pa[i]) / dt;
      corr[i] += da * pg[i];
      corrN[i] += fabsf(da * pg[i]);
    }
  const float trust = constrain(1.0f - fabsf(mag - 1) * 3.0f, 0.0f, 1.0f);
  const float k = (0.03f * trust) * (dt / 0.008f);
  float n = 0;
  for (int i = 0; i < 3; i++) {
    g[i] += pg[i] * dt;
    if (mag > 0.3f) g[i] += (-a[i] / mag - g[i]) * k;
    n += g[i] * g[i];
  }
  n = sqrtf(n);
  if (n < 0.01f) n = 1;
  m.gx = g[0] / n, m.gy = g[1] / n, m.gz = g[2] / n;
  m.lx = a[0] + m.gx, m.ly = a[1] + m.gy, m.lz = a[2] + m.gz;
  m.wx = w[0], m.wy = w[1], m.wz = w[2];

  const float lm = sqrtf(m.lx * m.lx + m.ly * m.ly + m.lz * m.lz);
  shake += (min(lm, 3.0f) - shake) * min(1.0f, dt / 0.35f);
  m.shaking = m.shaking ? shake > 0.35f : shake > 0.75f;
  spin += fabsf(m.wz) * dt - spin * dt / 1.4f;
  m.spinning = m.spinning ? spin > 300 : spin > 650;

  if (mag > 0.35f) fallT = now;
  m.falling = now - fallT > 70;
  if (m.gz > -0.85f) faceT = now;
  m.faceDown = now - faceT > 1200;

  if (jerk > 0.55f && shake < 0.22f && wm < 90 && now - knockT > 350) {
    m.knocks++;
    knockT = now;
  }

  const float turned = m.gx * refG[0] + m.gy * refG[1] + m.gz * refG[2];
  if (wm > 14 || lm > 0.12f || turned < 0.985f) {
    m.lastMoveMs = now;
    refG[0] = m.gx, refG[1] = m.gy, refG[2] = m.gz;
  }
  for (int i = 0; i < 3; i++) pa[i] = a[i];
  m.ok = true;

  xSemaphoreTake(lock, portMAX_DELAY);
  pub = m;
  xSemaphoreGive(lock);
}

static void readTouch(uint32_t now) {
  static uint32_t last = 0;
  static Touch t;
  if (tpIrq || digitalRead(pin::TP_INT) == LOW) {
    tpIrq = false;
    uint8_t d[14];
    if (rd(TP, 0x01, d, sizeof d)) {
      last = now;
      const uint8_t n = d[1] & 0x0F, ev = d[2] >> 6;
      if (n >= 1 && n <= 2 && ev != 1) {
        if (!t.down) tpCount++;
        t.down = true;
        t.x = constrain(W - 1 - (((d[2] & 0x0F) << 8) | d[3]), 0, W - 1);
        t.y = constrain(((d[4] & 0x0F) << 8) | d[5], 0, H - 1);
        tpX = t.x, tpY = t.y;
      } else {
        t.down = false;
      }
    }
  } else if (t.down && now - last > 90) {
    t.down = false;  // controller goes quiet on release
  }
  const Touch use = (int32_t)(injTUntil - now) > 0 ? injT : t;
  xSemaphoreTake(lock, portMAX_DELAY);
  pubTouch = use;
  xSemaphoreGive(lock);
}

static void run(void *) {
  uint32_t prev = micros();
  TickType_t tick = xTaskGetTickCount();
  while (!stopReq) {
    vTaskDelayUntil(&tick, pdMS_TO_TICKS(slowMode ? 50 : 8));
    const uint32_t now = millis(), us = micros();
    const float dt = constrain((us - prev) * 1e-6f, 0.001f, 0.1f);
    prev = us;
    const bool fake = (int32_t)(injUntil - now) > 0;
    if (fake) {
      fuse(injA, injW, dt, now);
    } else if (imuId == 0x05) {
      uint8_t d[12];
      if (rd(IMU, 0x35, d, sizeof d)) {
        for (int i = 0; i < 3; i++) {
          rawA[i] = (int16_t)(d[2 * i] | d[2 * i + 1] << 8) / ACC_LSB;
          rawW[i] = (int16_t)(d[6 + 2 * i] | d[7 + 2 * i] << 8) / GYR_LSB;
        }
        fuse(rawA, rawW, dt, now);
      } else {
        i2cErr++;
      }
    }
    readTouch(now);
  }
  stopped = true;
  vTaskDelete(nullptr);
}

bool motionBegin() {
  lock = xSemaphoreCreateMutex();
  Wire.begin(pin::SDA_, pin::SCL_, 400000);
  Wire.setTimeOut(20);
  pinMode(pin::TP_RST, OUTPUT);
  digitalWrite(pin::TP_RST, LOW);
  const bool ok = imuBegin();  // overlaps the touch controller's 200 ms reset pulse
  delay(130);
  digitalWrite(pin::TP_RST, HIGH);
  delay(300);
  pinMode(pin::TP_INT, INPUT_PULLUP);
  attachInterrupt(pin::TP_INT, onTouchIrq, FALLING);
  rd(TP, 0x08, tpId, 3);
  xTaskCreate(run, "motion", 4096, nullptr, 5, &task);
  return ok;
}

void motionGet(Motion &m, Touch &t) {
  xSemaphoreTake(lock, portMAX_DELAY);
  m = pub;
  t = pubTouch;
  xSemaphoreGive(lock);
}

void motionSlow(bool slow) { slowMode = slow; }

static void stopTask() {
  stopReq = true;
  for (int i = 0; i < 50 && !stopped; i++) delay(5);
}

void motionPowerDown() {
  stopTask();
  if (imuId == 0x05) {
    wr(IMU, 0x08, 0x00);
    wr(IMU, 0x02, 0x41);  // oscillator off
  }
}

// QMI8658 wake-on-motion: accelerometer only, low power, INT1 toggles from low on movement.
void motionArmWake() {
  stopTask();
  if (imuId != 0x05) return;
  wr(IMU, 0x60, 0xB0);
  delay(30);
  wr(IMU, 0x02, 0x40);
  wr(IMU, 0x09, 0x80);  // command handshake through STATUSINT instead of INT1
  wr(IMU, 0x08, 0x00);
  wr(IMU, 0x03, 0x2D);  // +-8 g, 21 Hz low power
  wr(IMU, 0x0B, 120);   // threshold, mg
  wr(IMU, 0x0C, 0x04);  // INT1, idle low, ignore the first 4 samples
  wr(IMU, 0x0A, 0x08);  // CTRL9: apply wake-on-motion settings
  uint8_t s = 0;
  for (int i = 0; i < 20 && !(s & 0x80); i++) delay(2), rd(IMU, 0x2D, &s, 1);
  wr(IMU, 0x0A, 0x00);
  wr(IMU, 0x02, 0x48);  // INT1 pin driven
  wr(IMU, 0x08, 0x01);  // accelerometer on
  delay(300);
  rd(IMU, 0x2F, &s, 1);  // clear any latched event
}

void motionInject(const float a[3], const float w[3], uint32_t ms) {
  for (int i = 0; i < 3; i++) injA[i] = a[i], injW[i] = w[i] + bias[i];
  injUntil = millis() + ms;
}

void touchInject(int x, int y, uint32_t ms) {
  injT.down = true, injT.x = x, injT.y = y;
  injTUntil = millis() + ms;
}

void motionDiag(Print &o) {
  Motion m;
  Touch t;
  motionGet(m, t);
  o.printf("imu id=%02x tp id=%02x%02x%02x i2cErr=%lu\n", imuId, tpId[0], tpId[1], tpId[2], (unsigned long)i2cErr);
  o.printf("acc %.3f %.3f %.3f  gyr %.1f %.1f %.1f  bias %.2f %.2f %.2f\n", rawA[0], rawA[1], rawA[2], rawW[0],
           rawW[1], rawW[2], bias[0], bias[1], bias[2]);
  o.printf("down %.2f %.2f %.2f  lin %.2f %.2f %.2f  still %lums knocks %u%s%s%s%s\n", m.gx, m.gy, m.gz, m.lx, m.ly,
           m.lz, (unsigned long)(millis() - m.lastMoveMs), m.knocks, m.shaking ? " SHAKE" : "", m.spinning ? " SPIN" : "",
           m.falling ? " FALL" : "", m.faceDown ? " FACEDOWN" : "");
  o.printf("finger touches %lu, last at %d,%d\n", (unsigned long)tpCount, tpX, tpY);
  o.printf("gyro/accel agreement x %.2f y %.2f z %.2f (+1 good, -1 sign flipped, 0 no data)\n",
           corrN[0] ? corr[0] / corrN[0] : 0, corrN[1] ? corr[1] / corrN[1] : 0, corrN[2] ? corr[2] / corrN[2] : 0);
}
