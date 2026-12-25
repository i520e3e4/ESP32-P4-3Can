// Host-only, using the in-memory Preferences database. No transport or vehicle dependencies.
#include <Preferences.h>
#include <cassert>
#include <cstdio>
#include <cstring>

#ifdef NDEBUG
#error "Migration tests require assertions enabled"
#endif

// Add failure injection locally without changing shared stubs or the storage implementation.
struct TestPreferences : Preferences {
  inline static bool failOpen = false, shortRead = false;
  bool begin(const char* ns, bool readOnly) {
    assert(!std::strcmp(ns, "p4_3can"));
    return !failOpen && Preferences::begin(ns, readOnly);
  }
  size_t getBytes(const char* key, void* dst, size_t n) {
    const size_t read = Preferences::getBytes(key, dst, n);
    return shortRead && read ? read - 1 : read;
  }
};
#define Preferences TestPreferences
#include "core/config_store.h"
#undef Preferences

static auto& db = Preferences::db;

static void reset() {
  db.clear();
  Preferences::failWrite = TestPreferences::failOpen = TestPreferences::shortRead = false;
}

static void putText(const char* key, const char* text) {
  db[key].assign(text, text + std::strlen(text) + 1);
}

static void seedLegacy() {
  db["profile"] = {PROFILE_HIGHLAND_STALKLESS};
  db["mdl_ok"] = {1};
  db["skin"] = {2};
  db["tx0"] = {22};
  db["tx1"] = {20};
  putText("ssid", "test-legacy");
  putText("pass", "sample-legacy");
  db["wf_hid"] = {1};
  db["nag"] = {1};
  db["blinker"] = {1};
  db["cont_ap"] = {1};
  db["tl_hwy"] = {0};
  db["ap_tier"] = {3};
  db["sum85"] = {1};
  db["ht_on"] = {1};
  db["wh_heat"] = {2};
  db["sh_0"] = {3};
  db["sh_4"] = {0xff};
  db["bat_t"] = {41};
  db["brk_st"] = {1};
}

static void checkLegacy(const AppConfig& c) {
  assert(c.profile == PROFILE_HIGHLAND_STALKLESS && c.modelConfirmed && c.carSkin == 2);
  assert(c.canTx[0] == 22 && c.canTx[1] == 20);
  assert(!std::strcmp(c.wifiSsid, "test-legacy") && !std::strcmp(c.wifiPass, "sample-legacy"));
  assert(c.wifiHidden && c.battTargetC == 41);
  assert(c.wheelHeat == 2 && c.seatHeat[0] == 3 && c.seatHeat[4] == -1);
  assert(c.nagKiller && c.autoBlinker && c.continuousAp && c.brakeStrobeMode == 1);
  assert(!c.tlsscHighwayBlock);
  assert(!c.assist && !c.driveEnabled());
  assert(!c.apTierMode && !c.summon85m && !c.battPreheat && !c.heatOverride);
}

static void testLegacy() {
  reset();
  ConfigStore empty{};
  assert(empty.begin() && empty.ready && !empty.cfg.assist && !empty.cfg.driveEnabled());

  reset();
  seedLegacy();
  ConfigStore migrated{};
  assert(migrated.begin() && migrated.ready);
  checkLegacy(migrated.cfg);
  assert(db.count("settings3") == 1);
  // Older keys must not overwrite the current record after migration.
  putText("ssid", "obsolete");
  db["blinker"] = {0};
  ConfigStore restarted{};
  assert(restarted.begin());
  checkLegacy(restarted.cfg);

  AppConfig next = restarted.cfg;
  next.assist = 1;
  assert(next.driveEnabled() && restarted.save(next));
  ConfigStore enabled{};
  assert(enabled.begin() && enabled.cfg.driveEnabled());
  next = enabled.cfg;
  next.assist = 0;
  assert(!next.driveEnabled());
  next.battPreheat = next.heatOverride = 1;
  assert(enabled.save(next));
  ConfigStore disabled{};
  assert(disabled.begin());
  checkLegacy(disabled.cfg);
  next.modelConfirmed = 0;
  next.assist = 1;
  assert(!next.driveEnabled() && !disabled.save(next));
}

