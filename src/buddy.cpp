#include "buddy.h"
#include "board.h"

static constexpr float U = 6;                   // one mascot "pixel" on screen
static constexpr float HW = 8 * U, HH = 5 * U;  // half size, arms included
static constexpr float GRAV = 1500;             // px/s^2 for 1 g
static constexpr float GRIP = GRAV * 0.30f;     // he can hold himself on slopes up to ~17 degrees
static constexpr float TOP = 24;

static constexpr int SW = 156, SH = 126;  // sprite buffer, centred on the body
static uint8_t spr[SH][SW];
static const uint16_t pal[] = {0, col::CLAY, col::CLAY_DK, col::EYE, col::STEEL, col::STEEL_DK, col::TEXT, col::PINK};

static float frand(float a, float b) { return a + (b - a) * (esp_random() & 0xFFFF) / 65535.0f; }
static float wrapPi(float a) {
  while (a > PI) a -= TWO_PI;
  while (a < -PI) a += TWO_PI;
  return a;
}
static float ease(float from, float to, float rate, float dt) { return from + (to - from) * min(1.0f, rate * dt); }
static uint16_t blend(uint16_t a, uint16_t b, int k) {  // k 0..32
  const uint32_t x = (a | (uint32_t)a << 16) & 0x07E0F81F, y = (b | (uint32_t)b << 16) & 0x07E0F81F;
  const uint32_t r = (x + (((y - x) * k) >> 5)) & 0x07E0F81F;
  return r | r >> 16;
}

void Buddy::begin() {
  px = W / 2, py = TOP + HH;
  blinkAt = millis() + 1500;
  wanderAt = millis() + 6000;
  hopAt = millis() + 9000;
}

void Buddy::flip() {
  px = W - px, py = H - py;
  vx = -vx, vy = -vy;
  th = wrapPi(th + PI);
  dx = -dx, dy = -dy;
  held = false;
  for (Bit &b : bits) b.x = W - b.x, b.y = H - b.y, b.vx = -b.vx, b.vy = -b.vy;
}

void Buddy::floorAt(float y, float s) { floorTo = y, scaleTo = s; }
void Buddy::celebrate() {
  partyUntil = millis() + 2600;
  for (int i = 0; i < 26; i++) {
    static const uint16_t c[] = {col::CLAY, col::GOLD, col::BLUE, col::GREEN, col::PINK, col::TEXT};
    spawn(Bit::Confetti, px, py, frand(-190, 190) - dx * 260, frand(-190, 190) - dy * 260, frand(1.4f, 2.6f), c[i % 6]);
  }
}
void Buddy::love() {
  loveUntil = millis() + 1800;
  for (int i = 0; i < 5; i++)
    spawn(Bit::Heart, px + frand(-40, 40), py + frand(-20, 10), frand(-15, 15) - dx * 45, frand(-15, 15) - dy * 45,
          frand(1.0f, 1.8f), col::PINK);
}
void Buddy::wave() { waveUntil = millis() + 1500; }
void Buddy::hop(float h) {
  if (air > 0.1f || held) return;
  const float v = sqrtf(2 * GRAV * h);
  vx -= dx * v, vy -= dy * v;
  sqV -= 5;
  air = 0.11f;
}

bool Buddy::hit(int x, int y) const { return fabsf(x - px) < HW * scale + 6 && fabsf(y - py) < HW * scale + 6; }

void Buddy::spawn(Bit::Kind k, float x, float y, float bvx, float bvy, float life, uint16_t color) {
  for (Bit &b : bits)
    if (b.kind == Bit::None) {
      b.kind = k, b.x = x, b.y = y, b.vx = bvx, b.vy = bvy, b.life = life, b.color = color;
      return;
    }
}

