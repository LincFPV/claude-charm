#include "link.h"
#include <NimBLEDevice.h>
#include <freertos/stream_buffer.h>

static constexpr char UUID_SVC[] = "6e400001-b5a3-f393-e0a9-e50e24dcca9e";
static constexpr char UUID_RX[] = "6e400002-b5a3-f393-e0a9-e50e24dcca9e";
static constexpr char UUID_TX[] = "6e400003-b5a3-f393-e0a9-e50e24dcca9e";
static constexpr size_t MAX_LINE = 5000;           // turn events go up to 4 KB
static constexpr uint32_t PAIR_TIMEOUT_MS = 60000;  // don't let a stranger hold the only slot

static NimBLEServer *server;
static NimBLECharacteristic *tx;
static StreamBufferHandle_t rx;
static volatile bool connected = false, secure = false;
static volatile uint32_t passkey = 0, connectedAt = 0, calmAt = 0;
static volatile uint16_t handle = 0, mtu = 23;
static volatile bool resetLine = false;

// The last few connection events, readable over USB after the fact.
static char events[14][48];
static uint32_t eventAt[14], eventCount = 0;
static void note(const char *fmt, ...) {
  const uint32_t i = eventCount++ % 14;
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(events[i], sizeof events[i], fmt, ap);
  va_end(ap);
  eventAt[i] = millis();
}

void linkDiag(Print &o) {
  if (connected) {
    const NimBLEConnInfo c = server->getPeerInfoByHandle(handle);
    o.printf("ble link interval %.1f ms, may skip %u\n", c.getConnInterval() * 1.25f, c.getConnLatency());
  }
  for (uint32_t i = eventCount > 14 ? eventCount - 14 : 0; i < eventCount; i++)
    o.printf("ble %7.1fs ago  %s\n", (millis() - eventAt[i % 14]) / 1000.0f, events[i % 14]);
}

struct ServerCb : NimBLEServerCallbacks {
  void onConnect(NimBLEServer *s, NimBLEConnInfo &c) override {
    handle = c.getConnHandle();
    mtu = c.getMTU();
    connectedAt = millis();
    secure = c.isEncrypted();
    connected = true;
    note("connected%s", secure ? ", encrypted" : "");
  }
  void onDisconnect(NimBLEServer *, NimBLEConnInfo &, int reason) override {
    connected = false;
    secure = false;
    calmAt = 0;
    resetLine = true;  // not on connect: that callback can arrive after the first data
    passkey = 0;
    note("disconnected, reason 0x%x", reason);
  }
  void onMTUChange(uint16_t m, NimBLEConnInfo &) override { mtu = m; }
  uint32_t onPassKeyDisplay() override {
    passkey = 100000 + esp_random() % 900000;
    connectedAt = millis();  // full time to type it
    note("showing pairing code");
    return passkey;
  }
  void onAuthenticationComplete(NimBLEConnInfo &c) override {
    passkey = 0;
    secure = c.isEncrypted();
    note("%s, bonded %d, authenticated %d", secure ? "encrypted" : "pairing failed", c.isBonded(), c.isAuthenticated());
    if (secure) calmAt = millis() + 8000;
    else server->disconnect(c.getConnHandle());
  }
} serverCb;

struct TxCb : NimBLECharacteristicCallbacks {
  void onSubscribe(NimBLECharacteristic *, NimBLEConnInfo &c, uint16_t v) override {
    note("notifications %s%s", v ? "on" : "off", c.isEncrypted() ? "" : " (not encrypted)");
  }
} txCb;

struct RxCb : NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic *ch, NimBLEConnInfo &c) override {
    if (!c.isEncrypted()) return;
    secure = true;
    const NimBLEAttValue v = ch->getValue();
    xStreamBufferSend(rx, v.data(), v.size(), pdMS_TO_TICKS(100));
  }
} rxCb;

extern "C" void ble_gatts_set_clt_cfg_perm_flags(uint8_t flags);

