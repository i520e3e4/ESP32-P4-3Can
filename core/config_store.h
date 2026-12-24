#pragma once
#include <Arduino.h>
#include <Preferences.h>
#include "board_config.h"

// Pre-sleep stock CAN frame snapshot for instant sub-millisecond override on cold boot
struct CanSnapshotBlob {
  uint32_t magic;
  uint8_t  f331[8];
  uint8_t  f331Dlc;
  uint8_t  f3FD0[8];
  uint8_t  f3FD0Valid;
  uint8_t  f3FD1[8];
  uint8_t  f3FD1Valid;
  uint8_t  f294[8];
  uint8_t  f294Valid;
  uint8_t  f273[8];
  uint8_t  f273Valid;
};

static constexpr uint32_t SNAPSHOT_MAGIC = 0x3343414EUL; // "3CAN"

struct AppConfig {
  // Hardware & network
  uint8_t profile;
  bool    modelConfirmed;  // First-boot onboarding gate: must confirm vehicle profile once
  uint8_t carSkin;         // 0: 3, 1: Y, 2: S, 3: X
  int8_t  canTx[BUS_COUNT];
  int8_t  canRx[BUS_COUNT];
  char    wifiSsid[33];
  char    wifiPass[33];
  bool    wifiHidden;

  // Driving & Lane Assist
  bool    nagKiller;
  bool    autoBlinker;
  bool    continuousAp;
  bool    dmsSuppress;
  uint8_t apTierMode;      // 0: Stock, 1: Traffic Light, 2: 2+2 Nav, 3: 3+3 Full
  bool    tlsscHighwayBlock; // Pause TLSSC on controlled-access highways (0x238)
  bool    tlsscNoaBlock;     // Pause TLSSC during NOA (0x399 apState == 5)
  bool    fastBootRestore; // Restore pre-sleep CAN snapshot immediately on wake-up
  bool    fsdViz;
  bool    fsdVizPauseOnAp;
  bool    summon85m;

  // Cabin, Thermal & Powertrain
  bool    heatOverride;    // Master enable for custom wheel/seat heating overrides
  int8_t  wheelHeat;       // -1: Stock, 0: Off, 1: Auto, 2: Lvl1, 3: Lvl2
  int8_t  seatHeat[5];     // FL, FR, RL, RC, RR: -1: Stock, 0..3: Off..Lvl3
  bool    heatConfigUnlock;
  bool    battPreheat;     // Runtime only (resets to false on power-up)
  uint8_t battTargetC;     // 25..45 degC
  int8_t  pedalMode;       // -1: Stock, 0: Chill, 1: Standard, 2: Sport
  bool    apAutoChill;
  uint8_t brakeStrobeMode; // 0: Off, 1: Hard Brake, 2: Sensitive

  void setDefaults() {
    profile        = PROFILE_LEGACY_3Y;
    modelConfirmed = false;
    carSkin        = 1; // Default: Y exterior
    for (uint8_t i = 0; i < BUS_COUNT; ++i) {
      canTx[i] = DEFAULT_CAN_TX[i];
      canRx[i] = DEFAULT_CAN_RX[i];
    }
    strlcpy(wifiSsid, "ESP32-P4-3CAN", sizeof(wifiSsid));
    strlcpy(wifiPass, "12345678", sizeof(wifiPass));
    wifiHidden = false;

    nagKiller       = false;
    autoBlinker     = false;
    continuousAp    = false;
    dmsSuppress     = false;
    apTierMode        = 0;
    tlsscHighwayBlock = true;
    tlsscNoaBlock     = true;
    fastBootRestore   = true;
    fsdViz          = false;
    fsdVizPauseOnAp = true;
    summon85m       = false;

    heatOverride = false;
    wheelHeat = -1;
    for (int i = 0; i < 5; ++i) seatHeat[i] = -1;
    heatConfigUnlock = false;
    battPreheat      = false;
    battTargetC      = 35;
    pedalMode        = -1;
    apAutoChill      = false;
    brakeStrobeMode  = 0;
  }
};

