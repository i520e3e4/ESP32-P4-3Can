// Host-only. Route handlers are from the firmware. No sockets, flash or CAN.
#include "net/web_server.h"
#include <cassert>
#include <cstdio>
#include <fstream>
#include <iterator>

#ifdef NDEBUG
#error "Web tests require assertions enabled"
#endif

ConfigStore gConfig;
VehicleState gState;
TwaiBusManager gCan;
FeatureHub gFeatures;
NetManager gNet;
AppWebServer gWeb;

static WebServer& reset() {
  now_ms = 30000;
  maintenance = false;
  Preferences::db.clear();
  Preferences::failWrite = false;
  Update = {};
  ESP = {};
  gConfig = {};
  gState = {};
  gCan = {};
  gFeatures = {};
  gNet = {};
  gNet.activeMode = NET_MODE_WIFI_AP;
  gWeb = {};
  // Simulate a 1.0.10 installation. Leave the mock bus uninstalled throughout
  // the route tests. No callbacks can transmit or interact with a vehicle.
  auto& old = Preferences::db;
  old["mdl_ok"] = {1};
  old["ap_chl"] = {1};
  old["pedal"] = {1};
  old["brk_st"] = {2};
  const char ssid[] = "sample-hotspot", pass[] = "sample-network-key";
  old["ssid"].assign(ssid, ssid + sizeof(ssid));
  old["pass"].assign(pass, pass + sizeof(pass));
  assert(gConfig.begin() && gConfig.ready);
  assert(!gConfig.cfg.driveEnabled());
  gWeb.begin();
  WebServer& server = *WebServer::active;
  server.marker = "1";
  return server;
}

static void testRequestHeader() {
  auto& s = reset();
  const auto initial = Preferences::db;
  for (const char* value : {"", "0", "11"}) {
    s.marker = value;
    assert(s.request(HTTP_POST, "/api/set", {{"assist", "1"}}) == 403);
    assert(s.request(HTTP_POST, "/api/sys", {{"action", "reset"}}) == 403);
    assert(s.request(HTTP_POST, "/api/service_mode") == 403);
    assert(!maintenance && !gConfig.cfg.assist && initial == Preferences::db);
  }
  s.marker = "";
  assert(s.request(HTTP_GET, "/api/state") == 200);
  assert(s.request(HTTP_GET, "/") == 200);
  assert(s.response.headers.at("Content-Encoding") == "gzip");
  assert(s.response.headers.at("Cache-Control") == "no-store");
  assert(s.response.body.size() == WEB_UI_HTML_GZ_LEN);
  assert(!std::memcmp(s.response.body.data(), WEB_UI_HTML_GZ, WEB_UI_HTML_GZ_LEN));
  s.marker = "1";
  assert(s.request(HTTP_POST, "/api/set", {{"assist", "1"}}) == 200);
  assert(gConfig.cfg.assist);
}

static void checkOff(const AppConfig& c) {
  assert(!c.assist && !c.driveEnabled());
  assert(c.pedalMode == 1 && c.apAutoChill && c.brakeStrobeMode == 2);
  assert(!std::strcmp(c.wifiSsid, "sample-hotspot"));
  assert(!std::strcmp(c.wifiPass, "sample-network-key"));
}

