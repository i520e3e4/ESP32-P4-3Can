#pragma once
#include <Arduino.h>
#include <Preferences.h>
#include <esp_random.h>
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
  uint8_t modelConfirmed;  // First-boot onboarding gate: must confirm vehicle profile once
  uint8_t carSkin;         // 0: 3, 1: Y, 2: S, 3: X
  int8_t  canTx[BUS_COUNT];
  int8_t  canRx[BUS_COUNT];
  char    wifiSsid[33];
  char    wifiPass[33];
  uint8_t wifiHidden;

  // Master permission is independent of the stored choices.
  uint8_t assist;
  uint8_t initialPassword;
  bool    driveEnabled() const { return modelConfirmed && assist; }

  // Driving & Lane Assist
  uint8_t nagKiller;
  uint8_t autoBlinker;
  uint8_t continuousAp;
  uint8_t dmsSuppress;
  uint8_t apTierMode;      // Historical preference, never infer a tier from the master.
  uint8_t tlsscHighwayBlock; // Pause TLSSC on controlled-access highways (0x238)
  uint8_t tlsscNoaBlock;     // Pause TLSSC during NOA (0x399 apState == 5)
  uint8_t fastBootRestore; // Restore pre-sleep CAN snapshot immediately on wake-up
  uint8_t fsdViz;
  uint8_t fsdVizPauseOnAp;
  uint8_t busAutoMap;      // 0: Fixed pinout by profile, 1: Auto blind-plug role detection (reuses retired summon85m slot)

  // Cabin, Thermal & Powertrain
  uint8_t heatOverride;    // Master enable for custom wheel/seat heating overrides
  int8_t  wheelHeat;       // -1: Stock, 0: Off, 1: Auto, 2: Lvl1, 3: Lvl2
  int8_t  seatHeat[5];     // FL, FR, RL, RC, RR: -1: Stock, 0..3: Off..Lvl3
  uint8_t wifiAutoOffDrive; // Auto-turn off Wi-Fi AP in D/R gear to reduce heat (reuses retired heatConfigUnlock slot)
  uint8_t battPreheat;     // Runtime only (resets to false on power-up)
  uint8_t battTargetC;     // 25..45 degC
  int8_t  pedalMode;       // -1: Stock, 0: Chill, 1: Standard, 2: Sport
  uint8_t apAutoChill;
  uint8_t brakeStrobeMode; // 0: Off, 1: Hard Brake, 2: Sensitive

  void stopCabinHeat() {
    heatOverride=false;
    wheelHeat=-1;
    for (auto& seat:seatHeat) seat=-1;
  }

  void stopRequests() {
    stopCabinHeat();
    battPreheat=false;
  }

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
    initialPassword = false;
    assist = false;

    nagKiller       = false;
    autoBlinker     = false;
    continuousAp    = false;
    dmsSuppress     = false;
    apTierMode        = 0;
    tlsscHighwayBlock = true;
    tlsscNoaBlock     = true;
    fastBootRestore   = 0;
    fsdViz          = false;
    fsdVizPauseOnAp = true;
    busAutoMap      = 0;

    heatOverride = false;
    wheelHeat = -1;
    for (int i = 0; i < 5; ++i) seatHeat[i] = -1;
    wifiAutoOffDrive = false;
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

  bool ready = false;

  // The intermediate 1.1.0 saved only hardware, network and thermal data
  // plus three unrelated dashboard alerts. Never turn alerts into controls.
  struct SettingsV2 {
    uint8_t schema, profile, confirmed, skin;
    int8_t tx[BUS_COUNT], rx[BUS_COUNT];
    char ssid[33], pass[33];
    uint8_t hidden, initial, alerts[4], target;
  };
  static_assert(sizeof(SettingsV2)==83, "1.1.0 NVS layout");

  bool begin() {
    ready=false;
    cfg={};
    cfg.setDefaults();
    memset(&savedSnap, 0, sizeof(savedSnap));

    Preferences p;
    if (!p.begin("p4_3can", false)) return false;
    bool current=p.isKey("settings3");
    if (current) {
      AppConfig saved{};
      if (p.getBytesLength("settings3")!=sizeof(saved) ||
          p.getBytes("settings3",&saved,sizeof(saved))!=sizeof(saved) || !valid(saved)) {
        p.end();
        return false;
      }
      cfg=saved;
    } else {
      SettingsV2 old{};
      bool intermediate=p.isKey("settings2");
      if (intermediate && (p.getBytesLength("settings2")!=sizeof(old) ||
          p.getBytes("settings2",&old,sizeof(old))!=sizeof(old) ||
          old.schema!=2 || old.ssid[32] || old.pass[32] || !old.ssid[0] ||
          strlen(old.pass)<8 || old.initial>1 || old.hidden>1 || old.confirmed>1)) {
        p.end();
        return false;
      }
      if (intermediate) {
        cfg.profile=old.profile;
        cfg.modelConfirmed=old.confirmed;
        cfg.carSkin=old.skin;
        memcpy(cfg.canTx,old.tx,sizeof(cfg.canTx));
        memcpy(cfg.canRx,old.rx,sizeof(cfg.canRx));
        strlcpy(cfg.wifiSsid,old.ssid,sizeof(cfg.wifiSsid));
        strlcpy(cfg.wifiPass,old.pass,sizeof(cfg.wifiPass));
        cfg.wifiHidden=old.hidden;
        cfg.initialPassword=old.initial;
        cfg.battTargetC=old.target;
      } else {
        cfg.profile = p.getUChar("profile", cfg.profile);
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
        if (pass.length() >= 8 && pass.length() <= 32) strlcpy(cfg.wifiPass, pass.c_str(), sizeof(cfg.wifiPass));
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
        cfg.busAutoMap      = 0;

        cfg.heatOverride = p.getBool("ht_on", cfg.heatOverride);
        cfg.wheelHeat = p.getChar("wh_heat", cfg.wheelHeat);
        for (int i = 0; i < 5; ++i) {
          char key[8];
          snprintf(key, sizeof(key), "sh_%d", i);
          cfg.seatHeat[i] = p.getChar(key, cfg.seatHeat[i]);
        }
        cfg.wifiAutoOffDrive = false;
        cfg.battPreheat      = false;
        cfg.battTargetC      = constrain(p.getUChar("bat_t", 35), 25, 45);
        cfg.pedalMode        = p.getChar("pedal", cfg.pedalMode);
        cfg.apAutoChill      = p.getBool("ap_chl", cfg.apAutoChill);
        cfg.brakeStrobeMode  = p.getUChar("brk_st", cfg.brakeStrobeMode);
      }
    }
    if (!cfg.wifiPass[0]) strlcpy(cfg.wifiPass, "12345678", sizeof(cfg.wifiPass));
    if (cfg.profile >= PROFILE_COUNT || !validCanPins(cfg.canTx,cfg.canRx)) {
      cfg.profile=PROFILE_LEGACY_3Y;
      cfg.modelConfirmed=false;
      memcpy(cfg.canTx,DEFAULT_CAN_TX,sizeof(cfg.canTx));
      memcpy(cfg.canRx,DEFAULT_CAN_RX,sizeof(cfg.canRx));
    }
    if (!cfg.modelConfirmed) cfg.assist=false;
    if (cfg.carSkin>3) cfg.carSkin=1;
    if (cfg.battTargetC<25 || cfg.battTargetC>45) cfg.battTargetC=35;
    if (cfg.pedalMode < -1 || cfg.pedalMode>2) cfg.pedalMode=-1;
    if (cfg.brakeStrobeMode>2) cfg.brakeStrobeMode=0;
    if (cfg.wifiAutoOffDrive>3) cfg.wifiAutoOffDrive=0;
    if (cfg.fastBootRestore>3) cfg.fastBootRestore=0;
    if (cfg.wheelHeat < -1 || cfg.wheelHeat>3) cfg.wheelHeat=-1;
    for (auto& seat:cfg.seatHeat) if (seat < -1 || seat>3) seat=-1;
    // Preserve valid bit flags (tlssc=1, autoLc=4, burst331=8, hlStrobe=16); normalize old hlStrobe=2 (bit 5) to bit 4.
    if (!current) cfg.apTierMode = 0;
    else {
      if (cfg.apTierMode & 0x20U) cfg.apTierMode = (cfg.apTierMode & ~0x20U) | 0x10U;
      cfg.apTierMode &= 0x1DU;
    }
    if (cfg.busAutoMap>1) cfg.busAutoMap=0;
    cfg.battPreheat=false;
    cfg.heatOverride=false;

    if (current && p.getBytesLength("snap_v3") == sizeof(CanSnapshotBlob)) {
      CanSnapshotBlob tmp = {};
      p.getBytes("snap_v3", &tmp, sizeof(CanSnapshotBlob));
      if (tmp.magic == SNAPSHOT_MAGIC) {
        savedSnap = tmp;
      }
    }

    p.end();
    ready=current || save(cfg);
    return ready;
  }

  bool hasValid331Snapshot() const {
    return savedSnap.magic == SNAPSHOT_MAGIC &&
           savedSnap.f331Dlc >= 6 && savedSnap.f331Dlc <= 8 &&
           savedSnap.f3FD0Valid == cfg.profile;
  }

  bool hasValidSnapshot() const {
    return hasValid331Snapshot();
  }

  // Persist snapshot to NVS without mutating savedSnap (caller updates savedSnap under RuntimeLock)
  bool writeSnapshotNvs(const CanSnapshotBlob& nextSnap) const {
    if (nextSnap.magic != SNAPSHOT_MAGIC) return false;
    Preferences p;
    if (!p.begin("p4_3can", false)) return false;
    bool ok = p.putBytes("snap_v3", &nextSnap, sizeof(nextSnap)) == sizeof(nextSnap);
    p.end();
    return ok;
  }

  void clearSnapshot() {
    memset(&savedSnap, 0, sizeof(savedSnap));
    Preferences p;
    if (p.begin("p4_3can", false)) {
      p.remove("snap_v3");
      p.end();
    }
  }

  // The schema has only byte-sized fields. Keep 1.0 data untouched, and do
  // not translate a 1.1.0 dashboard alert into an enabled driving feature.
  static bool valid(const AppConfig& c) {
    return c.modelConfirmed<=1 && c.assist<=1 && c.profile<PROFILE_COUNT &&
           c.wifiHidden<=1 && c.initialPassword<=1 && c.carSkin<=3 &&
           c.wifiSsid[0] && c.wifiSsid[32]==0 && c.wifiPass[32]==0 &&
           strlen(c.wifiPass)>=8 && validCanPins(c.canTx,c.canRx) &&
           c.battTargetC>=25 && c.battTargetC<=45 &&
           c.apAutoChill<=1 && c.brakeStrobeMode<=2 && c.busAutoMap<=1 &&
           c.pedalMode>=-1 && c.pedalMode<=2 &&
           (!c.assist || c.modelConfirmed);
  }

  bool save(const AppConfig& next) const {
    if (!valid(next)) return false;
    AppConfig saved=next, check{};
    saved.stopRequests();
    Preferences p;
    if (!p.begin("p4_3can", false)) return false;
    bool ok=p.putBytes("settings3",&saved,sizeof(saved))==sizeof(saved) &&
            p.getBytes("settings3",&check,sizeof(check))==sizeof(check) &&
            memcmp(&check,&saved,sizeof(saved))==0;
    p.end();
    return ok;
  }

  bool factoryReset() {
    Preferences p;
    if (p.begin("p4_3can", false)) {
      const bool ok=p.clear();
      p.end();
      if (!ok) return false;
    } else return false;
    return true;
  }
private:
  static void makeInitialPassword(AppConfig& value) {
    const char alphabet[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
    uint8_t entropy[16];
    esp_fill_random(entropy, sizeof(entropy));
    memset(value.wifiPass, 0, sizeof(value.wifiPass));
    for (unsigned i=0; i<sizeof(entropy); ++i) value.wifiPass[i] = alphabet[entropy[i] & 31];
    value.initialPassword = true;
    value.wifiHidden = false;
  }
};

extern ConfigStore gConfig;