void Buddy::collide(float dirx, float diry) {
  const float c = fabsf(cosf(th)), s = fabsf(sinf(th));
  const float ex = (c * HW + s * HH) * scale, ey = (s * HW + c * HH) * scale;
  auto bounce = [&](float &v, float &other, float sign, int side) {
    const float speed = v * sign;  // into the wall
    if (speed > 0) {
      if (speed > 90) {
        sqV += min(speed * 0.022f, 14.0f);
        om += other * 0.006f * sign * (side & 1 ? 1 : -1);
        if (speed > 520) ouchUntil = now + 350;
        if (speed > 260)
          for (int i = 0; i < 3; i++) spawn(Bit::Dust, px + frand(-30, 30) * (side & 1 ? 0 : 1), py + frand(-30, 30) * (side & 1 ? 1 : 0), frand(-40, 40), frand(-40, 40), 0.35f, col::LINE);
        v = -v * 0.32f;
      } else {
        v = 0;
      }
    }
    if (side == wall) air = 0;
  };
  if (px - ex < 0) px = ex, bounce(vx, vy, -1, 1);
  if (px + ex > W) px = W - ex, bounce(vx, vy, 1, 3);
  if (py - ey < TOP) py = TOP + ey, bounce(vy, vx, -1, 2);
  if (py + ey > floorY) py = floorY - ey, bounce(vy, vx, 1, 0);
}

void Buddy::update(float dt, const Motion &m, const Touch &tp, Mood mood) {
  now = millis();
  t += dt;
  floorY = ease(floorY, floorTo, 9, dt);
  scale = ease(scale, scaleTo, 9, dt);

  // Lying flat there is no sideways gravity, so lean on a gentle pull towards the bottom of the
  // screen and exaggerate small tilts instead.
  const float inPlane = sqrtf(m.gx * m.gx + m.gy * m.gy);
  const float flat = constrain((0.45f - inPlane) / 0.3f, 0.0f, 1.0f);
  const float ex = m.gx * (1 + 1.4f * flat), ey = m.gy * (1 + 1.4f * flat) + 0.6f * flat;
  const float en = max(0.05f, sqrtf(ex * ex + ey * ey));
  dx = ex / en, dy = ey / en;

  // Reactions from the motion sensor.
  if (!knocksKnown) lastKnocks = m.knocks, knocksKnown = true;
  if (m.falling) scaredUntil = now + 900;
  if ((m.shaking || m.spinning) && now >= scaredUntil) dizzyUntil = now + 2600;
  if (m.knocks != lastKnocks) {
    lastKnocks = m.knocks;
    if (now > dizzyUntil) hop(26);
  }

  // Finger: poke him, carry him, throw him, or call him over.
  if (tp.down) {
    if (!wasDown) downAt = now, downX = tp.x, downY = tp.y, moved = 0, held = hit(tp.x, tp.y);
    moved = max(moved, fabsf(tp.x - downX) + fabsf(tp.y - downY));
  } else if (wasDown) {
    if (now - downAt < 350 && moved < 14) {
      if (held) {
        held = false;
        love();
        hop(30);
      } else {
        wander = (wall & 1) ? 0 : constrain(downX - W / 2, -36.0f, 36.0f);
        wanderAt = now + 5000;
      }
    }
    held = false;
  }
  wasDown = tp.down;
  const bool carried = held && (moved > 14 || now - downAt > 350);

  // Which way is he standing?
  const bool side = fabsf(dx) > fabsf(dy) * ((wall & 1) ? 0.85f : 1.18f);
  wall = side ? (dx < 0 ? 1 : 3) : (dy > 0 ? 0 : 2);
  static const float wallAngle[] = {0, HALF_PI, PI, -HALF_PI};
  const float gravAngle = atan2f(-dx, dy);

  const float lim = 3;
  const float lx = constrain(m.lx, -lim, lim), ly = constrain(m.ly, -lim, lim);
  const float fx = (ex - lx) * GRAV, fy = (ey - ly) * GRAV;

  const bool limp = mood == Mood::Sleep || now < dizzyUntil || now < scaredUntil;
  const float h = dt / 3;
  for (int i = 0; i < 3; i++) {
    air += h;
    const bool ground = air < 0.07f;
    float ax = fx, ay = fy;
    if (carried) {
      ax = (tp.x - px) * 260 - vx * 24 + fx * 0.15f;
      ay = (tp.y - py) * 260 - vy * 24 + fy * 0.15f;
    } else if (ground) {
      // Walk back to his spot, uphill if he must; steep slopes win.
      const bool sideways = wall & 1;
      const float pos = sideways ? py : px, vel = sideways ? vy : vx, slope = sideways ? fy : fx;
      const float home = sideways ? (TOP + floorY) / 2 : W / 2 + wander;
      const float want = limp ? 0 : constrain((home - pos) * 4, -85.0f, 85.0f);
      const float need = (want - vel) / 0.07f - slope;
      const float grip = limp ? GRIP * 0.55f : GRIP;
      const float push = constrain(need, -grip, grip);
      scramble = !limp && fabsf(need) > grip * 1.05f && fabsf(vel) > 20;
      (sideways ? ay : ax) += push;
      vt = vel;
    }
    const float drag = carried ? 0 : 0.4f;
    vx = constrain(vx + (ax - vx * drag) * h, -1400.0f, 1400.0f);
    vy = constrain(vy + (ay - vy * drag) * h, -1400.0f, 1400.0f);
    px += vx * h, py += vy * h;

    float want = gravAngle, k = 45, damp = 3.5f;
    if (carried) want = gravAngle - constrain(vx * 0.0016f, -0.7f, 0.7f), k = 120, damp = 9;
    else if (ground) want = wallAngle[wall] + 0.35f * wrapPi(gravAngle - wallAngle[wall]), k = 260, damp = 13;
    if (flat > 0.5f) om -= m.wz * DEG_TO_RAD * h * 9 * flat;  // spun on a table: he resists the turn
    om += (wrapPi(want - th) * k - om * damp) * h;
    om = constrain(om, -22.0f, 22.0f);
    th = wrapPi(th + om * h);

    collide(dx, dy);

    sqV += (-sq * 420 - sqV * 17) * h;
    sq = constrain(sq + sqV * h, -0.30f, 0.38f);
  }

  // Background dots drift against the movement for a bit of depth.
  parX = parX * (1 - min(1.0f, dt * 1.5f)) + (m.wy * 0.055f - m.wz * 0.02f) * dt * 30;
  parY = parY * (1 - min(1.0f, dt * 1.5f)) - m.wx * 0.055f * dt * 30;

  pose(dt, m, mood);

  for (Bit &b : bits) {
    if (b.kind == Bit::None) continue;
    b.life -= dt;
    if (b.life <= 0) {
      b.kind = Bit::None;
      continue;
    }
    if (b.kind == Bit::Confetti) {
      b.vx += (fx * 0.28f - b.vx * 1.6f) * dt;
      b.vy += (fy * 0.28f - b.vy * 1.6f) * dt;
    } else if (b.kind == Bit::Heart || b.kind == Bit::Zed || b.kind == Bit::Code) {
      b.vx += -m.lx * 500 * dt, b.vy += -m.ly * 500 * dt;
    }
    b.x += b.vx * dt, b.y += b.vy * dt;
  }
}

