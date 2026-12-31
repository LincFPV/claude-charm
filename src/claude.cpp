#include "claude.h"
#include <ArduinoJson.h>
#include <Preferences.h>
#include "board.h"
#include "link.h"

static Preferences prefs;

// The display fonts are ASCII only. Keep common punctuation, replace the rest.
static std::string ascii(const char *s, size_t cap) {
  std::string out;
  for (const uint8_t *p = (const uint8_t *)(s ? s : ""); *p && out.size() < cap;) {
    uint32_t c = *p++;
    int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
    if (more) c &= 0x3F >> more;
    while (more-- && (*p & 0xC0) == 0x80) c = c << 6 | (*p++ & 0x3F);
    if (c == '\n' || c == '\t') c = ' ';
    if (c >= 32 && c < 127) out += (char)c;
    else if (c == 0x2018 || c == 0x2019) out += '\'';
    else if (c == 0x201C || c == 0x201D) out += '"';
    else if (c == 0x2013 || c == 0x2014) out += '-';
    else if (c == 0x2026) out += "...";
    else if (c == 0x2192) out += "->";
    else if (c == 0xB7 || c == 0x2022) out += '*';
    else if (c >= 0xA0 && c < 0xFE00) out += '?';
  }
  return out;
}

void Claude::begin(const char *defaultName) {
  prefs.begin("charm");
  name = prefs.getString("name", defaultName).c_str();
  owner = prefs.getString("owner", "").c_str();
  approved = prefs.getUInt("appr");
  denied = prefs.getUInt("deny");
}

std::string Claude::status() const {
  JsonDocument d;
  d["ack"] = "status";
  d["ok"] = true;
  JsonObject o = d["data"].to<JsonObject>();
  o["name"] = name;
  o["sec"] = linkSecure();
  const Battery b = batteryRead();
  o["bat"]["pct"] = b.pct;
  o["bat"]["mV"] = b.mv;
  o["bat"]["usb"] = b.usb;
  o["sys"]["up"] = millis() / 1000;
  o["sys"]["heap"] = ESP.getFreeHeap();
  o["stats"]["appr"] = approved;
  o["stats"]["deny"] = denied;
  std::string out;
  serializeJson(d, out);
  return out;
}

static std::string ack(const char *cmd, bool ok) {
  JsonDocument d;
  d["ack"] = cmd;
  d["ok"] = ok;
  d["n"] = 0;
  std::string out;
  serializeJson(d, out);
  return out;
}

std::string Claude::handle(const std::string &line) {
  static JsonDocument filter;
  if (filter.isNull())
    for (const char *k : {"total", "running", "waiting", "msg", "entries", "tokens_today", "prompt", "time", "cmd", "name", "evt"})
      filter[k] = true;

  JsonDocument d;
  if (deserializeJson(d, line, DeserializationOption::Filter(filter))) return "";

  if (d["total"].is<int>()) {
    const int before = running + waiting;
    const bool was = live;
    total = d["total"] | 0;
    running = d["running"] | 0;
    waiting = d["waiting"] | 0;
    msg = ascii(d["msg"] | "", 60);
    latest = ascii(d["entries"][0] | "", 80);
    tokensToday = d["tokens_today"] | tokensToday;
    if (was && running + waiting < before) finished++;

    const char *id = d["prompt"]["id"] | "";
    if (promptId != id) {
      promptId = id;
      reply = Reply::None;
    }
    tool = ascii(d["prompt"]["tool"] | "", 40);
    hint = ascii(d["prompt"]["hint"] | "", 400);
    live = true;
    lastSnap = millis();
    return "";
  }

  if (d["time"].is<JsonArray>()) {
    epoch = d["time"][0] | 0u;
    tz = d["time"][1] | 0;
    epochAt = millis();
    return "";
  }

  const char *cmd = d["cmd"] | "";
  if (!strcmp(cmd, "status")) return status();
  if (!strcmp(cmd, "name")) {
    name = ascii(d["name"] | "", 20);
    prefs.putString("name", name.c_str());
    return ack(cmd, true);
  }
  if (!strcmp(cmd, "owner")) {
    owner = ascii(d["name"] | "", 20);
    prefs.putString("owner", owner.c_str());
    return ack(cmd, true);
  }
  // "unpair" is finished off by the caller, after the ack has gone out. Folder pushes
  // (char_begin) are not supported; the desktop expects no ack in that case.
  if (!strcmp(cmd, "unpair")) return ack(cmd, true);
  return "";
}

void Claude::drop() {
  live = false;
  total = running = waiting = 0;
  promptId.clear();
  msg.clear();
  latest.clear();
}

void Claude::tick() {
  if (live && millis() - lastSnap > 32000) drop();
}

std::string Claude::decide(bool allow) {
  if (promptId.empty() || reply != Reply::None) return "";
  reply = allow ? Reply::Allowed : Reply::Denied;
  if (allow) prefs.putUInt("appr", ++approved);
  else prefs.putUInt("deny", ++denied);
  JsonDocument d;
  d["cmd"] = "permission";
  d["id"] = promptId;
  d["decision"] = allow ? "once" : "deny";
  std::string out;
  serializeJson(d, out);
  return out;
}

bool Claude::clock(int &h, int &m) const {
  if (!epoch) return false;
  const uint32_t t = epoch + tz + (millis() - epochAt) / 1000;
  h = t / 3600 % 24;
  m = t / 60 % 60;
  return true;
}
