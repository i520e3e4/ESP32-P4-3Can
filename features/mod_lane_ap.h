#pragma once
#include <Arduino.h>
#include <math.h>
#include "../core/board_config.h"
#include "../core/can_codec.h"
#include "../core/config_store.h"
#include "../core/vehicle_state.h"
#include "../core/twai_manager.h"

class ModLaneAndAp {
public:
  uint32_t autoBlinkerCount = 0;
  uint32_t autoResumeCount  = 0;

  void cancel() {
    _blinkerDir        = 0;
    _waitingLaneFinish = false;
    _stalkStage        = 0;
    _swcResumeActive   = false;
    _prevApActive      = false;
  }

  void onRxFrame(BusRole role, uint32_t id, const uint8_t* d, uint8_t dlc, uint32_t nowMs) {
    if (role != BUS_BODY || !gConfig.cfg.modelConfirmed) return;

    // Follow-override left stalk (0x249) during NOA auto-blinker injection
    if (id == 0x249 && dlc == 4 && _blinkerDir != 0 && nowMs <= _blinkerEndMs) {
      if (!profileIsStalkless(gConfig.cfg.profile)) {
        sendLeftStalkPulse(d, _blinkerDir);
      }
    }

    // Follow-override steering wheel button mux1 (0x3C2) on stalkless vehicles
    if (id == 0x3C2 && dlc == 8 && (d[0] & 0x01U) == 1) {
      if (_blinkerDir != 0 && nowMs <= _blinkerEndMs && profileIsStalkless(gConfig.cfg.profile)) {
        uint8_t out[8];
        memcpy(out, d, 8);
        // 30|2@1+ Left turn button, 44|2@1+ Right turn button (1 = SOFT_PRESS)
        if (_blinkerDir == 1) CanCodec::setBitsLE(out, 30, 2, 1U);
        else                  CanCodec::setBitsLE(out, 44, 2, 1U);
        gCan.sendFrame(BUS_BODY, 0x3C2, out, 8);
      } else if (_swcResumeActive && nowMs <= _swcResumeEndMs && profileIsStalkless(gConfig.cfg.profile)) {
        uint8_t out[8];
        memcpy(out, d, 8);
        // Right scroll button press + double-press flag + valid QF
        CanCodec::setBitsLE(out, 12, 2, 2U); // SWITCH_ON
        CanCodec::setBitsLE(out, 42, 1, 1U); // DoublePress
        CanCodec::setBitsLE(out, 52, 1, 1U); // QF VALID
        gCan.sendFrame(BUS_BODY, 0x3C2, out, 8);
      }
    }

    // Follow-override right stalk (0x229) during Continuous AP double-pull re-engage
    if (id == 0x229 && dlc == 3 && _stalkStage > 0 && !profileIsStalkless(gConfig.cfg.profile)) {
      uint8_t statusVal = (_stalkStage == 1 || _stalkStage == 3) ? 4U : 0U; // 4 = DOWN_2
      sendRightStalkFrame(d, statusVal);
    }
  }

  void tick(uint32_t nowMs) {
    if (!gConfig.cfg.modelConfirmed) {
      cancel();
      return;
    }
    tickAutoBlinker(nowMs);
    tickContinuousAp(nowMs);
  }

private:
  // NOA Auto Blinker state
  uint8_t  _blinkerDir        = 0; // 0=idle, 1=left, 2=right
  uint32_t _blinkerEndMs      = 0;
  uint32_t _lastAutoBlinkerMs = 0;
  uint32_t _lastBlinkerTxMs   = 0;

  // Continuous AP state
  bool     _prevApActive      = false;
  bool     _waitingLaneFinish = false;
  uint32_t _disengageMs       = 0;
  uint32_t _centeredSinceMs   = 0;
  uint8_t  _stalkStage        = 0; // 0=idle, 1=pull1, 2=gap, 3=pull2
  uint32_t _stageEndMs        = 0;
  uint32_t _lastStalkTxMs     = 0;
  bool     _swcResumeActive   = false;
  uint32_t _swcResumeEndMs    = 0;

  void sendLeftStalkPulse(const uint8_t base[4], uint8_t dir) {
    uint8_t out[4];
    memcpy(out, base, 4);
    uint8_t cnt = (out[1] + 1U) & 0x0FU;
    out[1] = (out[1] & 0xF0U) | cnt;
    // SCCM_turnIndicatorStalkStatus (16|4@1+): 5 = DOWN_0_5 (Left), 1 = UP_0_5 (Right)
    uint8_t stalkVal = (dir == 1) ? 5U : 1U;
    CanCodec::setBitsLE(out, 16, 4, stalkVal);
    CanCodec::signLeftStalk249(out);
    gCan.sendFrame(BUS_BODY, 0x249, out, 4);
  }

  void sendRightStalkFrame(const uint8_t base[3], uint8_t stalkStatus) {
    uint8_t out[3];
    memcpy(out, base, 3);
    uint8_t cnt = (out[1] + 1U) & 0x0FU;
    out[1] = (out[1] & 0xF0U) | cnt;
    // SCCM_rightStalkStatus (12|3@1+): 4 = DOWN_2, 0 = IDLE
    CanCodec::setBitsLE(out, 12, 3, stalkStatus);
    CanCodec::signRightStalk229(out);
    gCan.sendFrame(BUS_BODY, 0x229, out, 3);
  }

