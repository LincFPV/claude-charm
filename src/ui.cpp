#include "ui.h"

static constexpr int BTN_Y = 266, BTN_H = 42, BTN_W = 74, DENY_X = 9, ALLOW_X = 89;
static constexpr int CARD_Y = 138;
static constexpr uint32_t HOLD_MS = 700;

#define F_SMALL u8g2_font_profont12_tr
#define F_MID u8g2_font_profont17_tr
#define F_BIG u8g2_font_profont22_tr

static void text(const uint8_t *font, uint16_t c, int x, int y, const char *s) {
  cv->setFont(font);
  cv->setTextColor(c);
  cv->setCursor(x, y);
  cv->print(s);
}

static int width(const uint8_t *font, const char *s) {
  int16_t x, y;
  uint16_t w, h;
  cv->setFont(font);
  cv->getTextBounds(s, 0, 0, &x, &y, &w, &h);
  return w;
}

static void centred(const uint8_t *font, uint16_t c, int cx, int y, const char *s) {
  text(font, c, cx - width(font, s) / 2, y, s);
}

static std::string clip(const std::string &s, size_t n) { return s.size() <= n ? s : s.substr(0, n - 2) + ".."; }

// The Claude Code spinner: a little asterisk that opens and closes.
static void spark(int cx, int cy, float phase, uint16_t c) {
  const float r = 4.5f + 3.5f * sinf(phase * 4), a0 = phase * 0.8f;
  for (int i = 0; i < 3; i++) {
    const float a = a0 + i * PI / 3, x = cosf(a) * r, y = sinf(a) * r;
    cv->drawLine(cx - x, cy - y, cx + x, cy + y, c);
    cv->drawLine(cx - x + 1, cy - y, cx + x + 1, cy + y, c);
  }
}

static void battery(int x, int y, const Battery &b) {
  const uint16_t c = b.usb ? col::GREEN : b.pct < 15 ? col::RED : col::DIM;
  cv->drawRoundRect(x, y, 18, 9, 2, c);
  cv->fillRect(x + 18, y + 3, 2, 3, c);
  cv->fillRect(x + 2, y + 2, max(1, 14 * b.pct / 100), 5, c);
}

