#pragma once
#include <Arduino.h>
#include "../core/board_config.h"
#include "../core/can_codec.h"
#include "../core/config_store.h"
#include "../core/vehicle_state.h"
#include "../core/twai_manager.h"

class ModDriveAux {
public:
  uint32_t txPedalCount  = 0;
  uint32_t txStrobeCount = 0;
  uint32_t txSvcCount    = 0;

  // Compute effective target pedal map (-1 = Stock, 0 = Chill, 1 = Standard/Sport, 2 = Performance)
  int8_t effectivePedalTarget() const {
    if (gConfig.cfg.apAutoChill && gState.isApActive()) {
      return 0; // Auto-Chill while AP active
    }
    return gConfig.cfg.pedalMode;
  }

  void onRxFrame(BusRole role, uint32_t id, const uint8_t* d, uint8_t dlc, uint32_t nowMs) {
    // 1. UI_powertrainControl (0x334, 8B) - Pedal Map & AP Auto-Chill
    if (id == 0x334 && dlc == 8 && (role == BUS_BODY || role == BUS_CHASSIS)) {
      int8_t target = effectivePedalTarget();
      if (target >= 0 && target <= 2) {
        uint8_t curMap = CanCodec::getBitsLE(d, 5, 2);
        if (curMap != static_cast<uint8_t>(target)) {
          uint8_t out[8];
          memcpy(out, d, 8);
          CanCodec::setBitsLE(out, 5, 2, static_cast<uint32_t>(target));
          uint8_t cnt = (CanCodec::getBitsLE(out, 52, 4) + 1U) & 0x0FU;
          CanCodec::setBitsLE(out, 52, 4, cnt);
          CanCodec::signChecksumLastByte(0x334, out, 8);
          if (gCan.sendFrame(role, 0x334, out, 8)) {
            txPedalCount++;
          }
        }
      }
      return;
    }

    // 2. DAS_bodyControls (0x3E9, 8B) - Dynamic Emergency Brake Light Strobe
    if (id == 0x3E9 && dlc == 8 && role == BUS_BODY) {
      if (_strobeActive && nowMs <= _strobeUntilMs) {
        uint8_t out[8];
        memcpy(out, d, 8);
        // Bit 22: DAS_dynamicBrakeLightRequest = 1
        out[2] |= 0x40U;
        uint8_t cnt = (CanCodec::getBitsLE(out, 52, 4) + 1U) & 0x0FU;
        CanCodec::setBitsLE(out, 52, 4, cnt);
        CanCodec::signChecksumLastByte(0x3E9, out, 8);
        if (gCan.sendFrame(BUS_BODY, 0x3E9, out, 8)) {
          txStrobeCount++;
        }
      }
    }
  }

  void tick(uint32_t nowMs) {
    // Evaluate Dynamic Emergency Brake Strobe trigger
    if (gConfig.cfg.brakeStrobeMode > 0 && gState.speedKph >= 35.0f && gState.brakeApplied) {
      bool hardDecel = (gConfig.cfg.brakeStrobeMode == 1)
                           ? (gState.accelMps2 <= -4.5f || gState.brakeBar >= 38.0f)
                           : (gState.accelMps2 <= -3.0f || gState.brakeBar >= 24.0f);
      if (hardDecel) {
        _strobeActive  = true;
        _strobeUntilMs = nowMs + 1200;
      }
    }
    if (_strobeActive && (nowMs > _strobeUntilMs || gState.speedKph < 8.0f)) {
      _strobeActive = false;
    }

    // Service mode single-shot 6-frame burst (strictly in Park)
    if (_svcBurstLeft > 0 && nowMs >= _nextSvcFrameMs) {
      if (!gState.isPark() || !gState.f284_vehModes.valid) {
        _svcBurstLeft = 0;
        return;
      }
      _nextSvcFrameMs = nowMs + 50;
      _svcBurstLeft--;

      uint8_t out[8];
      memcpy(out, gState.f284_vehModes.data, 8);
      out[0] |= 0x08U; // bit 3:  UI_serviceMode = 1
      out[4] |= 0x08U; // bit 35: UI_diagnosticsAllowed = 1
      out[4] |= 0x80U; // bit 39: UI_signedCmdServiceMode = 1
      uint8_t cnt = (CanCodec::getBitsLE(out, 52, 4) + 1U + (6U - _svcBurstLeft)) & 0x0FU;
      CanCodec::setBitsLE(out, 52, 4, cnt);
      CanCodec::signChecksumLastByte(0x284, out, 8);

      if (gCan.sendFrame(BUS_BODY, 0x284, out, 8)) txSvcCount++;
      if (gState.isRoleFresh(BUS_CHASSIS, nowMs)) {
        gCan.sendFrame(BUS_CHASSIS, 0x284, out, 8);
      }
    }
  }

  bool triggerServiceMode(String& errMsg) {
    if (!gState.isPark()) {
      errMsg = "安全限制：仅在 P 挡驻车静止时允许进入服务模式";
      return false;
    }
    if (!gState.f284_vehModes.valid) {
      errMsg = "尚未收到原车 0x284 状态帧，请确认车辆已唤醒且接线正常";
      return false;
    }
    _svcBurstLeft   = 6;
    _nextSvcFrameMs = 0;
    return true;
  }

  bool isStrobeActive() const { return _strobeActive; }

private:
  bool     _strobeActive   = false;
  uint32_t _strobeUntilMs  = 0;
  uint8_t  _svcBurstLeft   = 0;
  uint32_t _nextSvcFrameMs = 0;
};
