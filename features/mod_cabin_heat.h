#pragma once
#include <Arduino.h>
#include "../core/board_config.h"
#include "../core/config_store.h"
#include "../core/vehicle_state.h"
#include "../core/twai_manager.h"

class ModCabinHeat {
public:
  uint32_t txWheelCount  = 0;
  uint32_t txSeatCount   = 0;

  // Use only the current stock HVAC message. No wake-up replay or option edits.
  void onRxFrame(BusRole role, uint32_t id, const uint8_t* data, uint8_t dlc, uint32_t) {
    if (role!=BUS_BODY || dlc!=8 || !gConfig.cfg.heatOverride) return;
    uint8_t out[8];
    memcpy(out,data,8);
    if (id==0x294 && gConfig.cfg.wheelHeat>=0) {
      applyWheel294(out);
      if (memcmp(out,data,8) && gCan.requestHeat(id,out)) ++txWheelCount;
    } else if (id==0x273) {
      applySeats273(out);
      if (memcmp(out,data,8) && gCan.requestHeat(id,out)) ++txSeatCount;
    }
  }

private:
  static void applyWheel294(uint8_t out[8]) {
    // d[1] bit 1 = UI_steeringWheelHeatAutoReq, bits 2..3 = UI_steeringWheelHeatLevelReq (0=Off, 1=Low, 3=High)
    out[1] &= static_cast<uint8_t>(~0x0EU);
    switch (gConfig.cfg.wheelHeat) {
      case 0: // Off
        break;
      case 1: { // Auto (set Auto bit + mirror closed-loop actual level from 0x243)
        uint8_t rawLvl = (gState.actualWheelLvl >= 2) ? 3U : (gState.actualWheelLvl == 1 ? 1U : 0U);
        out[1] |= static_cast<uint8_t>(0x02U | (rawLvl << 2));
        break;
      }
      case 2: // Level 1 (Low)
        out[1] |= 0x04U;
        break;
      case 3: // Level 2 (High)
        out[1] |= 0x0CU;
        break;
      default:
        break;
    }
  }

  static void applySeats273(uint8_t out[8]) {
    // FL: d[5] bits 2..3 | FR: d[5] bits 4..5 | RL: d[5] bits 6..7
    // RC: d[6] bits 0..1 | RR: d[6] bits 2..3
    const int8_t* s = gConfig.cfg.seatHeat;
    if (s[0] >= 0) out[5] = static_cast<uint8_t>((out[5] & ~(0x03U << 2)) | ((s[0] & 0x03U) << 2));
    if (s[1] >= 0) out[5] = static_cast<uint8_t>((out[5] & ~(0x03U << 4)) | ((s[1] & 0x03U) << 4));
    if (s[2] >= 0) out[5] = static_cast<uint8_t>((out[5] & ~(0x03U << 6)) | ((s[2] & 0x03U) << 6));
    if (s[3] >= 0) out[6] = static_cast<uint8_t>((out[6] & ~0x03U)        | (s[3] & 0x03U));
    if (s[4] >= 0) out[6] = static_cast<uint8_t>((out[6] & ~(0x03U << 2)) | ((s[4] & 0x03U) << 2));
  }

};
