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

    // 3. High-beam strobe: hold 1s to start crisp 80ms (~6.25 Hz) strobe, stop immediately on release (5s cap).
    //    Auto-supports BOTH sources across all profiles (Legacy, Highland, single-stalk Highland/Juniper, YL):
    //    - src=1: 0x249 (SCCM_leftStalk, d[1] bits 4..5 == 1)
    //    - src=2: 0x3C2 mux 1 (VCLEFT_switchStatus, d[5] bit 7)
    const uint8_t src = (id == 0x249 && dlc == 4) ? 1U :
                        ((id == 0x3C2 && dlc == 8 && (d[0] & 0x03U) == 1U) ? 2U : 0U);
    if (src != 0U) {
      if (!(gConfig.cfg.apTierMode & 0x10U)) {
        _hbSource            = 0;
        _hbStrobeActive      = false;
        _hbBlockUntilRelease = false;
        _hbPullStartMs       = 0;
        return;
      }
      // Ignore the other source while one source owns an active press/strobe/release lock
      if (_hbSource != 0U && _hbSource != src) return;

      const bool pressed = (src == 2U) ? ((d[5] & 0x80U) != 0U) : (((d[1] >> 4) & 0x03U) == 1U);
      if (!pressed) {
        if (_hbSource == src) {
          _hbSource            = 0;
          _hbStrobeActive      = false;
          _hbBlockUntilRelease = false;
          _hbPullStartMs       = 0;
        }
        return;
      }
      if (_hbSource == 0U) _hbSource = src;
      if (_hbBlockUntilRelease) return; // Held past 5s safety cap; wait for release

      if (!_hbStrobeActive) {
        if (_hbPullStartMs == 0) _hbPullStartMs = nowMs;
        else if (nowMs - _hbPullStartMs >= 1000U) {
          _hbStrobeActive  = true;
          _hbStrobeStartMs = nowMs;
          _hbLastTxMs      = 0;
        }
      }
      if (_hbStrobeActive) {
        if (nowMs - _hbStrobeStartMs >= 5000U) {
          _hbStrobeActive      = false;
          _hbBlockUntilRelease = true;
          _hbPullStartMs       = 0;
          return;
        }
        if (nowMs - _hbLastTxMs >= 15U) {
          _hbLastTxMs = nowMs;
          const bool flashOn = (((nowMs - _hbStrobeStartMs) / 80U) & 1U) == 1U;
          if (src == 2U) {
            if (pressed != flashOn) sendHb3C2(d, flashOn);
          } else {
            if (pressed != flashOn) sendHb249(d, flashOn ? 1U : 0U);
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
      _hbSource       = 0;
      _hbStrobeActive = false;
      _hbPullStartMs  = 0;
    } else if (_hbStrobeActive) {
      if (nowMs - _hbStrobeStartMs >= 5000U) {
        _hbStrobeActive      = false;
        _hbBlockUntilRelease = true;
        _hbPullStartMs       = 0;
      } else if (nowMs - _hbLastTxMs >= 15U) {
        // Active 15ms cadence keeps 80ms (~6.25 Hz) strobe edges sharp without 40ms RX jitter
        const bool flashOn = (((nowMs - _hbStrobeStartMs) / 80U) & 1U) == 1U;
        if (_hbSource == 2U && gState.f3C2_swcMux1.valid && gState.f3C2_swcMux1.dlc == 8) {
          _hbLastTxMs = nowMs;
          sendHb3C2(gState.f3C2_swcMux1.data, flashOn);
        } else if (_hbSource == 1U && gState.f249_leftStalk.valid && gState.f249_leftStalk.dlc == 4) {
          _hbLastTxMs = nowMs;
          sendHb249(gState.f249_leftStalk.data, flashOn ? 1U : 0U);
        }
      }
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
  void sendHb249(const uint8_t base[4], uint8_t wantHb) {
    uint8_t out[4];
    memcpy(out, base, 4);
    uint8_t cnt = (out[1] + 1U) & 0x0FU;
    out[1] = static_cast<uint8_t>((out[1] & 0xC0U) | (wantHb << 4) | cnt);
    CanCodec::signLeftStalk249(out);
    if (gCan.sendFrame(BUS_BODY, 0x249, out, 4)) txHlStrobeCount++;
  }

  void sendHb3C2(const uint8_t base[8], bool flashOn) {
    uint8_t out[8];
    memcpy(out, base, 8);
    if (flashOn) out[5] |= 0x80U;
    else         out[5] &= static_cast<uint8_t>(~0x80U);
    if (gCan.sendFrame(BUS_BODY, 0x3C2, out, 8)) txHlStrobeCount++;
  }

  bool     _strobeActive    = false;
  uint32_t _strobeUntilMs   = 0;
  uint8_t  _hbSource        = 0; // 0=idle, 1=0x249 left stalk, 2=0x3C2 wheel button
  bool     _hbStrobeActive      = false;
  bool     _hbBlockUntilRelease = false;
  uint32_t _hbPullStartMs   = 0;
  uint32_t _hbStrobeStartMs = 0;
  uint32_t _hbLastTxMs      = 0;
};
