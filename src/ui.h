#pragma once
#include "board.h"
#include "claude.h"

// Everything on screen that is not Clawd.
class Ui {
 public:
  void draw(const Claude &c, const Battery &b, bool linked, const char *bleName, float dt);
  void passkey(uint32_t key);
  void message(const char *big, const char *small);

  // Approval card. Allow must be held, so a pocket or a swing of the charm cannot approve anything.
  enum class Tap { None, Allow, Deny };
  Tap touch(const Claude &c, bool down, int x, int y);
  bool cardUp() const { return card > 0.02f; }

 private:
  float t = 0, card = 0, hold = 0;
  uint32_t shownAt = 0, last = 0;
  std::string shownId;
  bool fresh = false, wasDown = false;
  int armed = 0;  // 1 allow, 2 deny
};
