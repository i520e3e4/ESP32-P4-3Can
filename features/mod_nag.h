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
    if (!gConfig.cfg.driveEnabled() || !gConfig.cfg.nagKiller || !_pulsing) return;

    // Abort immediately if AP turned off, speed/torque unknown, car stopped, or driver steers
    if (!gState.isApActive() || !gState.speedValid || gState.speedKph < 0.5f ||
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

    // EPAS3P_handsOnLevel: 38|2@1+ -> 1
    CanCodec::setBitsLE(out, 38, 2, 1U);

    CanCodec::signChecksumLastByte(0x370, out, 8);
    gCan.sendFrame(role, 0x370, out, 8);
  }

  void tick(uint32_t nowMs) {
    if (!gConfig.cfg.driveEnabled() || !gConfig.cfg.nagKiller || !gState.isApActive() ||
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

    // Trigger promptly on DAS hands-on request (>=2) or gently every 9.2s preventively
    bool urgentNag  = (gState.handsOnState >= 2) && ((nowMs - _lastPulseMs) >= 1400);
    bool preventive = ((nowMs - _lastPulseMs) >= 9200);

    if (urgentNag || preventive) {
      _pulsing     = true;
      _lastPulseMs = nowMs;
      _positiveDir = !_positiveDir;
      // Organic variation in duration (220..300 ms) and amplitude (0.68..0.86 Nm)
      uint32_t jitter    = (nowMs ^ (pulseCount * 73U)) & 0x3FU;
      _pulseEndMs        = nowMs + 220U + (jitter % 80U);
      _targetAmplitudeNm = 0.68f + (static_cast<float>(jitter % 19U) * 0.01f);
      pulseCount++;
    }
  }

  bool isPulsing() const { return _pulsing; }

private:
  bool     _pulsing           = false;
  bool     _positiveDir       = true;
  float    _targetAmplitudeNm = 0.75f;
  uint32_t _pulseEndMs        = 0;
  uint32_t _lastPulseMs       = 0;
};