class ConfigStore {
public:
  AppConfig       cfg;
  CanSnapshotBlob savedSnap = {};

  void begin() {
    cfg.setDefaults();
    memset(&savedSnap, 0, sizeof(savedSnap));

    Preferences p;
    if (!p.begin("p4_3can", true)) return;

    cfg.profile = p.getUChar("profile", cfg.profile);
    if (cfg.profile >= PROFILE_COUNT) cfg.profile = PROFILE_LEGACY_3Y;
    cfg.modelConfirmed = p.getBool("mdl_ok", false);
    cfg.carSkin = p.getUChar("skin", cfg.carSkin);
    if (cfg.carSkin > 3) cfg.carSkin = 1;

    cfg.canTx[0] = p.getChar("tx0", cfg.canTx[0]);
    cfg.canRx[0] = p.getChar("rx0", cfg.canRx[0]);
    cfg.canTx[1] = p.getChar("tx1", cfg.canTx[1]);
    cfg.canRx[1] = p.getChar("rx1", cfg.canRx[1]);
    cfg.canTx[2] = p.getChar("tx2", cfg.canTx[2]);
    cfg.canRx[2] = p.getChar("rx2", cfg.canRx[2]);

    String ssid = p.getString("ssid", cfg.wifiSsid);
    String pass = p.getString("pass", cfg.wifiPass);
    if (ssid.length() > 0) strlcpy(cfg.wifiSsid, ssid.c_str(), sizeof(cfg.wifiSsid));
    if (pass.length() >= 8 || pass.length() == 0) strlcpy(cfg.wifiPass, pass.c_str(), sizeof(cfg.wifiPass));
    cfg.wifiHidden = p.getBool("wf_hid", cfg.wifiHidden);

    cfg.nagKiller       = p.getBool("nag", cfg.nagKiller);
    cfg.autoBlinker     = p.getBool("blinker", cfg.autoBlinker);
    cfg.continuousAp    = p.getBool("cont_ap", cfg.continuousAp);
    cfg.dmsSuppress     = p.getBool("dms_off", cfg.dmsSuppress);
    cfg.apTierMode        = p.getUChar("ap_tier", cfg.apTierMode);
    cfg.tlsscHighwayBlock = p.getBool("tl_hwy", cfg.tlsscHighwayBlock);
    cfg.tlsscNoaBlock     = p.getBool("tl_noa", cfg.tlsscNoaBlock);
    cfg.fastBootRestore   = p.getBool("fb_rst", cfg.fastBootRestore);
    cfg.fsdViz          = p.getBool("fsd_viz", cfg.fsdViz);
    cfg.fsdVizPauseOnAp = p.getBool("viz_pau", cfg.fsdVizPauseOnAp);
    cfg.summon85m       = p.getBool("sum85", cfg.summon85m);

    cfg.heatOverride = p.getBool("ht_on", cfg.heatOverride);
    cfg.wheelHeat = p.getChar("wh_heat", cfg.wheelHeat);
    for (int i = 0; i < 5; ++i) {
      char key[8];
      snprintf(key, sizeof(key), "sh_%d", i);
      cfg.seatHeat[i] = p.getChar(key, cfg.seatHeat[i]);
    }
    cfg.heatConfigUnlock = p.getBool("ht_unl", cfg.heatConfigUnlock);
    cfg.battPreheat      = false;
    cfg.battTargetC      = constrain(p.getUChar("bat_t", 35), 25, 45);
    cfg.pedalMode        = p.getChar("pedal", cfg.pedalMode);
    cfg.apAutoChill      = p.getBool("ap_chl", cfg.apAutoChill);
    cfg.brakeStrobeMode  = p.getUChar("brk_st", cfg.brakeStrobeMode);

    if (p.getBytesLength("snap_v1") == sizeof(CanSnapshotBlob)) {
      CanSnapshotBlob tmp = {};
      p.getBytes("snap_v1", &tmp, sizeof(CanSnapshotBlob));
      if (tmp.magic == SNAPSHOT_MAGIC) {
        savedSnap = tmp;
      }
    }

    p.end();
  }

