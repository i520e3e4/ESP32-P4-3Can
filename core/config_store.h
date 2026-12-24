#pragma once
#include <Arduino.h>
#include <Preferences.h>
#include "board_config.h"

struct AppConfig {
  // Hardware & network
  uint8_t profile;
  int8_t  canTx[BUS_COUNT];
  int8_t  canRx[BUS_COUNT];
  char    wifiSsid[33];
  char    wifiPass[33];

  // Autopilot & Highway (Tab 2)
  bool    nagKiller;
  bool    autoBlinker;
  bool    continuousAp;
  bool    dmsSuppress;
  uint8_t apTierMode;      // 0: Stock, 1: TLSSC, 2: EAP (2+2), 3: FSD (3+3)
  bool    fsdViz;
  bool    fsdVizPauseOnAp;
  bool    summon85m;

  // Cabin, Thermal & Powertrain (Tab 1)
  int8_t  wheelHeat;       // -1: Stock, 0: Off, 1: Auto, 2: Lvl1, 3: Lvl2
  int8_t  seatHeat[5];     // FL, FR, RL, RC, RR: -1: Stock, 0..3: Off..Lvl3
  bool    heatConfigUnlock;
  bool    battPreheat;     // Runtime only (always resets to false on power-up)
  uint8_t battTargetC;     // 25..45 degC
  int8_t  pedalMode;       // -1: Stock, 0: Chill, 1: Standard, 2: Sport
  bool    apAutoChill;
  uint8_t brakeStrobeMode; // 0: Off, 1: Emergency Hard Brake, 2: Early Warning

  // Custom footer / project label
  char    aboutText[65];

  void setDefaults() {
    profile = PROFILE_LEGACY_3Y;
    for (uint8_t i = 0; i < BUS_COUNT; ++i) {
      canTx[i] = DEFAULT_CAN_TX[i];
      canRx[i] = DEFAULT_CAN_RX[i];
    }
    strlcpy(wifiSsid, "ESP32-P4-3CAN", sizeof(wifiSsid));
    strlcpy(wifiPass, "12345678", sizeof(wifiPass));

    nagKiller       = false;
    autoBlinker     = false;
    continuousAp    = false;
    dmsSuppress     = false;
    apTierMode      = 0;
    fsdViz          = false;
    fsdVizPauseOnAp = true;
    summon85m       = false;

    wheelHeat = -1;
    for (int i = 0; i < 5; ++i) seatHeat[i] = -1;
    heatConfigUnlock = true;
    battPreheat      = false;
    battTargetC      = 35;
    pedalMode        = -1;
    apAutoChill      = false;
    brakeStrobeMode  = 0;

    strlcpy(aboutText, "ESP32-P4-3Can 开源三路网关 · MIT", sizeof(aboutText));
  }
};

class ConfigStore {
public:
  AppConfig cfg;

  void begin() {
    cfg.setDefaults();
    Preferences p;
    if (!p.begin("p4_3can", true)) return;

    cfg.profile = p.getUChar("profile", cfg.profile);
    if (cfg.profile >= PROFILE_COUNT) cfg.profile = PROFILE_LEGACY_3Y;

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

    cfg.nagKiller       = p.getBool("nag", cfg.nagKiller);
    cfg.autoBlinker     = p.getBool("blinker", cfg.autoBlinker);
    cfg.continuousAp    = p.getBool("cont_ap", cfg.continuousAp);
    cfg.dmsSuppress     = p.getBool("dms_off", cfg.dmsSuppress);
    cfg.apTierMode      = p.getUChar("ap_tier", cfg.apTierMode);
    cfg.fsdViz          = p.getBool("fsd_viz", cfg.fsdViz);
    cfg.fsdVizPauseOnAp = p.getBool("viz_pau", cfg.fsdVizPauseOnAp);
    cfg.summon85m       = p.getBool("sum85", cfg.summon85m);

    cfg.wheelHeat = p.getChar("wh_heat", cfg.wheelHeat);
    for (int i = 0; i < 5; ++i) {
      char key[8];
      snprintf(key, sizeof(key), "sh_%d", i);
      cfg.seatHeat[i] = p.getChar(key, cfg.seatHeat[i]);
    }
    cfg.heatConfigUnlock = p.getBool("ht_unl", cfg.heatConfigUnlock);
    cfg.battPreheat      = false; // Never auto-enable battery heater across power cycles
    cfg.battTargetC      = constrain(p.getUChar("bat_t", 35), 25, 45);
    cfg.pedalMode        = p.getChar("pedal", cfg.pedalMode);
    cfg.apAutoChill      = p.getBool("ap_chl", cfg.apAutoChill);
    cfg.brakeStrobeMode  = p.getUChar("brk_st", cfg.brakeStrobeMode);

    String about = p.getString("about", cfg.aboutText);
    if (about.length() > 0) strlcpy(cfg.aboutText, about.c_str(), sizeof(cfg.aboutText));

    p.end();
  }

  void save() {
    Preferences p;
    if (!p.begin("p4_3can", false)) return;

    p.putUChar("profile", cfg.profile);
    p.putChar("tx0", cfg.canTx[0]);
    p.putChar("rx0", cfg.canRx[0]);
    p.putChar("tx1", cfg.canTx[1]);
    p.putChar("rx1", cfg.canRx[1]);
    p.putChar("tx2", cfg.canTx[2]);
    p.putChar("rx2", cfg.canRx[2]);

    p.putString("ssid", cfg.wifiSsid);
    p.putString("pass", cfg.wifiPass);

    p.putBool("nag", cfg.nagKiller);
    p.putBool("blinker", cfg.autoBlinker);
    p.putBool("cont_ap", cfg.continuousAp);
    p.putBool("dms_off", cfg.dmsSuppress);
    p.putUChar("ap_tier", cfg.apTierMode);
    p.putBool("fsd_viz", cfg.fsdViz);
    p.putBool("viz_pau", cfg.fsdVizPauseOnAp);
    p.putBool("sum85", cfg.summon85m);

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
    p.putString("about", cfg.aboutText);

    p.end();
  }

  void factoryReset() {
    Preferences p;
    if (p.begin("p4_3can", false)) {
      p.clear();
      p.end();
    }
    cfg.setDefaults();
  }
};

extern ConfigStore gConfig;
