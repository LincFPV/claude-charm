// What Claude is up to, as reported by the desktop app.
#pragma once
#include <Arduino.h>
#include <string>

struct Claude {
  bool live = false;  // snapshots are arriving
  int total = 0, running = 0, waiting = 0;
  std::string msg, latest;  // one-line summary, newest transcript line
  uint32_t tokensToday = 0;

  std::string promptId, tool, hint;  // promptId is empty when nothing needs approval
  enum class Reply { None, Allowed, Denied } reply = Reply::None;

  std::string owner, name;
  uint16_t finished = 0;  // increments whenever a session finishes its turn
  uint32_t approved = 0, denied = 0;

  void begin(const char *defaultName);
  // Handles one JSON line. Returns the line to send back, or an empty string.
  std::string handle(const std::string &line);
  void tick();
  void drop();  // the link went away
  std::string decide(bool allow);
  bool clock(int &hour, int &minute) const;

 private:
  uint32_t lastSnap = 0, epoch = 0, epochAt = 0;
  int32_t tz = 0;
  std::string status() const;
};