void Ui::draw(const Claude &c, const Battery &b, bool linked, const char *bleName, float dt) {
  t += dt;
  char s[64];

  // Top line, kept clear of the rounded corners.
  int hh, mm;
  if (c.clock(hh, mm)) {
    snprintf(s, sizeof s, "%d:%02d", hh, mm);
    centred(F_SMALL, col::DIM, W / 2, 17, s);
  }
  cv->fillCircle(25, 12, 3, c.live ? col::GREEN : linked ? col::GOLD : (sinf(t * 3) > 0 ? col::BLUE : col::LINE));
  battery(128, 8, b);

  const bool want = !c.promptId.empty();
  card += ((want ? 1.0f : 0.0f) - card) * min(1.0f, dt * 11);
  if (!want && card < 0.02f) card = 0;

  if (card < 0.5f) {
    char big[32] = "", small[40] = "";
    uint16_t bc = col::TEXT;
    if (!c.live) {
      snprintf(big, sizeof big, linked ? "Hello.." : "No Claude");
      snprintf(small, sizeof small, "%s", linked ? "waiting for news" : bleName);
      bc = col::DIM;
    } else if (c.waiting > 0) {
      snprintf(big, sizeof big, "Needs you");
      snprintf(small, sizeof small, "%s", clip(c.msg, 25).c_str());
      bc = col::GOLD;
    } else if (c.running > 0) {
      static const char *const verbs[] = {"Clauding", "Noodling", "Brewing", "Pondering", "Tinkering", "Simmering",
                                          "Vibing", "Musing", "Hatching", "Whirring"};
      snprintf(big, sizeof big, "%s", verbs[(uint32_t)(t / 7) % 10]);
      if (c.running > 1) snprintf(small, sizeof small, "%d sessions working", c.running);
      else snprintf(small, sizeof small, "%s", clip(c.msg, 25).c_str());
      bc = col::CLAY;
    } else {
      snprintf(big, sizeof big, "Ready");
      if (c.total) snprintf(small, sizeof small, "%d session%s open", c.total, c.total == 1 ? "" : "s");
      else snprintf(small, sizeof small, "%s%s", c.owner.empty() ? "" : "hi ", c.owner.c_str());
    }
    const int bw = width(F_BIG, big);
    if (c.live && c.running > 0 && !c.waiting) {
      text(F_BIG, bc, W / 2 - bw / 2 + 11, 274, big);
      spark(W / 2 - bw / 2 - 5, 267, t, col::CLAY);
    } else {
      text(F_BIG, bc, W / 2 - bw / 2, 274, big);
    }
    centred(F_SMALL, col::DIM, W / 2, 291, small);
    if (c.live && c.tokensToday) {
      if (c.tokensToday >= 1000000) snprintf(s, sizeof s, "%.1fM tokens today", c.tokensToday / 1e6);
      else if (c.tokensToday >= 1000) snprintf(s, sizeof s, "%.1fK tokens today", c.tokensToday / 1e3);
      else snprintf(s, sizeof s, "%lu tokens today", (unsigned long)c.tokensToday);
      centred(F_SMALL, col::LINE, W / 2, 307, s);
    }
    return;
  }

  // Approval card.
  const int y0 = CARD_Y + (int)((1 - card) * 190);
  const bool pulse = sinf(t * 6) > 0;
  cv->fillRoundRect(4, y0, W - 8, H - y0 - 4, 16, col::CARD);
  cv->drawRoundRect(4, y0, W - 8, H - y0 - 4, 16, c.reply == Claude::Reply::None && pulse ? col::CLAY : col::LINE);
  if (!want) return;

  text(F_MID, col::CLAY, 14, y0 + 21, clip(c.tool.empty() ? "Permission" : c.tool, 16).c_str());

  // What it wants to do, word-wrapped; long ones end in ".." so it is clear there is more.
  constexpr int COLS = 24, ROWS = 6;
  size_t i = 0;
  for (int row = 0; row < ROWS && i < c.hint.size(); row++) {
    size_t n = min<size_t>(COLS, c.hint.size() - i), adv = n;
    if (i + n < c.hint.size()) {
      const size_t sp = c.hint.rfind(' ', i + n);
      if (sp != std::string::npos && sp > i + 10) n = sp - i, adv = n + 1;
    }
    std::string ln = c.hint.substr(i, n);
    i += adv;
    if (row == ROWS - 1 && i < c.hint.size()) ln = clip(ln + "...", COLS);
    text(F_SMALL, col::TEXT, 14, y0 + 38 + row * 14, ln.c_str());
  }

  const int by = BTN_Y + y0 - CARD_Y;
  if (c.reply != Claude::Reply::None) {
    const bool ok = c.reply == Claude::Reply::Allowed;
    centred(F_BIG, ok ? col::GREEN : col::RED, W / 2, by + 28, ok ? "Allowed" : "Denied");
    return;
  }
  cv->fillRoundRect(DENY_X, by, BTN_W, BTN_H, 12, armed == 2 ? col::RED : col::LINE);
  centred(F_MID, col::TEXT, DENY_X + BTN_W / 2, by + 26, "Deny");
  cv->fillRoundRect(ALLOW_X, by, BTN_W, BTN_H, 12, rgb(0x3F5A35));
  if (hold > 0) cv->fillRoundRect(ALLOW_X, by, max(24, (int)(BTN_W * hold)), BTN_H, 12, col::GREEN);
  centred(F_MID, col::TEXT, ALLOW_X + BTN_W / 2, by + 20, "Allow");
  centred(F_SMALL, col::TEXT, ALLOW_X + BTN_W / 2, by + 34, "hold");
}

Ui::Tap Ui::touch(const Claude &c, bool down, int x, int y) {
  const uint32_t now = millis(), dt = now - last;
  last = now;
  if (c.promptId != shownId) {  // new question: whatever finger is on the glass was not meant for it
    shownId = c.promptId;
    shownAt = now;
    armed = 0, hold = 0;
    fresh = down;
  }
  Tap r = Tap::None;
  const bool live = !c.promptId.empty() && c.reply == Claude::Reply::None && now - shownAt > 600;
  if (!down) fresh = false;
  if (live && !fresh && down) {
    const bool row = y > BTN_Y - 8;
    const int on = row && x >= W / 2 ? 1 : row ? 2 : 0;
    if (!wasDown) armed = on;
    else if (on != armed) armed = 0;
    hold = armed == 1 ? hold + (float)min<uint32_t>(dt, 100) / HOLD_MS : 0;
    if (hold >= 1) r = Tap::Allow, armed = 0, hold = 0;
  } else {
    if (live && !down && wasDown && armed == 2) r = Tap::Deny;
    armed = 0, hold = 0;
  }
  wasDown = down;
  return r;
}

void Ui::passkey(uint32_t key) {
  char s[8];
  cv->fillScreen(col::BG);
  centred(F_MID, col::CLAY, W / 2, 200, "Pairing code");
  snprintf(s, sizeof s, "%03lu", (unsigned long)(key / 1000));
  centred(u8g2_font_inr33_mn, col::TEXT, W / 2 - 42, 250, s);
  snprintf(s, sizeof s, "%03lu", (unsigned long)(key % 1000));
  centred(u8g2_font_inr33_mn, col::TEXT, W / 2 + 42, 250, s);
  centred(F_SMALL, col::DIM, W / 2, 280, "type this on your");
  centred(F_SMALL, col::DIM, W / 2, 294, "computer");
}

void Ui::message(const char *big, const char *small) {
  centred(F_BIG, col::TEXT, W / 2, 274, big);
  centred(F_SMALL, col::DIM, W / 2, 292, small);
}