  void tickAutoBlinker(uint32_t nowMs) {
    if (_blinkerDir != 0) {
      if (nowMs > _blinkerEndMs || !gConfig.cfg.autoBlinker || !gState.isApActive()) {
        _blinkerDir = 0;
        return;
      }
      if (!profileIsStalkless(gConfig.cfg.profile) && gState.f249_leftStalk.valid && (nowMs - _lastBlinkerTxMs >= 25)) {
        _lastBlinkerTxMs = nowMs;
        sendLeftStalkPulse(gState.f249_leftStalk.data, _blinkerDir);
      }
      return;
    }

    if (!gConfig.cfg.driveEnabled() || !gConfig.cfg.autoBlinker || !gState.laneProposal() || !gState.speedValid || gState.speedKph < 30.0f) return;
    const bool yl = gConfig.cfg.profile == PROFILE_MODEL_YL;
    const bool turnConfirmedOff = yl ? !gState.manualStalkTurn : (gState.turnValid && gState.turnSignal == 0);
    if (!turnConfirmedOff || (nowMs - _lastAutoBlinkerMs) < 4500) return;

    // Fresh NOA lane change proposal waiting for turn signal confirmation
    uint8_t reqDir = (gState.behaviorType == 2) ? 1 : ((gState.behaviorType == 3) ? 2 : 0);

    if (reqDir != 0) {
      _blinkerDir        = reqDir;
      _blinkerEndMs      = nowMs + 380;
      _lastAutoBlinkerMs = nowMs;
      _lastBlinkerTxMs   = 0;
      autoBlinkerCount++;
      gState.logDiag(DIAG_BLINKER, reqDir, gState.plannerState, gState.behaviorType, nowMs);
    }
  }

  void tickContinuousAp(uint32_t nowMs) {
    bool apNow = gState.isApActive();

    if (!gConfig.cfg.continuousAp) {
      _waitingLaneFinish = false;
      _stalkStage        = 0;
      _swcResumeActive   = false;
      _prevApActive      = apNow;
      return;
    }

    // Cancel immediately on unknown state, brake application, low speed, or non-D gear
    if (!gState.apValid || !gState.gearValid || gState.gear != 4 ||
        !gState.speedValid || gState.speedKph < 20.0f ||
        !gState.brakeValid || gState.brakeApplied || !gState.torqueValid) {
      if (_waitingLaneFinish || _stalkStage > 0 || _swcResumeActive) {
        uint8_t reason = (gState.brakeValid && gState.brakeApplied) ? 3 :
                         (!gState.gearValid || gState.gear != 4) ? 6 : 4;
        gState.logDiag(DIAG_RESUME, reason, gState.gear, 0, nowMs);
      }
      _waitingLaneFinish = false;
      _stalkStage        = 0;
      _swcResumeActive   = false;
      _prevApActive      = apNow;
      return;
    }

    // Detect AP disengagement caused by driver's manual turn-signal lane change
    if (_prevApActive && !apNow) {
      bool signaled = (gState.turnSignal != 0) ||
                      (gState.manualStalkTurn && (nowMs - gState.lastManualTurnMs <= 2500));
      if (signaled) {
        _waitingLaneFinish = true;
        _disengageMs       = nowMs;
        _centeredSinceMs   = 0;
        gState.logDiag(DIAG_RESUME, 1, gState.turnSignal, gState.manualStalkTurn ? 1 : 0, nowMs);
      }
    }
    _prevApActive = apNow;

    if (apNow) {
      _waitingLaneFinish = false;
      _stalkStage        = 0;
      _swcResumeActive   = false;
      return;
    }

    // Execute active stalk double-pull state machine
    if (_stalkStage > 0) {
      if (nowMs >= _stageEndMs) {
        _stalkStage++;
        if (_stalkStage > 3) {
          _stalkStage = 0;
        } else {
          _stageEndMs = nowMs + ((_stalkStage == 2) ? 120 : 140);
        }
      } else if (gState.f229_rightStalk.valid && (nowMs - _lastStalkTxMs >= 30)) {
        _lastStalkTxMs = nowMs;
        uint8_t val = (_stalkStage == 1 || _stalkStage == 3) ? 4U : 0U;
        sendRightStalkFrame(gState.f229_rightStalk.data, val);
      }
      return;
    }

    if (_swcResumeActive && nowMs > _swcResumeEndMs) {
      _swcResumeActive = false;
    }

    if (!_waitingLaneFinish) return;

    // Expire after 12 seconds if driver didn't complete lane change
    if ((nowMs - _disengageMs) > 12000) {
      _waitingLaneFinish = false;
      gState.logDiag(DIAG_RESUME, 5, 0, 0, nowMs);
      return;
    }

    // Wait at least 1.2s after disengage, blinker confirmed off, and steering stabilized for 650 ms
    const bool yl = gConfig.cfg.profile == PROFILE_MODEL_YL;
    const bool turnConfirmedOff = yl ? !gState.manualStalkTurn : (gState.turnValid && gState.turnSignal == 0);
    if ((nowMs - _disengageMs) >= 1200 && turnConfirmedOff && fabsf(gState.driverTorqueNm) < 1.4f) {
      if (_centeredSinceMs == 0) {
        _centeredSinceMs = nowMs;
      } else if ((nowMs - _centeredSinceMs) >= 650) {
        _waitingLaneFinish  = false;
        gState.manualStalkTurn = false;
        autoResumeCount++;
        gState.logDiag(DIAG_RESUME, 2, profileIsStalkless(gConfig.cfg.profile) ? 1 : 0, 0, nowMs);

        if (profileIsStalkless(gConfig.cfg.profile)) {
          _swcResumeActive = true;
          _swcResumeEndMs  = nowMs + 160;
        } else if (gState.f229_rightStalk.valid) {
          _stalkStage    = 1;
          _stageEndMs    = nowMs + 140;
          _lastStalkTxMs = 0;
        }
      }
    } else {
      _centeredSinceMs = 0;
    }
  }
};
