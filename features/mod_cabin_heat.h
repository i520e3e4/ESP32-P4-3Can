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
  uint32_t txUnlockCount = 0;

  bool anySeatOverride() const {
    for (int i = 0; i < 5; ++i) {
      if (gConfig.cfg.seatHeat[i] >= 0) return true;
    }
    return false;
  }

  bool anyHeatOverride() const {
    if (!gConfig.cfg.heatOverride) return false;
    return (gConfig.cfg.wheelHeat >= 0) || anySeatOverride();
  }

  void onRxFrame(BusRole role, uint32_t id, const uint8_t* d, uint8_t dlc, uint32_t nowMs) {
    if (role != BUS_BODY) return;

    if (!_bodyWasFresh && gConfig.cfg.fastBootRestore && anyHeatOverride()) {
      _bodyWasFresh = true;
      pushImmediate();
    }
    if (dlc != 8) return;

    // 1. Steering wheel heating: 0x294 (UI_vehicleControl3)
    if (id == 0x294 && gConfig.cfg.heatOverride && gConfig.cfg.wheelHeat >= 0) {
      uint8_t out[8];
      memcpy(out, d, 8);
      applyWheel294(out);
      if (memcmp(out, d, 8) != 0) {
        if (gCan.sendFrame(BUS_BODY, 0x294, out, 8)) {
          txWheelCount++;
          memcpy(_re294, out, 8);
          _re294AtMs = nowMs + 18;
          _re294Pend = true;
        }
      }
      return;
    }

    // 2. Five-seat heating: 0x273 (UI_vehicleControl)
    if (id == 0x273 && gConfig.cfg.heatOverride && anySeatOverride()) {
      uint8_t out[8];
      memcpy(out, d, 8);
      applySeats273(out);
      if (memcmp(out, d, 8) != 0) {
        if (gCan.sendFrame(BUS_BODY, 0x273, out, 8)) {
          txSeatCount++;
          memcpy(_re273, out, 8);
          _re273AtMs = nowMs + 18;
          _re273Pend = true;
        }
      }
      return;
    }

    // 3. Cold-weather package GTW_carConfig (0x7FF) unlock for vehicles without factory option
    if (id == 0x7FF && gConfig.cfg.heatConfigUnlock && anyHeatOverride()) {
      uint8_t out[8];
      memcpy(out, d, 8);
      uint8_t mux = out[0];
      if (mux == 2) {
        out[1] |= 0x06U; // bit 9 front seat heaters + bit 10 rear seat heaters
        out[4] |= 0x02U; // bit 33 steering wheel heater
        if ((out[3] & 0x03U) == 2U) {
          out[3] = (out[3] & ~0x03U) | 0x01U; // rearSeatHeaters != NONE
        }
      } else if (mux == 6) {
        out[7] |= 0x40U; // bit 62 frontSeatHeaters = 1
      } else if (mux == 7) {
        if (((out[7] >> 4) & 0x07U) == 0U) {
          out[7] = (out[7] & ~0x70U) | 0x30U; // steeringWheelHeaterType = 3
        }
      }
      if (memcmp(out, d, 8) != 0) {
        if (gCan.sendFrame(BUS_BODY, 0x7FF, out, 8)) txUnlockCount++;
      }
      return;
    }

    // 4. UI_vehicleControl2 (0x3B3) steering heat enable & battery preconditioning coordination
    if (id == 0x3B3) {
      bool needWheelLink = gConfig.cfg.heatOverride && gConfig.cfg.heatConfigUnlock && (gConfig.cfg.wheelHeat >= 0);
      bool needBattPre   = gConfig.cfg.battPreheat;
      if (!needWheelLink && !needBattPre) return;

      uint8_t out[8];
      memcpy(out, d, 8);
      apply3B3(out);
      if (memcmp(out, d, 8) != 0) {
        if (gCan.sendFrame(BUS_BODY, 0x3B3, out, 8)) txUnlockCount++;
      }
    }
  }

  void tick(uint32_t nowMs) {
    _bodyWasFresh = gState.isRoleFresh(BUS_BODY, nowMs);
    if (_re294Pend && nowMs >= _re294AtMs) {
      _re294Pend = false;
      if (gConfig.cfg.heatOverride && gConfig.cfg.wheelHeat >= 0 && gCan.sendFrame(BUS_BODY, 0x294, _re294, 8)) {
        txWheelCount++;
      }
    }
    if (_re273Pend && nowMs >= _re273AtMs) {
      _re273Pend = false;
      if (gConfig.cfg.heatOverride && anySeatOverride() && gCan.sendFrame(BUS_BODY, 0x273, _re273, 8)) {
        txSeatCount++;
      }
    }
  }

  void pushImmediate() {
    if (gConfig.cfg.heatOverride && gConfig.cfg.wheelHeat >= 0 && gState.f294_wheel.valid) {
      uint8_t out[8];
      memcpy(out, gState.f294_wheel.data, 8);
      applyWheel294(out);
      if (gCan.sendFrame(BUS_BODY, 0x294, out, 8)) txWheelCount++;
    }
    if (gConfig.cfg.heatOverride && anySeatOverride() && gState.f273_vehCtrl.valid) {
      uint8_t out[8];
      memcpy(out, gState.f273_vehCtrl.data, 8);
      applySeats273(out);
      if (gCan.sendFrame(BUS_BODY, 0x273, out, 8)) txSeatCount++;
    }
    if (gState.f3B3_vehCtrl2.valid && ((gConfig.cfg.heatOverride && gConfig.cfg.heatConfigUnlock && gConfig.cfg.wheelHeat >= 0) || gConfig.cfg.battPreheat)) {
      uint8_t out[8];
      memcpy(out, gState.f3B3_vehCtrl2.data, 8);
      apply3B3(out);
      if (gCan.sendFrame(BUS_BODY, 0x3B3, out, 8)) txUnlockCount++;
    }
  }

private:
  bool     _bodyWasFresh = false;
  bool     _re294Pend   = false;
  uint32_t _re294AtMs   = 0;
  uint8_t  _re294[8]    = {0};
  bool     _re273Pend   = false;
  uint32_t _re273AtMs   = 0;
  uint8_t  _re273[8]    = {0};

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

  static void apply3B3(uint8_t out[8]) {
    if (gConfig.cfg.heatOverride && gConfig.cfg.heatConfigUnlock && gConfig.cfg.wheelHeat >= 0) {
      if (gConfig.cfg.wheelHeat == 0) {
        out[4] &= static_cast<uint8_t>(~0x02U); // bit 33 UI_steeringWheelHeatReq = 0
      } else {
        out[4] |= 0x02U;                        // bit 33 UI_steeringWheelHeatReq = 1
        if (gConfig.cfg.wheelHeat >= 2) {
          // Detach front auto-climate override so manual wheel level holds steadily
          out[4] &= static_cast<uint8_t>(~0x80U);
          out[7] &= static_cast<uint8_t>(~0x01U);
        }
      }
    }
    if (gConfig.cfg.battPreheat) {
      out[2] |= 0x80U; // bit 23 UI_batteryPreconditioningRequest = 1
    }
  }
};