void Buddy::pose(float dt, const Motion &m, Mood mood) {
  const bool ground = air < 0.07f;
  const bool isScared = now < scaredUntil, isDizzy = now < dizzyUntil, isParty = now < partyUntil, isLove = now < loveUntil;
  const bool special = isScared || isDizzy || isParty || isLove || held;

  // Head-top position, for things that float off him.
  const float ux = -dx, uy = -dy;
  const float topX = px + ux * HH * scale, topY = py + uy * HH * scale;

  if (now >= blinkAt) blinkEnd = now + 130, blinkAt = now + (esp_random() % 5 == 0 ? 260 : 1800 + esp_random() % 3600);
  float lidTo = now < blinkEnd ? 0.12f : 1;

  float aL = 0, aR = 0, lx = 0, ly = 0;
  const float gait = fabsf(vt);
  walk += dt * (scramble ? 26 : gait > 8 ? 6 + gait * 0.09f : 0);
  const bool stepping = ground && (scramble || gait > 8) && !isDizzy;
  for (int i = 0; i < 4; i++) {
    const float to = stepping ? max(0.0f, sinf(walk + (i & 1) * PI + (i > 1 ? 0.6f : 0))) * 1.1f : ground ? 0 : 0.35f + 0.35f * sinf(t * 14 + i * 1.7f);
    leg[i] = ease(leg[i], to, 24, dt);
  }

  eyes = Open;
  bool laptopOut = false;

  if (isScared) {
    eyes = Wide;
    aL = aR = 1.0f + 0.25f * sinf(t * 40);
  } else if (isDizzy) {
    eyes = Cross;
    aL = 0.5f * sinf(t * 7), aR = -0.5f * sinf(t * 7);
    if (ground) om += sinf(t * 6.5f) * 9 * dt * 6;
  } else if (isParty) {
    eyes = Happy;
    aL = 1 + 0.35f * sinf(t * 18), aR = 1 - 0.35f * sinf(t * 18);
    if (ground && now > hopAt) hop(20), hopAt = now + 420;
  } else if (isLove) {
    eyes = Happy;
    aL = aR = 0.35f + 0.2f * sinf(t * 9);
  } else if (held) {
    eyes = Wide;
    aL = aR = 0.8f + 0.3f * sinf(t * 16);
  } else if (mood == Mood::Attention) {
    aL = 1 + 0.4f * sinf(t * 13), aR = 1 + 0.4f * sinf(t * 13 + 1.5f);
    ly = 0.6f;  // looks at the card below him
    if (ground && now > hopAt) hop(14), hopAt = now + 900 + esp_random() % 500;
  } else if (mood == Mood::Busy) {
    laptopOut = !scramble && ground;
    if (laptopOut) {
      aL = -0.45f + 0.35f * sinf(t * 21), aR = -0.45f + 0.35f * sinf(t * 21 + 2.4f);
      ly = 0.5f, lx = 0.45f * sinf(t * 2.3f);
      if (now > bitAt) {
        bitAt = now + 260 + esp_random() % 300;
        static const uint16_t c[] = {col::GREEN, col::BLUE, col::GOLD, col::CLAY};
        spawn(Bit::Code, topX + frand(-36, 36), topY + uy * 6, ux * 34 + frand(-6, 6), uy * 34 + frand(-6, 6), 1.1f, c[esp_random() & 3]);
      }
    }
  } else if (mood == Mood::Sleep) {
    eyes = Closed;
    aL = aR = -0.3f;
    if (now > bitAt) {
      bitAt = now + 1500;
      spawn(Bit::Zed, topX + 22 * dy, topY - 22 * dx, ux * 22 + 7 * dy, uy * 22 - 7 * dx, 2.4f, col::DIM);
    }
  } else {
    // Idle: look around, potter about, hop now and then.
    lx = 0.7f * sinf(t * 0.7f) * (sinf(t * 0.23f) > 0 ? 1 : 0.2f);
    if (now > wanderAt) wander = frand(-32, 32), wanderAt = now + 5000 + esp_random() % 7000;
    if (now > hopAt) {
      hopAt = now + 9000 + esp_random() % 9000;
      if (esp_random() & 1) hop(16);
      else wave();
    }
  }
  if (now < waveUntil && !special) aR = 1.1f + 0.45f * sinf(t * 15);
  if (now < ouchUntil && !isScared && !isDizzy) eyes = Squint;
  if (scramble && !special) aL = 0.8f * sinf(t * 22), aR = -0.8f * sinf(t * 22);

  // Eyes trail the movement of the charm and his own speed.
  lx += constrain(vt * 0.004f * (wall == 2 ? -1 : 1) + m.wy * 0.004f, -1.0f, 1.0f);
  ly += constrain(-m.wx * 0.004f, -0.8f, 0.8f);
  lookX = ease(lookX, constrain(lx, -1.0f, 1.0f), 10, dt);
  lookY = ease(lookY, constrain(ly, -0.8f, 0.8f), 10, dt);
  armL = ease(armL, aL, 22, dt);
  armR = ease(armR, aR, 22, dt);
  lid = ease(lid, lidTo, 34, dt);
  laptop = ease(laptop, laptopOut ? 1 : 0, 10, dt);
}

