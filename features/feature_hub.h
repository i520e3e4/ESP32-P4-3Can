#pragma once
#include "mod_nag.h"
#include "mod_lane_ap.h"
#include "mod_ap_unlock.h"
#include "mod_cabin_heat.h"
#include "mod_battery_preheat.h"
#include "mod_drive_aux.h"

class FeatureHub {
public:
  ModNagKiller      nag;
  ModLaneAndAp      laneAp;
  ModApUnlock       apUnlock;
  ModCabinHeat      cabinHeat;
  ModBatteryPreheat battPreheat;
  ModDriveAux       driveAux;

  void onRxFrame(BusRole role, uint32_t id, const uint8_t* data, uint8_t dlc, uint32_t nowMs) {
    nag.onRxFrame(role, id, data, dlc, nowMs);
    laneAp.onRxFrame(role, id, data, dlc, nowMs);
    apUnlock.onRxFrame(role, id, data, dlc, nowMs);
    cabinHeat.onRxFrame(role, id, data, dlc, nowMs);
    battPreheat.onRxFrame(role, id, data, dlc, nowMs);
    driveAux.onRxFrame(role, id, data, dlc, nowMs);
  }

  void tick(uint32_t nowMs) {
    nag.tick(nowMs);
    laneAp.tick(nowMs);
    apUnlock.tick(nowMs);
    cabinHeat.tick(nowMs);
    battPreheat.tick(nowMs);
    driveAux.tick(nowMs);
  }
};

extern FeatureHub gFeatures;