// Fixed byte offsets from the 1.1.0 storage format. The fixture does not depend
// on how the current firmware chooses to declare the old structure.
static void seedV2(unsigned alerts) {
  static_assert(sizeof(ConfigStore::SettingsV2) == 83);
  auto& raw = db["settings2"];
  raw.assign(83, 0);
  const uint8_t hardware[] = {2, PROFILE_JUNIPER, 1, 3, 26, 22, 20, 27, 23, 21};
  std::memcpy(raw.data(), hardware, sizeof(hardware));
  constexpr char ssid[] = "test-v2-热点", pass[] = "sample-v2-network";
  std::memcpy(raw.data() + 10, ssid, sizeof(ssid));
  std::memcpy(raw.data() + 43, pass, sizeof(pass));
  raw[76] = 1; // Hidden hotspot
  raw[77] = 1; // Generated initial password
  for (unsigned i = 0; i < 4; ++i) raw[78 + i] = (alerts >> i) & 1;
  raw[82] = 38;
}

static void checkV2(const AppConfig& c) {
  assert(c.profile == PROFILE_JUNIPER && c.modelConfirmed && c.carSkin == 3);
  assert(c.canTx[0] == 26 && c.canRx[0] == 27 && c.canTx[2] == 20 && c.canRx[2] == 21);
  assert(!std::strcmp(c.wifiSsid, "test-v2-热点") && !std::strcmp(c.wifiPass, "sample-v2-network"));
  assert(c.initialPassword && c.wifiHidden && c.battTargetC == 38);
  assert(!c.assist && !c.driveEnabled());
  assert(!c.nagKiller && !c.autoBlinker && !c.continuousAp && !c.dmsSuppress);
  assert(!c.apTierMode && !c.fsdViz && !c.summon85m && !c.apAutoChill);
  assert(!c.brakeStrobeMode && c.pedalMode == -1);
  assert(!c.heatConfigUnlock && !c.heatOverride && !c.battPreheat);
}

static void testV2() {
  for (unsigned flags = 0; flags < 16; ++flags) {
    reset();
    seedLegacy(); // Partial cleanup may have left pre-1.1.0 actions behind.
    putText("ssid", "older-network");
    putText("pass", "older-sample");
    db["profile"] = {PROFILE_LEGACY_3Y};
    db["bat_t"] = {26};
    seedV2(flags);
    ConfigStore migrated{};
    assert(migrated.begin());
    checkV2(migrated.cfg);
    ConfigStore restarted{};
    assert(restarted.begin());
    checkV2(restarted.cfg);
  }
}

static void testFailures() {
  reset();
  seedLegacy();
  const auto original = db;
  ConfigStore store{};
  TestPreferences::failOpen = true;
  assert(!store.begin() && !store.ready && db == original);
  TestPreferences::failOpen = false;
  Preferences::failWrite = true;
  assert(!store.begin() && !store.ready && db == original);
  Preferences::failWrite = false;
  assert(store.begin());
  checkLegacy(store.cfg);
  const auto migrated = db;
  AppConfig changed = store.cfg;
  changed.battTargetC = 27;
  Preferences::failWrite = true;
  assert(!store.save(changed) && db == migrated);
  Preferences::failWrite = false;
  TestPreferences::shortRead = true;
  assert(!store.begin() && !store.ready && db == migrated);
  TestPreferences::shortRead = false;
  assert(store.begin());
  TestPreferences::shortRead = true;
  // The simulated write can succeed, but a partial verification must report failure.
  assert(!store.save(changed) && store.cfg.battTargetC == 41);
  TestPreferences::shortRead = false;
  db["settings3"].pop_back();
  const auto truncated = db;
  assert(!store.begin() && !store.ready && db == truncated);

  for (int mode = 0; mode < 5; ++mode) {
    reset();
    seedV2(15);
    auto& raw = db.at("settings2");
    if (mode == 0) raw.resize(82);
    if (mode == 1) raw[0] = 99;
    if (mode == 2) raw[75] = 'x'; // Missing terminator in the reserved final byte
    if (mode == 3) TestPreferences::shortRead = true;
    if (mode == 4) Preferences::failWrite = true;
    const auto before = db;
    assert(!store.begin() && !store.ready && db == before);
  }
}

int main() {
  testLegacy();
  testV2();
  testFailures();
  std::puts("Configuration migration passed for 1.0.10, 16 legacy alert combinations, restart and storage faults.");
}