static void testSettings() {
  auto& s = reset();
  auto& c = gConfig.cfg;
  const auto initial = Preferences::db;
  checkOff(c);
  assert(s.request(HTTP_GET, "/api/set", {{"assist", "1"}}) == 404);
  assert(s.request(HTTP_GET, "/api/sys", {{"action", "reset"}}) == 404);
  assert(s.request(HTTP_POST, "/api/service_mode") == 409);
  assert(s.request(HTTP_POST, "/api/set", {{"assist", "1"}, {"assist", "0"}}) == 400);
  assert(s.request(HTTP_POST, "/api/set", {{"assist", "1"}, {"pedal", "0"}}) == 400);
  for (const char* key : {"pedal", "brkMode", "apChill", "wHeat", "s0"}) {
    assert(s.request(HTTP_POST, "/api/set", {{key, "0"}}) == 400);
  }
  assert(s.request(HTTP_POST, "/api/set", {{"bPre", "1"}}) == 409);
  assert(s.request(HTTP_POST, "/api/set", {{"htOn", "1"}}) == 409);
  assert(!c.battPreheat && !c.heatOverride);
  assert(s.request(HTTP_POST, "/api/set", {{"bTgt", "99"}}) == 400);
  assert(s.request(HTTP_POST, "/api/set", {{"assist", "1x"}}) == 400);
  assert(initial == Preferences::db);
  checkOff(c);

  Preferences::failWrite = true;
  assert(s.request(HTTP_POST, "/api/set", {{"assist", "1"}}) == 503);
  assert(s.request(HTTP_POST, "/api/set", {{"bTgt", "40"}}) == 503);
  assert(!c.assist && c.battTargetC == 35 && initial == Preferences::db);
  Preferences::failWrite = false;
  assert(s.request(HTTP_POST, "/api/set", {{"assist", "1"}}) == 200);
  assert(c.driveEnabled());
  const auto enabled = Preferences::db;
  Preferences::failWrite = true;
  assert(s.request(HTTP_POST, "/api/set", {{"assist", "0"}}) == 503);
  // Even if persistence fails, the live master switch must be off immediately.
  checkOff(c);
  assert(enabled == Preferences::db);
  Preferences::failWrite = false;
  assert(s.request(HTTP_POST, "/api/set", {{"assist", "0"}}) == 200);
  assert(s.request(HTTP_POST, "/api/set", {{"bTgt", "40"}}) == 200);
  assert(s.request(HTTP_POST, "/api/set", {{"brkMode", "0"}}) == 400);
  ConfigStore restored{};
  assert(restored.begin() && restored.cfg.battTargetC == 40);
  checkOff(restored.cfg);
}

static void testState(bool printJson) {
  auto& s = reset();
  s.marker = ""; // The extra header is required for writes only.
  std::strcpy(gConfig.cfg.wifiSsid, "test\"\\网络");
  // Read-only synthetic AP observation. The master remains off and the bus is disconnected.
  const uint8_t ap[8] = {3, 0, 0, 0, 0, 12};
  gState.onStockFrame(BUS_CHASSIS, 0x399, ap, sizeof(ap), now_ms);
  assert(s.request(HTTP_GET, "/api/state") == 200);
  assert(s.response.type.find("application/json") == 0);
  assert(s.response.headers.at("Cache-Control") == "no-store");
  const auto& j = s.response.body;
  assert(j.find(gConfig.cfg.wifiPass) == String::npos);
  assert(j.find("\"pass\"") == String::npos);
  assert(j.find("\"ssid\":\"test\\\"\\\\网络\"") != String::npos);
  assert(j.find("\"apValid\":1") != String::npos);
  assert(j.find("\"ap\":1") != String::npos);
  assert(j.find("\"parkReady\":0") != String::npos);
  assert(j.find("\"assist\":0") != String::npos);
  assert(j.find("\"apRaw\":3") != String::npos);
  assert(j.find("\"noa\":0") != String::npos);
  assert(j.find("\"serviceReady\":0") != String::npos);
  assert(j.find("\"effPedal\":-1") != String::npos);
  assert(j.find("\"pedal\":1") != String::npos);
  assert(j.find("\"strobe\":0") != String::npos);
  assert(j.find("\"brkMode\":2") != String::npos);
  assert(j.find("\"bHeatValid\":0") != String::npos);
  if (printJson) std::puts(j.c_str());
  now_ms += 1001;
  assert(s.request(HTTP_GET, "/api/state") == 200);
  assert(j.find("\"apValid\":0") != String::npos);
  assert(j.find("\"ap\":0") != String::npos);
  assert(j.find("\"assist\":0") != String::npos);
}

