// Motion + touch sampling. A 125 Hz task fuses the QMI8658 gyro and
// accelerometer into a gravity vector and picks out gestures.
//
// Frame: +x = screen right, +y = screen down (towards USB-C), +z = into the screen.
#pragma once
#include <Arduino.h>

struct Motion {
  bool ok = false;
  float gx = 0, gy = 1, gz = 0;  // unit vector pointing at the ground
  float lx = 0, ly = 0, lz = 0;  // linear acceleration, g
  float wx = 0, wy = 0, wz = 0;  // angular rate, deg/s
  bool shaking = false;
  bool spinning = false;
  bool falling = false;
  bool faceDown = false;
  uint16_t knocks = 0;           // increments on every sharp tap on the body
  uint32_t lastMoveMs = 0;
};

struct Touch {
  bool down = false;
  int16_t x = 0, y = 0;
};

bool motionBegin();
void motionGet(Motion &m, Touch &t);
void motionSlow(bool slow);      // drop to 20 Hz while the screen is off
void motionArmWake();            // stop sampling, leave the IMU in wake-on-motion mode
void motionPowerDown();

// Bench testing over USB: replace the sensors for a while.
void motionInject(const float a[3], const float w[3], uint32_t ms);
void touchInject(int x, int y, uint32_t ms);
void motionDiag(Print &out);
