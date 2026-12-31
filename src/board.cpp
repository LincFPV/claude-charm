#include "board.h"

static Arduino_DataBus *bus = new Arduino_ESP32SPIDMA(
    pin::LCD_DC, pin::LCD_CS, pin::LCD_SCK, pin::LCD_MOSI, GFX_NOT_DEFINED, 2 /* the library counts from 1: SPI2 */);
static Arduino_GFX *panel = new Arduino_ST7789(bus, pin::LCD_RST, 0, false, W, H, 34, 0, 34, 0);
Arduino_Canvas *cv = new Arduino_Canvas(W, H, panel);

// JD9853 power-up sequence, values from Waveshare's own Arduino example.
static const uint8_t kPanelInit[] = {
    BEGIN_WRITE, WRITE_COMMAND_8, 0x11, END_WRITE, DELAY, 120,
    BEGIN_WRITE,
    WRITE_C8_D16, 0xDF, 0x98, 0x53,
    WRITE_C8_D8, 0xB2, 0x23,
    WRITE_COMMAND_8, 0xB7, WRITE_BYTES, 4, 0x00, 0x47, 0x00, 0x6F,
    WRITE_COMMAND_8, 0xBB, WRITE_BYTES, 6, 0x1C, 0x1A, 0x55, 0x73, 0x63, 0xF0,
    WRITE_C8_D16, 0xC0, 0x44, 0xA4,
    WRITE_C8_D8, 0xC1, 0x16,
    WRITE_COMMAND_8, 0xC3, WRITE_BYTES, 8, 0x7D, 0x07, 0x14, 0x06, 0xCF, 0x71, 0x72, 0x77,
    WRITE_COMMAND_8, 0xC4, WRITE_BYTES, 12, 0x00, 0x00, 0xA0, 0x79, 0x0B, 0x0A, 0x16, 0x79, 0x0B, 0x0A, 0x16, 0x82,
    WRITE_COMMAND_8, 0xC8, WRITE_BYTES, 32,
    0x3F, 0x32, 0x29, 0x29, 0x27, 0x2B, 0x27, 0x28, 0x28, 0x26, 0x25, 0x17, 0x12, 0x0D, 0x04, 0x00,
    0x3F, 0x32, 0x29, 0x29, 0x27, 0x2B, 0x27, 0x28, 0x28, 0x26, 0x25, 0x17, 0x12, 0x0D, 0x04, 0x00,
    WRITE_COMMAND_8, 0xD0, WRITE_BYTES, 5, 0x04, 0x06, 0x6B, 0x0F, 0x00,
    WRITE_C8_D16, 0xD7, 0x00, 0x30,
    WRITE_C8_D8, 0xE6, 0x14,
    WRITE_C8_D8, 0xDE, 0x01,
    WRITE_COMMAND_8, 0xB7, WRITE_BYTES, 5, 0x03, 0x13, 0xEF, 0x35, 0x35,
    WRITE_COMMAND_8, 0xC1, WRITE_BYTES, 3, 0x14, 0x15, 0xC0,
    WRITE_C8_D16, 0xC2, 0x06, 0x3A,
    WRITE_C8_D16, 0xC4, 0x72, 0x12,
    WRITE_C8_D8, 0xBE, 0x00,
    WRITE_C8_D8, 0xDE, 0x02,
    WRITE_COMMAND_8, 0xE5, WRITE_BYTES, 3, 0x00, 0x02, 0x00,
    WRITE_COMMAND_8, 0xE5, WRITE_BYTES, 3, 0x01, 0x02, 0x00,
    WRITE_C8_D8, 0xDE, 0x00,
    WRITE_C8_D8, 0x35, 0x00,
    WRITE_C8_D8, 0x3A, 0x05,
    WRITE_COMMAND_8, 0x2A, WRITE_BYTES, 4, 0x00, 0x22, 0x00, 0xCD,
    WRITE_COMMAND_8, 0x2B, WRITE_BYTES, 4, 0x00, 0x00, 0x01, 0x3F,
    WRITE_C8_D8, 0xDE, 0x02,
    WRITE_COMMAND_8, 0xE5, WRITE_BYTES, 3, 0x00, 0x02, 0x00,
    WRITE_C8_D8, 0xDE, 0x00,
    WRITE_C8_D8, 0x36, 0x00,
    WRITE_COMMAND_8, 0x21,
    END_WRITE, DELAY, 10,
    BEGIN_WRITE, WRITE_COMMAND_8, 0x29, END_WRITE};

void displayBegin() {
  pinMode(pin::LCD_BL, OUTPUT);
  digitalWrite(pin::LCD_BL, LOW);
  panel->begin(80000000);
  bus->batchOperation(kPanelInit, sizeof(kPanelInit));
  panel->setRotation(0);
  panel->fillScreen(col::BG);
  cv->begin(GFX_SKIP_OUTPUT_BEGIN);
  cv->setTextWrap(false);
  ledcAttach(pin::LCD_BL, 5000, 12);
  ledcWrite(pin::LCD_BL, 0);
}

void displayFlip(bool upsideDown) { panel->setRotation(upsideDown ? 2 : 0); }

void displaySleep(bool off) {
  if (off) {
    bus->sendCommand(0x28);  // display off
    bus->sendCommand(0x10);  // sleep in
  } else {
    bus->sendCommand(0x11);  // sleep out
    delay(120);
    bus->sendCommand(0x29);
  }
}

void backlight(float level) {
  level = constrain(level, 0.0f, 1.0f);
  ledcWrite(pin::LCD_BL, (uint32_t)(level * level * 4095.0f));
}

Battery batteryRead() {
  static float mv = 0;
  uint32_t sum = 0;
  for (int i = 0; i < 8; i++) sum += analogReadMilliVolts(pin::BAT);
  float now = sum / 8.0f * 3.0f;  // 200K/100K divider
  mv = mv < 1 ? now : mv + (now - mv) * 0.2f;

  // Li-ion resting curve, good enough for a gauge.
  static const int16_t v[] = {3300, 3500, 3610, 3690, 3730, 3790, 3850, 3930, 4020, 4110, 4180};
  int pct = 0;
  if (mv >= v[10]) pct = 100;
  else
    for (int i = 0; i < 10; i++)
      if (mv >= v[i]) pct = i * 10 + (int)((mv - v[i]) * 10 / (v[i + 1] - v[i]));
  return {(int)mv, pct, HWCDC::isPlugged()};
}
