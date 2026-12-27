#pragma once
#include <Arduino.h>
#include "../core/board_config.h"
#include "../core/can_codec.h"
#include "../core/config_store.h"
#include "../core/vehicle_state.h"
#include "../core/twai_manager.h"

class ModDriveAux {
public:
  uint32_t txPedalCount    = 0;
  uint32_t txStrobeCount   = 0;
  uint32_t txHlStrobeCount = 0;
  uint32_t txSvcCount      = 0;

  // Compute effective target pedal map (-1 = Stock, 0 = Chill, 1 = Standard/Sport, 2 = Performance)
  int8_t effectivePedalTarget() const {
    if (!gConfig.cfg.modelConfirmed || maintenance) return -1;
    if (gConfig.cfg.apAutoChill && gState.isApActive()) {
      return 0; // Auto-Chill while AP active
    }
    return gConfig.cfg.pedalMode;
  }

  void onRxFrame(BusRole role, uint32_t id, const uint8_t* d, uint8_t dlc, uint32_t nowMs) {
    if (!gConfig.cfg.modelConfirmed || maintenance || role!=BUS_BODY) return;
    // 1. UI_powertrainControl (0x334, 8B) - Pedal Map & AP Auto-Chill
    if (id == 0x334 && dlc == 8 && gState.pedalValid) {
      int8_t target = effectivePedalTarget();
      if (target >= 0 && target <= 2) {
        uint8_t curMap = CanCodec::getBitsLE(d, dlc, 5, 2);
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

    // 3. SCCM_leftStalk (0x249, 4B) - Hold PULL 1s to start high-beam strobe immediately (~7 Hz),
    // keep strobing after release, flick again to stop (10s max safety cap)
    if (id == 0x249 && dlc == 4 && role == BUS_BODY) {
      if (!(gConfig.cfg.apTierMode & 0x10U) || profileIsStalkless(gConfig.cfg.profile)) {
        _hbStrobeActive      = false;
        _hbWaitRelease       = false;
        _hbBlockUntilRelease = false;
        _hbPullStartMs       = 0;
        return;
      }
      const uint8_t hb = (d[1] >> 4) & 0x03U; // 0=IDLE, 1=PULL (flash), 2=PUSH (high/low toggle)
      if (!_hbStrobeActive) {
        if (_hbBlockUntilRelease) {
          if (hb == 0U) _hbBlockUntilRelease = false;
          _hbPullStartMs = 0;
          return;
        }
        if (hb == 1U) {
          if (_hbPullStartMs == 0) _hbPullStartMs = nowMs;
          else if (nowMs - _hbPullStartMs >= 1000U) {
            _hbStrobeActive  = true;
            _hbWaitRelease   = true;
            _hbStrobeStartMs = nowMs;
            _hbLastTxMs      = 0;
          }
        } else {
          _hbPullStartMs = 0; // Normal PUSH toggle or <1s flash: untouched
        }
      }
      if (_hbStrobeActive) {
        if (_hbWaitRelease) {
          if (hb == 0U) _hbWaitRelease = false;
        } else if (hb == 1U || hb == 2U) {
          // Flick stalk again (PULL or PUSH) -> stop strobe immediately
          _hbStrobeActive      = false;
          _hbBlockUntilRelease = true;
          _hbPullStartMs       = 0;
          return;
        }
        // Auto-stop after 10s safety cap
        if (nowMs - _hbStrobeStartMs >= 10000U) {
          _hbStrobeActive      = false;
          _hbWaitRelease       = false;
          _hbBlockUntilRelease = (hb != 0U);
          _hbPullStartMs       = 0;
          return;
        }
        // Start strobing immediately at 1s (even while still holding PULL), and continue seamlessly after release.
        // 70ms half-period (~7.1 Hz) gives crisp fast flashes while staying safely above VCFRONT 0x249 debounce.
        if (nowMs - _hbLastTxMs >= 15U) {
          _hbLastTxMs = nowMs;
          const bool flashOn = (((nowMs - _hbStrobeStartMs) / 70U) & 1U) == 1U;
          const uint8_t wantHb = flashOn ? 1U : 0U;
          if (hb != wantHb) {
            uint8_t out[4];
            memcpy(out, d, 4);
            uint8_t cnt = (out[1] + 1U) & 0x0FU;
            out[1] = static_cast<uint8_t>((out[1] & 0xC0U) | (wantHb << 4) | cnt);
            CanCodec::signLeftStalk249(out);
            if (gCan.sendFrame(BUS_BODY, 0x249, out, 4)) txHlStrobeCount++;
          }
        }
      }
      return;
    }

    // 2. DAS_bodyControls (0x3E9, 8B) - Dynamic Emergency Brake Light Strobe
    if (id == 0x3E9 && dlc == 8 && role == BUS_BODY) {
      if (gConfig.cfg.brakeStrobeMode && _strobeActive && int32_t(_strobeUntilMs-nowMs)>0) {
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
    if (!(gConfig.cfg.apTierMode & 0x10U) || maintenance) {
      _hbStrobeActive = false;
      _hbPullStartMs  = 0;
    } else if (_hbStrobeActive && (nowMs - _hbStrobeStartMs >= 10000U)) {
      _hbStrobeActive = false;
      _hbPullStartMs  = 0;
    }
    if (!gConfig.cfg.modelConfirmed || !gConfig.cfg.brakeStrobeMode || maintenance ||
        !gState.gearValid || gState.gear!=4 || !gState.speedValid || !gState.brakeValid) {
      _strobeActive=false;
      return;
    }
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
    if (_strobeActive && (int32_t(nowMs-_strobeUntilMs)>=0 || gState.speedKph < 8.0f)) {
      _strobeActive = false;
    }

    // Service mode single-shot 0x339 (VCSEC_serviceDiagnosticRequest)
    // Handled immediately inside triggerServiceMode()
  }

  bool triggerServiceMode(String& errMsg) {
    if (maintenance || !gConfig.cfg.modelConfirmed || !gState.isPark()) {
      errMsg = "安全限制：仅在 P 挡驻车静止时允许进入服务模式";
      return false;
    }
    if (!gState.isRoleFresh(BUS_BODY, millis())) {
      errMsg = "车身总线 (BODY) 尚未就绪，请确认车辆已唤醒且接线正常";
      return false;
    }
    uint8_t out[8] = {0, 0, 0, 0, 0, 0x80, 0, 0};
    if (gCan.sendFrame(BUS_BODY, 0x339, out, 8)) {
      txSvcCount++;
      return true;
    }
    errMsg = "服务模式报文发送失败，请检查 BODY 总线接线";
    return false;
  }

  bool isStrobeActive() const { return _strobeActive; }
  bool isHlStrobeActive() const { return _hbStrobeActive; }

private:
  bool     _strobeActive    = false;
  uint32_t _strobeUntilMs   = 0;
  bool     _hbStrobeActive      = false;
  bool     _hbWaitRelease       = false;
  bool     _hbBlockUntilRelease = false;
  uint32_t _hbPullStartMs   = 0;
  uint32_t _hbStrobeStartMs = 0;
  uint32_t _hbLastTxMs      = 0;
};