static void testSystem() {
  auto& s = reset();
  const auto initial = Preferences::db;
  assert(s.request(HTTP_POST, "/api/sys", {{"profile", "1"}, {"profile", "2"}}) == 400);
  assert(s.request(HTTP_POST, "/api/sys", {{"pass", "12345678"}}) == 400);
  assert(s.request(HTTP_POST, "/api/sys", {{"tx0", "21"}}) == 400);
  assert(s.request(HTTP_POST, "/api/sys", {{"action", "reboot"}, {"profile", "2"}}) == 400);
  assert(s.request(HTTP_POST, "/api/sys", {{"action", "service"}}) == 400);
  assert(!maintenance && initial == Preferences::db);
  Preferences::failWrite = true;
  gConfig.cfg.heatOverride = true;
  assert(s.request(HTTP_POST, "/api/sys", {{"profile", "2"}}) == 503);
  assert(!maintenance && !gConfig.cfg.heatOverride && initial == Preferences::db);
  assert(gConfig.cfg.profile == PROFILE_LEGACY_3Y);
  now_ms += 1000;
  gWeb.tick();
  assert(!ESP.restarts);
  Preferences::failWrite = false;
  now_ms = UINT32_MAX - 300;
  assert(s.request(HTTP_POST, "/api/sys", {{"profile", "2"}}) == 200);
  assert(maintenance && gConfig.cfg.profile == PROFILE_LEGACY_3Y);
  assert(s.response.body.find("\"reboot\":true") != String::npos);
  now_ms += 699;
  gWeb.tick();
  assert(!ESP.restarts);
  ++now_ms;
  gWeb.tick();
  assert(ESP.restarts == 1);
  ConfigStore restored;
  assert(restored.begin() && restored.cfg.profile == PROFILE_JUNIPER);
  checkOff(restored.cfg);
}

#ifdef P4_BUILD_VARIANT
constexpr char otaFile[] = "test-" P4_BUILD_VARIANT ".OTA.bin";
#else
constexpr char otaFile[] = "test.OTA.bin";
#endif

// Synthetic header and compatibility markers for the mock Update API.
// This byte sequence is never written to a device.
constexpr char image[] =
    "\xe9\x03\0\0\0\0\0\0"
    "\0\0\0\0\x12\0\0\0"
    "\0\0\0\0\0\0\0\x01"
    "................................" FW_NAME
#ifdef P4_BUILD_VARIANT
    "\0P4_TARGET=" P4_BUILD_VARIANT
#endif
    ;
static_assert(sizeof(image) >= 64 && image[56] == 'E');