// ---------------------------------------------------------------- drawing

static void rect(float x0, float y0, float x1, float y1, uint8_t c) {
  const int a = max(0, (int)lroundf(x0 + SW / 2)), b = min(SW, (int)lroundf(x1 + SW / 2));
  const int p = max(0, (int)lroundf(y0 + SH / 2)), q = min(SH, (int)lroundf(y1 + SH / 2));
  for (int y = p; y < q; y++)
    if (b > a) memset(&spr[y][a], c, b - a);
}

static void glyph(float cx, float cy, float cell, const char *const *rows, int n, uint8_t c) {
  const int w = strlen(rows[0]);
  for (int r = 0; r < n; r++)
    for (int i = 0; i < w; i++)
      if (rows[r][i] == '#') {
        const float x = cx + (i - w / 2.0f) * cell, y = cy + (r - n / 2.0f) * cell;
        rect(x, y, x + cell, y + cell, c);
      }
}

void Buddy::rasterize() {
  memset(spr, 0, sizeof spr);
  const float breath = sinf(t * (eyes == Closed ? 1.6f : 2.6f)) * (eyes == Closed ? 0.035f : 0.018f);
  const float s = sq + breath + (eyes == Closed ? 0.07f : 0);
  const float kx = 1 + s * 0.55f, ky = 1 - s;
  const float base = HH;  // feet line
  const float legH = 2 * U * (1 - max(0.0f, s) * 0.6f);
  const float bot = base - legH, top = bot - 8 * U * ky;

  static const float legX[] = {-5, -3, 2, 4};
  for (int i = 0; i < 4; i++) rect(legX[i] * U * kx, bot - 2, (legX[i] + 1) * U * kx, base - leg[i] * U, 1);

  const float armY = top + 4 * U * ky;
  rect(-8 * U * kx, armY - armL * 2.6f * U, -5.5f * U * kx, armY - armL * 2.6f * U + 2 * U, 1);
  rect(5.5f * U * kx, armY - armR * 2.6f * U, 8 * U * kx, armY - armR * 2.6f * U + 2 * U, 1);
  rect(-6 * U * kx, top, 6 * U * kx, bot, 1);

  const float ey = top + 3 * U * ky + lookY * 0.8f * U;
  static const char *const happy[] = {"..##..", ".####.", "######", "##..##", "##..##"};
  static const char *const cross[] = {"##..##", "##..##", ".####.", "..##..", ".####.", "##..##", "##..##"};
  static const char *const squintL[] = {"##....", ".###..", "...###", "...###", ".###..", "##...."};
  static const char *const squintR[] = {"....##", "..###.", "###...", "###...", "..###.", "....##"};
  for (int i = -1; i <= 1; i += 2) {
    const float ex = i * 3.5f * U * kx + lookX * 1.1f * U;
    switch (eyes) {
      case Happy: glyph(ex, ey, 2, happy, 5, 3); break;
      case Cross: glyph(ex, ey, 2, cross, 7, 3); break;
      case Squint: glyph(ex, ey, 2, i < 0 ? squintL : squintR, 6, 3); break;
      case Closed: rect(ex - 5, ey + 3, ex + 5, ey + 5.5f, 3); break;
      case Wide: rect(ex - 5, ey - 8, ex + 5, ey + 8, 3), rect(ex - 3, ey - 6, ex + 0.5f, ey - 2, 6); break;
      default: rect(ex - U / 2, ey - U * lid, ex + U / 2, ey + U * lid, 3);
    }
  }

  if (laptop > 0.05f) {
    const float h = 4.4f * U * laptop;
    rect(-4 * U, base - h, 4 * U, base - 2, 4);
    rect(-4 * U, base - h, 4 * U, base - h + 2, 6);
    rect(-5 * U, base - 3, 5 * U, base, 5);
    if (laptop > 0.8f) {  // little spark on the lid
      const float cy = base - h / 2 - 1;
      rect(-1, cy - 5, 1, cy + 5, 1);
      rect(-5, cy - 1, 5, cy + 1, 1);
      rect(-3, cy - 3, -1, cy - 1, 1), rect(1, cy - 3, 3, cy - 1, 1);
      rect(-3, cy + 1, -1, cy + 3, 1), rect(1, cy + 1, 3, cy + 3, 1);
    }
    // hands on the keys
    rect(-6.4f * U, base - 2.6f * U - armL * U, -4.2f * U, base - 1.0f * U - armL * U, 1);
    rect(4.2f * U, base - 2.6f * U - armR * U, 6.4f * U, base - 1.0f * U - armR * U, 1);
  }
}