void linkBegin(const char *name) {
  rx = xStreamBufferCreate(8192, 1);
  NimBLEDevice::init(name);
  NimBLEDevice::setMTU(517);
  // Subscribing must need pairing too: that refusal is what makes the desktop app ask for the code.
  // It has to be "insufficient authentication" (5). Without Secure-Connections-only mode the stack
  // answers 15 to a computer it still has an old key for, and Chromium will not pair on that.
  ble_gatts_set_clt_cfg_perm_flags(BLE_ATT_F_READ | BLE_ATT_F_WRITE | BLE_ATT_F_WRITE_ENC | BLE_ATT_F_WRITE_AUTHEN);
  ble_hs_cfg.sm_sc_only = 1;
  NimBLEDevice::setPower(3);
  NimBLEDevice::setSecurityAuth(true, true, true);  // bond, MITM, LE Secure Connections
  NimBLEDevice::setSecurityIOCap(BLE_HS_IO_DISPLAY_ONLY);
  NimBLEDevice::setSecurityInitKey(BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID);
  NimBLEDevice::setSecurityRespKey(BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID);

  server = NimBLEDevice::createServer();
  server->setCallbacks(&serverCb, false);
  server->advertiseOnDisconnect(true);
  NimBLEService *svc = server->createService(UUID_SVC);
  tx = svc->createCharacteristic(UUID_TX, NIMBLE_PROPERTY::NOTIFY);  // only used once encrypted
  tx->setCallbacks(&txCb);
  NimBLECharacteristic *in = svc->createCharacteristic(
      UUID_RX, NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR | NIMBLE_PROPERTY::WRITE_ENC | NIMBLE_PROPERTY::WRITE_AUTHEN,
      512);
  in->setCallbacks(&rxCb);

  NimBLEAdvertising *adv = NimBLEDevice::getAdvertising();
  adv->addServiceUUID(UUID_SVC);
  adv->enableScanResponse(true);
  adv->setName(name);
  adv->setMinInterval(320);  // 200-300 ms: found quickly, still cheap
  adv->setMaxInterval(480);
  adv->start();
}

void linkTick() {
  // Pairing with a code takes dozens of round trips, so the link stays at full speed until the
  // desktop has settled in (5 s instead of 16). Then: 30-60 ms, may skip 4, easy on the battery.
  if (connected && secure && calmAt && (int32_t)(millis() - calmAt) > 0) {
    calmAt = 0;
    server->updateConnParams(handle, 24, 48, 4, 500);
  }
  if (connected && !secure && millis() - connectedAt > PAIR_TIMEOUT_MS) {
    connectedAt = millis();
    note("not paired in time");
    server->disconnect(handle);
  }
}

bool linkConnected() { return connected; }
bool linkSecure() { return connected && secure; }
uint32_t linkPasskey() { return passkey; }

bool linkReadLine(std::string &line) {
  static std::string acc;
  static bool skip = false;
  if (resetLine) {
    resetLine = false;
    acc.clear();
    skip = false;
  }
  char c;
  while (xStreamBufferReceive(rx, &c, 1, 0) == 1) {
    if (c == '\n') {
      const bool good = !skip && !acc.empty();
      if (good) line.swap(acc);
      acc.clear();
      skip = false;
      if (good) return true;
    } else if (!skip) {
      acc += c;
      if (acc.size() > MAX_LINE) skip = true, acc.clear();
    }
  }
  return false;
}

void linkSend(const std::string &json) {
  if (!linkSecure()) return;
  const std::string s = json + "\n";
  const size_t step = mtu > 23 ? mtu - 3 : 20;
  for (size_t i = 0; i < s.size(); i += step) {
    const size_t n = min(step, s.size() - i);
    for (int tries = 0; tries < 20 && !tx->notify((const uint8_t *)s.data() + i, n, handle); tries++) delay(5);
  }
}

void linkForget() {
  NimBLEDevice::deleteAllBonds();
  if (connected) server->disconnect(handle);
}
