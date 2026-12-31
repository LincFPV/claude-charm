// Hardware layer for the Waveshare ESP32-C6-Touch-LCD-1.47.
#pragma once
#include <Arduino.h>
#include <U8g2lib.h>  // fonts; must come before Arduino_GFX
#include <Arduino_GFX_Library.h>

constexpr int W = 172, H = 320;

namespace pin {
constexpr int BAT = 0, LCD_SCK = 1, LCD_MOSI = 2, IMU_INT1 = 5, BOOT = 9, LCD_CS = 14, LCD_DC = 15,
              SDA_ = 18, SCL_ = 19, TP_RST = 20, TP_INT = 21, LCD_RST = 22, LCD_BL = 23;
}

constexpr uint16_t rgb(uint32_t c) {
  return ((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x001F);
}

namespace col {
constexpr uint16_t BG = rgb(0x080808), CARD = rgb(0x292420), LINE = rgb(0x45423C), DIM = rgb(0x8F8A80),
                   TEXT = rgb(0xF2EFE6), CLAY = rgb(0xD97757), CLAY_DK = rgb(0xB45F43), EYE = rgb(0x1A1210),
                   GREEN = rgb(0x7FB069), RED = rgb(0xD6524A), BLUE = rgb(0x6A9BCC), GOLD = rgb(0xE8B84B),
                   PINK = rgb(0xF08FA0), STEEL = rgb(0xB9BCC4), STEEL_DK = rgb(0x6E727C);
}

extern Arduino_Canvas *cv;  // full-screen RGB565 frame buffer

void displayBegin();
void displayFlip(bool upsideDown);
void displaySleep(bool off);
void backlight(float level);  // 0..1, perceptual

struct Battery {
  int mv;
  int pct;
  bool usb;
};
Battery batteryRead();