static void testOta() {
  auto& s = reset();
  for (const char* value : {"", "0", "11"}) {
    s.marker = value;
    s.chunk(UPLOAD_FILE_START, otaFile);
    assert(s.request(HTTP_POST, "/api/ota") == 403);
    assert(!maintenance && !Update.begins);
  }
  s.marker = "1";
  s.chunk(UPLOAD_FILE_START, "full.FULLFLASH.merged.bin");
  assert(s.request(HTTP_POST, "/api/ota") == 400);
  s.chunk(UPLOAD_FILE_START, otaFile, "wrong");
  assert(s.request(HTTP_POST, "/api/ota") == 400);
#ifdef P4_BUILD_VARIANT
  s.chunk(UPLOAD_FILE_START, "wrong-board.OTA.bin");
  assert(s.request(HTTP_POST, "/api/ota") == 400);
#endif
  assert(!Update.begins && !maintenance);
  for (int mode = 0; mode < 6; ++mode) {
    Update = {};
    Update.beginOk = mode != 0;
    Update.writeOk = mode != 1;
    Update.endOk = mode != 2;
    gConfig.cfg.heatOverride = gConfig.cfg.battPreheat = true;
    s.chunk(UPLOAD_FILE_START, otaFile);
    assert(!gConfig.cfg.heatOverride && !gConfig.cfg.battPreheat);
    if (mode > 0) assert(maintenance);
    if (mode == 1 || mode == 2) {
      s.stream(otaFile, image, sizeof(image));
      s.chunk(UPLOAD_FILE_END, otaFile);
    }
    if (mode == 3) s.chunk(UPLOAD_FILE_ABORTED, otaFile);
    if (mode == 4) {
      now_ms += 15001;
      gWeb.tick();
    }
    // Mode 5 reaches the completion callback without an upload end event.
    assert(s.request(HTTP_POST, "/api/ota") == 400);
    assert(!maintenance && Update.aborts == 1);
    assert(Update.finishes == (mode == 2 ? 1u : 0u));
    now_ms += 1000;
    gWeb.tick();
    assert(!ESP.restarts);
  }
  for (int mode = 0; mode < 8; ++mode) {
    Update = {};
    char bad[sizeof(image)];
    std::memcpy(bad, image, sizeof(image));
    switch (mode) {
      case 0: bad[0] = 0; break;
      case 1: bad[1] = 0; break;
      case 2: bad[1] = 17; break;
      case 3: bad[12] = 0; break;
      case 4: bad[13] = 1; break;
      case 5: bad[23] = 0; break;
    }
    s.chunk(UPLOAD_FILE_START, otaFile);
    s.stream(otaFile, bad, mode == 6 ? 63 : sizeof(bad));
    if (mode == 7) --s.upload().totalSize;
    s.chunk(UPLOAD_FILE_END, otaFile);
    assert(s.request(HTTP_POST, "/api/ota") == 400);
    assert(!maintenance && !Update.finishes && Update.aborts == 1);
    if (mode < 6) assert(!Update.bytes);
  }
  Update = {};
  s.chunk(UPLOAD_FILE_START, otaFile);
  // Split inside the third header block, then fill to the exact capacity.
  s.stream(otaFile, image, 21);
  assert(!Update.bytes);
  s.stream(otaFile, image + 21, sizeof(image) - 21);
  constexpr size_t capacity = 0x300000;
  const std::string padding(capacity - sizeof(image), '\0');
  s.stream(otaFile, padding.data(), padding.size());
  assert(maintenance && Update.bytes == capacity);
  s.stream(otaFile, image, 1);
  s.chunk(UPLOAD_FILE_END, otaFile);
  assert(s.request(HTTP_POST, "/api/ota") == 400);
  assert(!maintenance && !Update.finishes && Update.aborts == 1 && Update.bytes == capacity);
#ifdef P4_BUILD_VARIANT
  // Correct filename alone is insufficient. Reject mismatched tags and
  // missing terminators, including after a previously matching upload.
  for (int mode = 0; mode < 3; ++mode) {
    Update = {};
    char bad[sizeof(image)];
    std::memcpy(bad, image, sizeof(image));
    if (mode == 0) bad[56] = 'X';
    if (mode == 1) bad[sizeof(bad) - 2] ^= 1;
    s.chunk(UPLOAD_FILE_START, otaFile);
    s.stream(otaFile, bad, sizeof(bad) - (mode == 2 ? 1 : 0));
    s.chunk(UPLOAD_FILE_END, otaFile);
    assert(s.request(HTTP_POST, "/api/ota") == 400);
    assert(!maintenance && !Update.finishes && Update.aborts == 1);
  }
#endif
  Update = {};
  s.chunk(UPLOAD_FILE_START, otaFile);
  // The 8-byte buffer splits both the project and the board strings.
  s.stream(otaFile, image, sizeof(image));
  s.chunk(UPLOAD_FILE_END, otaFile);
  assert(s.request(HTTP_POST, "/api/ota") == 200);
  assert(maintenance && Update.finishes == 1 && Update.bytes == sizeof(image) && !Update.aborts);
  now_ms += 700;
  gWeb.tick();
  assert(ESP.restarts == 1);
}

int main(int argc, char** argv) {
  if (argc == 3 && !std::strcmp(argv[1],"--image")) {
    auto& s = reset();
    std::ifstream file(argv[2],std::ios::binary);
    assert(file);
    std::string data{std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};
    s.chunk(UPLOAD_FILE_START,argv[2]);
    s.stream(argv[2],data.data(),data.size());
    s.chunk(UPLOAD_FILE_END,argv[2]);
    assert(s.request(HTTP_POST, "/api/ota")==200 && maintenance);
    assert(Update.received==data && Update.finishes==1);
    for (const auto& port : ports) assert(port.tx.empty());
    std::puts("PASS  built OTA bytes passed through the real handler into a mock updater unchanged");
    return 0;
  }
  const bool printJson = argc == 2 && std::strcmp(argv[1], "--state-json") == 0;
  testRequestHeader();
  testSettings();
  testState(printJson);
  testSystem();
  testOta();
  for (auto& port : ports) assert(port.tx.empty());
  if (!printJson) std::puts("Web routes passed: request header, disconnected state, preferences, AP status, reboot and mock OTA.");
}
