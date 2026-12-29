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
      _pulsing  = false;
      _lastEndMs = nowMs;
      return;
    }

    const uint32_t elapsed = nowMs - _pulseStartMs;
    const uint32_t totalMs = static_cast<uint32_t>(_rampInMs) + _holdMs + _rampOutMs;
    if (elapsed >= totalMs) {
      _pulsing   = false;
      _lastEndMs = nowMs;
      return;
    }

    // Smooth human-like trapezoid: ramp-in -> hold -> ramp-out
    float env = 1.0f;
    uint8_t hoLvl = _handsOnLevel;
    if (elapsed < _rampInMs) {
      env = static_cast<float>(elapsed) / static_cast<float>(_rampInMs);
    } else if (elapsed > static_cast<uint32_t>(_rampInMs) + _holdMs) {
      const uint32_t rem = totalMs - elapsed;
      env = static_cast<float>(rem) / static_cast<float>(_rampOutMs);
    } else {
      hoLvl = 2U; // Peak hold reports confident hands-on
    }

    const float magNm    = _peakNm * env;
    const float targetNm = _positiveDir ? magNm : -magNm;

    uint8_t out[8];
    memcpy(out, d, 8);

    // Increment 4-bit counter at bits 48..51 (d[6] low nibble)
    uint8_t cnt = (out[6] + 1U) & 0x0FU;
    out[6] = (out[6] & 0xF0U) | cnt;

    // EPAS3P_torsionBarTorque: 19|12@0+ (0.01, -20.5) Nm
    int32_t rawTrq = static_cast<int32_t>(roundf((targetNm + 20.5f) * 100.0f));
    rawTrq = constrain(rawTrq, 100, 4000);
    CanCodec::setBitsBE(out, 19, 12, static_cast<uint32_t>(rawTrq));

    // EPAS3P_handsOnLevel: 38|2@1+
    CanCodec::setBitsLE(out, 38, 2, hoLvl);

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

    // Yield immediately to real human steering torque
    if (fabsf(gState.driverTorqueNm) > 1.25f) {
      _pulsing   = false;
      _lastEndMs = nowMs;
      return;
    }

    if (_pulsing) {
      const uint32_t totalMs = static_cast<uint32_t>(_rampInMs) + _holdMs + _rampOutMs;
      if ((nowMs - _pulseStartMs) >= totalMs) {
        _pulsing   = false;
        _lastEndMs = nowMs;
      }
      return;
    }

    // Trigger promptly on DAS hands-on request (>=2) or naturally every 2.4..5.2s
    const uint32_t idleMs = nowMs - _lastEndMs;
    const bool urgentNag  = (gState.handsOnState >= 2) && (idleMs >= 600U);
    const bool preventive = (idleMs >= _nextWaitMs);

    if (urgentNag || preventive) {
      _pulsing      = true;
      _pulseStartMs = nowMs;
      const uint32_t r = (nowMs * 2654435761UL) ^ (pulseCount * 2246822519UL);
      // ~65% chance to keep the same resting-hand side, ~35% chance to alternate
      if ((r % 100U) >= 65U) _positiveDir = !_positiveDir;

      if (urgentNag) {
        _rampInMs     = static_cast<uint16_t>(180U + ((r >> 4) % 101U));  // 180..280 ms
        _holdMs       = static_cast<uint16_t>(750U + ((r >> 8) % 451U));  // 750..1200 ms
        _rampOutMs    = static_cast<uint16_t>(280U + ((r >> 12) % 221U)); // 280..500 ms
        _peakNm       = 1.75f + static_cast<float>((r >> 16) % 41U) * 0.01f; // 1.75..2.15 Nm
        _handsOnLevel = 2U;
      } else {
        _rampInMs     = static_cast<uint16_t>(260U + ((r >> 4) % 201U));  // 260..460 ms
        _holdMs       = static_cast<uint16_t>(650U + ((r >> 8) % 501U));  // 650..1150 ms
        _rampOutMs    = static_cast<uint16_t>(300U + ((r >> 12) % 261U)); // 300..560 ms
        _peakNm       = 1.50f + static_cast<float>((r >> 16) % 56U) * 0.01f; // 1.50..2.05 Nm
        _handsOnLevel = 1U;
      }
      _nextWaitMs = 2400U + ((r >> 20) % 2801U); // 2.4..5.2 s
      pulseCount++;
    }
  }

  bool isPulsing() const { return _pulsing; }

private:
  bool     _pulsing      = false;
  bool     _positiveDir  = true;
  uint8_t  _handsOnLevel = 1U;
  uint16_t _rampInMs     = 320U;
  uint16_t _holdMs       = 850U;
  uint16_t _rampOutMs    = 400U;
  float    _peakNm       = 1.70f;
  uint32_t _pulseStartMs = 0;
  uint32_t _lastEndMs    = 0;
  uint32_t _nextWaitMs   = 2800U;
};
