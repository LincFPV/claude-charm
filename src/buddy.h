// Clawd, the little orange fellow. He lives in a box with real gravity: tilt slides him,
// shaking rattles him, turning the charm over drops him onto the ceiling.
#pragma once
#include "motion.h"

enum class Mood : uint8_t { Sleep, Idle, Busy, Attention };

class Buddy {
 public:
  void begin();
  void flip();                         // the picture was turned by 180 degrees
  void floorAt(float y, float scale);  // room he has above the text
  void update(float dt, const Motion &m, const Touch &t, Mood mood);
  void draw(uint16_t *fb);

  void celebrate();
  void love();
  void hop(float height);
  void wave();
  bool dizzy() const { return now < dizzyUntil; }
  bool scared() const { return now < scaredUntil; }
  float x() const { return px; }
  float y() const { return py; }
  float angle() const { return th; }

 private:
  enum Eyes : uint8_t { Open, Happy, Closed, Cross, Wide, Squint };
  struct Bit {
    enum Kind : uint8_t { None, Confetti, Heart, Zed, Star, Dust, Code } kind = None;
    float x, y, vx, vy, life;
    uint16_t color;
  };

  void collide(float dirx, float diry);
  void spawn(Bit::Kind k, float x, float y, float vx, float vy, float life, uint16_t color);
  void pose(float dt, const Motion &m, Mood mood);
  void rasterize();
  void blit(uint16_t *fb);
  void drawBits(uint16_t *fb, bool behind);
  bool hit(int x, int y) const;

  uint32_t now = 0;
  float px = 86, py = 60, vx = 0, vy = 0;  // centre of the body, px and px/s
  float th = 0, om = 0;                    // angle (clockwise) and spin, rad
  float scale = 1, scaleTo = 1;
  float floorY = 244, floorTo = 244;
  float dx = 0, dy = 1;                    // direction of "down" on screen
  int wall = 0;                            // surface he stands on: 0 bottom, 1 left, 2 top, 3 right
  float air = 0;                           // seconds since he last touched it
  bool scramble = false;
  float wander = 0, walk = 0, vt = 0;
  uint32_t wanderAt = 0, blinkAt = 0, blinkEnd = 0, hopAt = 0, waveUntil = 0;
  uint32_t dizzyUntil = 0, scaredUntil = 0, loveUntil = 0, partyUntil = 0, ouchUntil = 0, bitAt = 0;
  uint16_t lastKnocks = 0;
  bool knocksKnown = false;

  bool held = false, wasDown = false;
  uint32_t downAt = 0;
  float downX = 0, downY = 0, moved = 0;

  float sq = 0, sqV = 0;  // squash spring
  float t = 0;
  float armL = 0, armR = 0, leg[4] = {}, lookX = 0, lookY = 0, lid = 1, laptop = 0;
  Eyes eyes = Open;

  float parX = 0, parY = 0;
  Bit bits[36];
};
