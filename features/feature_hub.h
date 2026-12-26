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
    gCan.clearTxQueues();
  }

  void onRxFrame(BusRole role, uint32_t id, const uint8_t* data, uint8_t dlc, uint32_t nowMs) {
    if (maintenance || !gConfig.ready || !gConfig.cfg.modelConfirmed) return;
    if (role == BUS_BODY) {
      cabinHeat.onRxFrame(role, id, data, dlc, nowMs);
      battPreheat.onRxFrame(role, id, data, dlc, nowMs);
      driveAux.onRxFrame(role, id, data, dlc, nowMs);
    }
    apUnlock.onRxFrame(role, id, data, dlc, nowMs);
    nag.onRxFrame(role, id, data, dlc, nowMs);
    laneAp.onRxFrame(role, id, data, dlc, nowMs);
  }

  void tick(uint32_t nowMs) {
    if (maintenance || !gConfig.ready || !gConfig.cfg.modelConfirmed) return;
    if (battPreheat.isArmed() && !gState.isRoleFresh(BUS_BODY, nowMs)) {
      battPreheat.reset("车身总线离线，预热请求已停止");
    }
    battPreheat.tick(nowMs);
    apUnlock.tick(nowMs);
    nag.tick(nowMs);
    laneAp.tick(nowMs);
    driveAux.tick(nowMs);
  }
};

extern FeatureHub gFeatures;