void Buddy::blit(uint16_t *fb) {
  const float c = cosf(th), s = sinf(th);
  const int rad = (int)(sqrtf(SW * SW + SH * SH) / 2 * scale) + 1;
  const int bx = (int)((fabsf(c) * SW + fabsf(s) * SH) / 2 * scale) + 1;
  const int by = (int)((fabsf(s) * SW + fabsf(c) * SH) / 2 * scale) + 1;
  const int x0 = max(0, (int)px - min(rad, bx)), x1 = min(W - 1, (int)px + min(rad, bx));
  const int y0 = max(0, (int)py - min(rad, by)), y1 = min(H - 1, (int)py + min(rad, by));
  const int32_t du = (int32_t)(c / scale * 65536), dv = (int32_t)(-s / scale * 65536);
  for (int y = y0; y <= y1; y++) {
    const float ry = y + 0.5f - py, rx = x0 + 0.5f - px;
    int32_t u = (int32_t)(((rx * c + ry * s) / scale + SW / 2) * 65536);
    int32_t v = (int32_t)(((-rx * s + ry * c) / scale + SH / 2) * 65536);
    uint16_t *out = fb + y * W + x0;
    for (int x = x0; x <= x1; x++, out++, u += du, v += dv) {
      const uint32_t ui = u >> 16, vi = v >> 16;
      if (ui < SW && vi < SH)
        if (const uint8_t p = spr[vi][ui]) *out = pal[p];
    }
  }
}

