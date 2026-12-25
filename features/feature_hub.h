#pragma once
#include "mod_ap_unlock.h"
#include "mod_nag.h"
#include "mod_lane_ap.h"
#include "mod_cabin_heat.h"
#include "mod_battery_preheat.h"
#include "mod_drive_aux.h"

class FeatureHub {
public:
  ModApUnlock       apUnlock;
  ModNagKiller      nag;
  ModLaneAndAp      laneAp;
  ModCabinHeat      cabinHeat;
  ModBatteryPreheat battPreheat;
  ModDriveAux       driveAux;

  void cancelDriving() {
    apUnlock.cancel();
    nag.cancel();
    laneAp.cancel();
    driveAux = ModDriveAux{};
  }

  void onRxFrame(BusRole role, uint32_t id, const uint8_t* data, uint8_t dlc, uint32_t nowMs) {
    if (maintenance || !gConfig.ready || !gConfig.cfg.modelConfirmed) return;
    if (role == BUS_BODY) {
      cabinHeat.onRxFrame(role, id, data, dlc, nowMs);
      battPreheat.onRxFrame(role, id, data, dlc, nowMs);
    }
    if (gConfig.cfg.driveEnabled()) {
      apUnlock.onRxFrame(role, id, data, dlc, nowMs);
      nag.onRxFrame(role, id, data, dlc, nowMs);
      laneAp.onRxFrame(role, id, data, dlc, nowMs);
      if (role == BUS_BODY) driveAux.onRxFrame(role, id, data, dlc, nowMs);
    }
  }

  void tick(uint32_t nowMs) {
    if (maintenance || !gConfig.ready || !gConfig.cfg.modelConfirmed) return;
    battPreheat.tick(nowMs);
    if (gConfig.cfg.driveEnabled()) {
      apUnlock.tick(nowMs);
      nag.tick(nowMs);
      laneAp.tick(nowMs);
      driveAux.tick(nowMs);
    }
  }
};

extern FeatureHub gFeatures;
