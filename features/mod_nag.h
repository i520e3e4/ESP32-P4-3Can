#pragma once
#include <Arduino.h>
#include <math.h>
#include "../core/can_codec.h"
#include "../core/config_store.h"
#include "../core/vehicle_state.h"
#include "../core/twai_manager.h"

class ModNagKiller {
public:
  uint32_t pulseCount = 0;

  void cancel() {
    _pulsing = false;
  }

  void onRxFrame(BusRole role, uint32_t id, const uint8_t* d, uint8_t dlc, uint32_t nowMs) {
    if (id != 0x370 || dlc != 8 || role == BUS_BODY) return;
    if (!gConfig.cfg.modelConfirmed || !gConfig.cfg.nagKiller || !_pulsing) return;

    // Abort immediately if AP turned off, braking, non-D gear, speed/torque unknown, stopped, or driver steers
    if (!gState.isApActive() || gState.brakeApplied || (gState.gearValid && gState.gear != 4) ||
        !gState.speedValid || gState.speedKph < 0.5f ||
        !gState.torqueValid || fabsf(gState.driverTorqueNm) > 1.25f) {
      _pulsing = false;
      return;
    }

    if (nowMs > _pulseEndMs) {
      _pulsing = false;
      return;
    }

    uint8_t out[8];
    memcpy(out, d, 8);

    // Increment 4-bit counter at bits 48..51 (d[6] low nibble)
    uint8_t cnt = (out[6] + 1U) & 0x0FU;
    out[6] = (out[6] & 0xF0U) | cnt;

    // EPAS3P_torsionBarTorque: 19|12@0+ (0.01, -20.5) Nm
    float targetNm = _positiveDir ? _targetAmplitudeNm : -_targetAmplitudeNm;
    int32_t rawTrq = static_cast<int32_t>(roundf((targetNm + 20.5f) * 100.0f));
    rawTrq = constrain(rawTrq, 100, 4000);
    CanCodec::setBitsBE(out, 19, 12, static_cast<uint32_t>(rawTrq));

    // EPAS3P_handsOnLevel: 38|2@1+ -> 1 (preventive) or 2 (urgent clear)
    CanCodec::setBitsLE(out, 38, 2, _handsOnLevel);

    CanCodec::signChecksumLastByte(0x370, out, 8);
    gCan.sendFrame(role, 0x370, out, 8);
  }

  void tick(uint32_t nowMs) {
    if (!gConfig.cfg.modelConfirmed || !gConfig.cfg.nagKiller || !gState.isApActive() ||
        gState.brakeApplied || (gState.gearValid && gState.gear != 4) ||
        !gState.speedValid || gState.speedKph < 0.5f || !gState.torqueValid) {
      _pulsing = false;
      return;
    }

    // Yield to real human steering torque
    if (fabsf(gState.driverTorqueNm) > 1.25f) {
      _pulsing     = false;
      _lastPulseMs = nowMs;
      return;
    }

    if (_pulsing) {
      if (nowMs > _pulseEndMs) _pulsing = false;
      return;
    }

    // Trigger promptly on DAS hands-on request (>=2) or gently every 7.0..10.5s preventively
    bool urgentNag  = (gState.handsOnState >= 2) && ((nowMs - _lastPulseMs) >= 900U);
    bool preventive = ((nowMs - _lastPulseMs) >= _nextPreventiveMs);

    if (urgentNag || preventive) {
      _pulsing     = true;
      _lastPulseMs = nowMs;
      _positiveDir = !_positiveDir;
      uint32_t jitter = (nowMs ^ (pulseCount * 73U)) & 0xFFU;
      if (urgentNag) {
        // Stronger clear pulse when AP actually raises hands-on prompt (still far below ~2.5-3.2 Nm disengage)
        _pulseEndMs        = nowMs + 450U + (jitter % 170U); // 450..620 ms
        _targetAmplitudeNm = 1.25f + (static_cast<float>(jitter % 31U) * 0.01f); // 1.25..1.55 Nm
        _handsOnLevel      = 2U;
      } else {
        // Gentle preventive pulse with randomized 7.0..10.5s cadence
        _pulseEndMs        = nowMs + 320U + (jitter % 120U); // 320..440 ms
        _targetAmplitudeNm = 0.95f + (static_cast<float>(jitter % 21U) * 0.01f); // 0.95..1.15 Nm
        _handsOnLevel      = 1U;
      }
      _nextPreventiveMs = 7000U + ((jitter * 137U) % 3501U); // 7.0..10.5 s
      pulseCount++;
    }
  }

  bool isPulsing() const { return _pulsing; }

private:
  bool     _pulsing           = false;
  bool     _positiveDir       = true;
  uint8_t  _handsOnLevel      = 1U;
  float    _targetAmplitudeNm = 1.00f;
  uint32_t _pulseEndMs        = 0;
  uint32_t _lastPulseMs       = 0;
  uint32_t _nextPreventiveMs  = 8500U;
};