static void dot(uint16_t *fb, int x, int y, int w, int h, uint16_t c) {
  for (int j = max(0, y); j < min(H, y + h); j++)
    for (int i = max(0, x); i < min(W, x + w); i++) fb[j * W + i] = c;
}

static void stamp(uint16_t *fb, int cx, int cy, int cell, const char *const *rows, int n, uint16_t c) {
  const int w = strlen(rows[0]);
  for (int r = 0; r < n; r++)
    for (int i = 0; i < w; i++)
      if (rows[r][i] == '#') dot(fb, cx + i * cell - w * cell / 2, cy + r * cell - n * cell / 2, cell, cell, c);
}

void Buddy::drawBits(uint16_t *fb, bool behind) {
  static const char *const heart[] = {".#.#.", "#####", "#####", ".###.", "..#.."};
  static const char *const zed[] = {"#####", "...#.", "..#..", ".#...", "#####"};
  for (const Bit &b : bits) {
    if (b.kind == Bit::None || behind != (b.kind == Bit::Dust || b.kind == Bit::Code)) continue;
    const uint16_t c = blend(col::BG, b.color, (int)(min(1.0f, b.life * 2.2f) * 32));
    const int x = (int)b.x, y = (int)b.y;
    switch (b.kind) {
      case Bit::Heart: stamp(fb, x, y, 3, heart, 5, c); break;
      case Bit::Zed: stamp(fb, x, y, b.life > 1.6f ? 2 : 3, zed, 5, c); break;
      case Bit::Code: dot(fb, x - 6, y - 1, 6 + (int)(b.vx + 6), 3, c); break;
      case Bit::Confetti: dot(fb, x, y, 3 + ((int)(b.life * 12) & 1) * 2, 4, c); break;
      default: dot(fb, x - 2, y - 2, 4, 4, c);
    }
  }
}

void Buddy::draw(uint16_t *fb) {
  // Dust motes at different depths.
  for (int i = 0; i < 26; i++) {
    const uint32_t r = (i + 1) * 2654435761u;
    const float z = 0.25f + (r >> 28) / 20.0f;
    int x = (int)((r & 0xFF) * W / 256 + (parX - dx * 14) * z), y = (int)(((r >> 8) & 0xFF) * H / 256 + (parY - dy * 14) * z);
    x = ((x % W) + W) % W, y = ((y % H) + H) % H;
    const int s = z > 0.65f ? 3 : 2;
    dot(fb, x, y, s, s, blend(col::BG, col::LINE, (int)(z * 30)));
  }
  drawBits(fb, true);
  rasterize();
  blit(fb);
  drawBits(fb, false);

  if (now < dizzyUntil)  // stars circling his head
    for (int i = 0; i < 3; i++) {
      static const char *const star[] = {"..#..", ".###.", "#####", ".###.", "..#.."};
      const float a = t * 5 + i * 2.094f, ox = cosf(a) * 46 * scale, oy = sinf(a) * 9 * scale - (HH + 14) * scale;
      stamp(fb, (int)(px + ox * dy + oy * -dx * -1), (int)(py - ox * dx + oy * dy), sinf(a) > 0 ? 3 : 2, star, 5, col::GOLD);
    }
}