  bool hasValidSnapshot() const {
    return savedSnap.magic == SNAPSHOT_MAGIC &&
           (savedSnap.f331Dlc >= 6 || savedSnap.f3FD0Valid || savedSnap.f3FD1Valid);
  }

  // Persist snapshot only when content actually differs from NVS copy (prevents flash wear)
  bool saveSnapshotIfChanged(const CanSnapshotBlob& nextSnap) {
    if (nextSnap.magic != SNAPSHOT_MAGIC) return false;
    if (memcmp(&nextSnap, &savedSnap, sizeof(CanSnapshotBlob)) == 0) return false;

    Preferences p;
    if (!p.begin("p4_3can", false)) return false;
    p.putBytes("snap_v1", &nextSnap, sizeof(CanSnapshotBlob));
    p.end();
    savedSnap = nextSnap;
    return true;
  }

  void clearSnapshot() {
    memset(&savedSnap, 0, sizeof(savedSnap));
    Preferences p;
    if (p.begin("p4_3can", false)) {
      p.remove("snap_v1");
      p.end();
    }
  }

  void save() {
    Preferences p;
    if (!p.begin("p4_3can", false)) return;

    p.putUChar("profile", cfg.profile);
    p.putBool("mdl_ok", cfg.modelConfirmed);
    p.putUChar("skin", cfg.carSkin);
    p.putChar("tx0", cfg.canTx[0]);
    p.putChar("rx0", cfg.canRx[0]);
    p.putChar("tx1", cfg.canTx[1]);
    p.putChar("rx1", cfg.canRx[1]);
    p.putChar("tx2", cfg.canTx[2]);
    p.putChar("rx2", cfg.canRx[2]);

    p.putString("ssid", cfg.wifiSsid);
    p.putString("pass", cfg.wifiPass);
    p.putBool("wf_hid", cfg.wifiHidden);

    p.putBool("nag", cfg.nagKiller);
    p.putBool("blinker", cfg.autoBlinker);
    p.putBool("cont_ap", cfg.continuousAp);
    p.putBool("dms_off", cfg.dmsSuppress);
    p.putUChar("ap_tier", cfg.apTierMode);
    p.putBool("tl_hwy", cfg.tlsscHighwayBlock);
    p.putBool("tl_noa", cfg.tlsscNoaBlock);
    p.putBool("fb_rst", cfg.fastBootRestore);
    p.putBool("fsd_viz", cfg.fsdViz);
    p.putBool("viz_pau", cfg.fsdVizPauseOnAp);
    p.putBool("sum85", cfg.summon85m);

    p.putBool("ht_on", cfg.heatOverride);
    p.putChar("wh_heat", cfg.wheelHeat);
    for (int i = 0; i < 5; ++i) {
      char key[8];
      snprintf(key, sizeof(key), "sh_%d", i);
      p.putChar(key, cfg.seatHeat[i]);
    }
    p.putBool("ht_unl", cfg.heatConfigUnlock);
    p.putUChar("bat_t", cfg.battTargetC);
    p.putChar("pedal", cfg.pedalMode);
    p.putBool("ap_chl", cfg.apAutoChill);
    p.putUChar("brk_st", cfg.brakeStrobeMode);

    p.end();
  }

  void factoryReset() {
    Preferences p;
    if (p.begin("p4_3can", false)) {
      p.clear();
      p.end();
    }
    memset(&savedSnap, 0, sizeof(savedSnap));
    cfg.setDefaults();
  }
};

extern ConfigStore gConfig;
