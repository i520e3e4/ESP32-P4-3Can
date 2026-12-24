#pragma once
#include <Arduino.h>
#include "../core/board_config.h"
#include "../core/config_store.h"
#include "../core/vehicle_state.h"
#include "../core/twai_manager.h"

class ModBatteryPreheat {
public:
  uint32_t txCount = 0;

  void onRxFrame(BusRole role, uint32_t id, const uint8_t* d, uint8_t dlc, uint32_t nowMs) {
    if (role != BUS_BODY || (id != 0x347 && id != 0x082) || dlc != 8) return;
    if (!gConfig.cfg.battPreheat) return;

    checkTargetReached();
    if (!gConfig.cfg.battPreheat) return;

    uint8_t out[8];
    memcpy(out, d, 8);
    buildTripPlan(out);
    if (memcmp(out, d, 8) != 0) {
      if (gCan.sendFrame(BUS_BODY, id, out, 8)) {
        txCount++;
        _lastKeepAliveMs = nowMs;
      }
    }
  }

  void tick(uint32_t nowMs) {
    if (!gConfig.cfg.battPreheat) return;

    checkTargetReached();
    if (!gConfig.cfg.battPreheat) return;

    // 250 ms keep-alive override on detected tripPlanning ID (0x082 or 0x347)
    if (nowMs - _lastKeepAliveMs >= 250) {
      _lastKeepAliveMs = nowMs;
      uint8_t out[8] = {0x01, 0x7F, 0xFF, 0x02, 0xFF, 0x03, 0x00, 0x00};
      if (gState.f347_tripPlan.valid) {
        memcpy(out, gState.f347_tripPlan.data, 8);
      }
      buildTripPlan(out);
      if (gCan.sendFrame(BUS_BODY, gState.tripPlanId, out, 8)) {
        txCount++;
      }
    }
  }

private:
  uint32_t _lastKeepAliveMs = 0;

  static void checkTargetReached() {
    if (gState.battTempValid && gState.battTempAvgC >= static_cast<float>(gConfig.cfg.battTargetC)) {
      gConfig.cfg.battPreheat = false;
    }
  }

  static void buildTripPlan(uint8_t out[8]) {
    // UI_tripPlanning (0x347):
    // bit 0: UI_tripPlanningActive = 1
    // bit 1: UI_navToSupercharger = 1
    // bits 2..4: UI_navFastchargerType = 3 (V3)
    // bits 5..6: UI_battPreconditionOnNavState = 1 (ACTIVE_HEAT)
    // bit 7: UI_requestActiveBatteryHeating = 1
    out[0] = 0xAFU;
    // UI_battPreconditionOnNavPowerReq: 8|8@1- (125, 0) -> 56 * 125W = 7000W
    out[1] = 56U;
    // UI_battPreconditionOnNavTargetT: 16|8@1+ (0.25, 0) -> targetC * 4
    uint8_t targetRaw = static_cast<uint8_t>(constrain(gConfig.cfg.battTargetC, 25, 45) * 4U);
    out[2] = targetRaw;
  }
};
