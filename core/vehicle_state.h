#pragma once
#include <Arduino.h>
#include "board_config.h"
#include "can_codec.h"
#include "config_store.h"
#include "diag_log.h"

struct CachedCanFrame {
  uint8_t  data[8]   = {0};
  uint8_t  dlc       = 0;
  uint32_t rxMs      = 0;
  bool     valid     = false;
};

struct BusTelemetry {
  uint32_t rxFrames      = 0;
  uint32_t sessionRx = 0, sessionStartMs = 0;
  uint32_t txFrames      = 0;
  uint32_t silentBlocked = 0;
  uint32_t lastRealRxMs  = 0;
  uint32_t lastOwnIdMs   = 0;
  uint32_t rxErr         = 0;
  uint32_t txErr         = 0;
  uint32_t busErr        = 0;
  uint8_t  detectedRole  = 0xFF; // 0xFF=unknown, 0..2=detected BusRole
  uint8_t  mismatchHits  = 0;
  uint8_t  selfTest      = 0;    // 0=untested, 1=ok, 2=stuck_low, 3=short_or_open
  bool     driverInstalled = false;
  bool     busOff          = false;
};

class VehicleState {
public:
  // Core driving telemetry
  uint8_t  gear           = 0;     // 0: --, 1: P, 2: R, 3: N, 4: D
  float    speedKph       = 0.0f;
  float    accelMps2      = 0.0f;
  bool     brakeApplied   = false;
  float    brakeBar       = 0.0f;
  float    driverTorqueNm = 0.0f;
  uint8_t  handsOnLevel   = 0;

  // Autopilot & lane-change telemetry
  uint8_t  apState        = 0;     // 3..6 = Active Autosteer / Nav / FSD
  uint8_t  handsOnState   = 0;     // >=2 = Hands-on required / warning
  uint8_t  alcState       = 0;     // DAS_autoLaneChangeState (0x399)
  uint8_t  plannerState   = 0;     // DAS_plannerState (0x24A)
  uint8_t  behaviorType   = 0;     // 2 = Left LC, 3 = Right LC (0x24A)
  bool     ulcInProgress  = false;
  uint8_t  turnSignal     = 0;     // 0 = Off, 1 = Left, 2 = Right
  bool     manualStalkTurn = false;
  uint32_t lastManualTurnMs = 0;

  // Battery & cabin thermal feedback
  bool     battTempValid  = false;
  float    battTempAvgC   = 0.0f;
  float    battTempMinC   = 0.0f;
  float    battTempMaxC   = 0.0f;
  bool     battHeatActive = false;

  bool     wheelHeaterOn  = false;
  uint8_t  wheelDutyPct   = 0;
  uint8_t  actualWheelLvl = 0;     // 0=Off, 1=Low, 2=High
  uint8_t  actualSeatLvl[5] = {0}; // FL, FR, RL, RC, RR (0..3)
  uint8_t  stockWheelLvl  = 0;     // 0=Off, 1=Auto, 2=Lvl1, 3=Lvl2 (from stock 0x294)
  uint8_t  stockPedalMap  = 0;     // 0=Chill, 1=Standard/Sport, 2=Performance

  // Thermal management & compute unit chip temperatures
  bool     mcuTempValid   = false;
  int16_t  mcuCpuTempC    = 0;     // 0x353 UI_cpuTemperature
  int16_t  mcuPcbTempC    = 0;     // 0x353 UI_pcbTemperature
  bool     apTempValid    = false;
  int16_t  apSocTempC     = 0;     // 0x5E9 m171 / 0x499 fallback
  bool     coolantValid   = false;
  float    batInletTempC  = 0.0f;  // 0x321 VCFRONT_tempCoolantBatInlet
  float    ptInletTempC   = 0.0f;  // 0x321 VCFRONT_tempCoolantPTInlet
  float    ambientTempC   = 0.0f;  // 0x321 VCFRONT_tempAmbientFiltered
  float    batFlowLpm     = 0.0f;  // 0x241 VCFRONT_coolantFlowBatActual
  float    ptFlowLpm      = 0.0f;  // 0x241 VCFRONT_coolantFlowPTActual
  bool     cabinTempValid = false;
  float    cabinTempC     = 0.0f;  // 0x243 m0 VCRIGHT_hvacCabinTempEst
  float    evapTempC      = 0.0f;  // 0x20C VCRIGHT_tempEvaporator
  uint16_t blowerRpm      = 0;     // 0x20C VCRIGHT_hvacBlowerSpeedRPMReq
  uint16_t evapWatts      = 0;     // 0x20C VCRIGHT_wattsDemandEvap
  bool     rearOilValid   = false;
  int16_t  rearOilTempC   = 0;     // 0x395 DIR_oilPumpFluidT
  float    rearOilFlowLpm = 0.0f;  // 0x395 DIR_oilPumpFlowActual
  bool     pcsTempValid   = false;
  float    pcsDcdcTempC   = 0.0f;  // 0x2A4 PCS_dcdcTemp
  float    pcsChgTempC    = 0.0f;  // 0x2A4 PCS_chgPhA/B/C max
  bool     invFrontValid  = false;
  int16_t  invFrontTempC  = 0;     // 0x376 DIF_statorT
  bool     invRearValid   = false;
  int16_t  invRearTempC   = 0;     // 0x315 DIR_statorT
  bool     thVitalsValid  = false;
  uint16_t pumpBatRpm     = 0;     // 0x201 m0
  uint16_t pumpPtRpm      = 0;     // 0x201 m0
  uint16_t radFanRpm      = 0;     // 0x201 m0
  bool     thModeValid    = false;
  uint8_t  valveMode      = 0;     // 0x201 m1: 0=Series, 1=Parallel, 2=Blend, 3=Ambient
  uint8_t  hpReqMode      = 0;     // 0x201 m1: 2=Series Bypass
  bool     highwayValid   = false;
  bool     isHighway      = false; // 0x238 controlledAccess && gpsRoadMatch

  // Per-role bus telemetry
  BusTelemetry bus[BUS_COUNT];

  // Live session templates (all cleared on invalidate / sleep / recovery)
  CachedCanFrame f294_wheel;
  CachedCanFrame f273_vehCtrl;
  CachedCanFrame f3B3_vehCtrl2;
  CachedCanFrame f347_tripPlan;
  CachedCanFrame f331_apTier;
  CachedCanFrame f3FD_apMux0;
  CachedCanFrame f3FD_apMux1;
  CachedCanFrame f249_leftStalk;
  CachedCanFrame f229_rightStalk;
  CachedCanFrame f3C2_swcMux1;
  uint16_t tripPlanId = 0; // Unknown until an eligible observation this session.

  bool gearValid = false, speedValid = false, brakeValid = false, torqueValid = false;
  bool apValid = false, turnValid = false;
  bool battAvgMeasured = false; // false for the 0x312 display estimate
  bool battHeatValid = false;
  bool battHeatRequestValid = false, battHeatRequested = false;
  bool wheelFeedbackValid = false, wheelLevelValid = false;
  bool seatFeedbackValid[5] = {};
  bool ambientValid = false, flowValid = false, evapValid = false;
  bool pedalValid = false;
  uint16_t apTempSource = 0; // 0x5E9 processor, 0x3FC board, 0x499 camera

  bool isApActive() const {
    return apValid && millis() - _apMs <= AP_MS && apState >= 3 && apState <= 6;
  }

  // Ordinary autosteer is one of several active AP states.
  bool isBasicApActive() const {
    return isApActive() && apState == 3;
  }

  bool isNoaActive() const {
    return isApActive() && apState == 5;
  }

  bool laneProposal() const {
    return isNoaActive() && millis() - _plannerMs <= PLANNER_MS &&
           plannerState == 3 && (behaviorType == 2 || behaviorType == 3);
  }

  bool isPark() const {
    const uint32_t now = millis();
    // Block if fresh speed >= 0.5 km/h or fresh gear is R(2)/N(3)/D(4).
    // Allow when parked & idle (even if PARTY 0x257 or HV 0x118 is asleep/SNA),
    // but never treat a sudden signal dropout right after R/N/D or motion as Park.
    if (speedValid && (now - _speedMs <= DRIVE_MS) && fabsf(speedKph) >= 0.5f) return false;
    if (gearValid  && (now - _gearMs  <= DRIVE_MS)) {
      return gear == 1 && isRoleFresh(BUS_BODY, now);
    }
    if (_hadNonPark && (now - _lastNonParkMs <= 5000)) return false;
    return isRoleFresh(BUS_BODY, now);
  }

  const char* gearLabel() const {
    if (!gearValid || millis() - _gearMs > DRIVE_MS) return "--";
    switch (gear) {
      case 1: return "P";
      case 2: return "R";
      case 3: return "N";
      case 4: return "D";
      default: return "--";
    }
  }

  bool isRoleFresh(BusRole role, uint32_t nowMs) const {
    if (role >= BUS_COUNT || bus[role].busOff) return false;
    uint32_t last = bus[role].lastRealRxMs;
    return last != 0 && nowMs - last <= STOCK_SILENCE_TIMEOUT_MS;
  }

  bool hasRoleMismatch(BusRole role) const {
    return role < BUS_COUNT && bus[role].detectedRole < BUS_COUNT && bus[role].detectedRole != role;
  }

  bool anyRoleMismatch() const {
    for (uint8_t i = 0; i < BUS_COUNT; ++i) {
      if (hasRoleMismatch(static_cast<BusRole>(i))) return true;
    }
    return false;
  }

  void logDiag(DiagEventType type, uint8_t detail, uint8_t raw0 = 0, uint8_t raw1 = 0, uint32_t nowMs = 0) const {
    gDiag.pushRaw(static_cast<uint8_t>(type), detail, apState, alcState, turnSignal,
                  handsOnState, apValid, anyRoleMismatch(), gConfig.cfg.busAutoMap != 0,
                  brakeApplied, speedValid, speedKph, torqueValid, driverTorqueNm,
                  raw0, raw1, nowMs ? nowMs : millis());
  }

  // Topology changes, sleep and recovery end the old session. Keep counters,
  // not liveness or previously accepted evidence.
  void invalidate() {
    VehicleState clean;
    for (unsigned i = 0; i < BUS_COUNT; ++i) {
      clean.bus[i] = bus[i];
      clean.bus[i].lastRealRxMs = 0;
      clean.bus[i].lastOwnIdMs  = 0;
      clean.bus[i].sessionRx = clean.bus[i].sessionStartMs = 0;
      clean.bus[i].detectedRole = 0xFF;
      clean.bus[i].mismatchHits = 0;
    }
    *this = clean;
  }

  void expire(uint32_t now) {
    if (now - _gearMs > DRIVE_MS) {
      gearValid = false;
      gear = 0;
      accelMps2 = 0;
    }
    if (now - _speedMs > DRIVE_MS) {
      speedValid = false;
      speedKph = 0;
    }
    if (now - _torqueMs > 250) {
      torqueValid = false;
      driverTorqueNm = 0;
      handsOnLevel = 0;
    }
    refreshBrake(now);
    if (now - _apMs > AP_MS) clearAp();
    if (now - _plannerMs > PLANNER_MS) clearPlanner();
    if (now - _turnMs > 350) {
      turnValid = false;
      turnSignal = 0;
    }
    if (now - lastManualTurnMs > 350) manualStalkTurn = false;
    if (now - _highwayMs > 3000) {
      highwayValid = false;
      isHighway = false;
    }
    if (now - _pedalMs > 2000) {
      pedalValid = false;
      stockPedalMap = 0;
    }
    expireFrame(f294_wheel, now);
    expireFrame(f273_vehCtrl, now);
    expireFrame(f3B3_vehCtrl2, now);
    expireFrame(f347_tripPlan, now);
    expireFrame(f331_apTier, now);
    expireFrame(f3FD_apMux0, now);
    expireFrame(f3FD_apMux1, now);
    expireFrame(f249_leftStalk, now);
    expireFrame(f229_rightStalk, now);
    expireFrame(f3C2_swcMux1, now);
    if (!f294_wheel.valid) stockWheelLvl = 0;
    if (now - _wheelMs > THERMAL_MS) {
      wheelFeedbackValid = wheelHeaterOn = false;
      wheelDutyPct = 0;
    }
    if (now - _rightSeatMs > THERMAL_MS) {
      wheelLevelValid = seatFeedbackValid[1] = false;
      actualWheelLvl = actualSeatLvl[1] = 0;
    }
    if (now - _leftSeatMs > THERMAL_MS) {
      seatFeedbackValid[0] = false;
      actualSeatLvl[0] = 0;
    }
    if (now - _mcuMs > THERMAL_MS) mcuTempValid = false;
    if (now - _apTempMs > THERMAL_MS) {
      apTempValid = false;
      apTempSource = 0;
    }
    if (now - _coolantMs > THERMAL_MS) coolantValid = ambientValid = false;
    if (now - _flowMs > THERMAL_MS) {
      flowValid = false;
      batFlowLpm = ptFlowLpm = 0;
    }
    if (now - _cabinMs > THERMAL_MS) cabinTempValid = false;
    if (now - _evapMs > THERMAL_MS) {
      evapValid = false;
      evapTempC = 0;
      blowerRpm = evapWatts = 0;
    }
    if (now - _oilMs > THERMAL_MS) rearOilValid = false;
    if (now - _pcsMs > THERMAL_MS) pcsTempValid = false;
    if (now - _invFrontMs > THERMAL_MS) invFrontValid = false;
    if (now - _invRearMs > THERMAL_MS) invRearValid = false;
    if (now - _vitalsMs > THERMAL_MS) thVitalsValid = false;
    if (now - _modeMs > THERMAL_MS) thModeValid = false;
    if (now - _battMs > THERMAL_MS) battTempValid = battAvgMeasured = false;
    refreshHeating(now);
  }

  void onStockFrame(BusRole role, uint32_t id, const uint8_t* d, uint8_t dlc, uint32_t nowMs) {
    if (role >= BUS_COUNT || !d || !dlc || dlc > 8 || id > 0x7ff || bus[role].busOff) return;
    if (!bus[role].sessionRx) bus[role].sessionStartMs = nowMs;
    if (bus[role].sessionRx < UINT32_MAX) ++bus[role].sessionRx;
    bus[role].rxFrames++;
    bus[role].lastRealRxMs = nowMs;

    // Profile-independent exclusive CAN ID fingerprint to catch swapped BODY/CHASSIS/PARTY wiring
    uint8_t expRole = 0xFF;
    if (id == 0x243 || id == 0x343 || id == 0x332) expRole = BUS_BODY;
    else if (id == 0x331 || id == 0x3FD || id == 0x145) expRole = BUS_CHASSIS;
    else if (id == 0x257 || id == 0x370) expRole = BUS_PARTY;
    if (expRole != 0xFF) {
      if (expRole == role) {
        bus[role].lastOwnIdMs  = nowMs;
        bus[role].mismatchHits = 0;
        bus[role].detectedRole = role;
      } else {
        // Wait 3s after session start (boot/wake) so bridged frames never lock out cold-boot 0x331
        const bool warmedUp  = (bus[role].sessionStartMs != 0) && (nowMs - bus[role].sessionStartMs >= 3000U);
        const bool ownAbsent = (bus[role].lastOwnIdMs == 0) || (nowMs - bus[role].lastOwnIdMs > 3000U);
        if (warmedUp && ownAbsent) {
          if (bus[role].mismatchHits < 10) ++bus[role].mismatchHits;
          if (bus[role].mismatchHits >= 5 && bus[role].detectedRole != expRole) {
            bus[role].detectedRole = expRole;
            logDiag(DIAG_BUS_EVENT, 1, static_cast<uint8_t>(role), expRole, nowMs);
          }
        }
      }
    }

    const bool yl = gConfig.cfg.profile == PROFILE_MODEL_YL;
    const BusRole dasBus = yl ? BUS_PARTY : BUS_CHASSIS;
    switch (id) {
      case 0x118: { // DI_systemStatus. Invalid/SNA gear never means parked.
        if (role != dasBus) return;
        uint8_t raw = dlc >= 7 ? (d[2] >> 5) & 7 : 0;
        gearValid = raw >= 1 && raw <= 4;
        gear = gearValid ? raw : 0;
        _gearMs = nowMs;
        if (gearValid) {
          if (gear != 1) {
            _hadNonPark = true;
            _lastNonParkMs = nowMs;
          } else if (!speedValid || fabsf(speedKph) < 0.5f) {
            _hadNonPark = false;
          }
        }
        int32_t acc = dlc == 8 ? CanCodec::getSignedBitsLE(d, dlc, 52, 12) : -2048;
        accelMps2 = acc != -2048 ? acc * 0.01f : 0.0f;
        break;
      }

      case 0x257: { // PARTY DI_vehicleSpeed, signed physical units.
        if (role != BUS_PARTY) return;
        uint32_t raw = dlc >= 3 ? CanCodec::getBitsLE(d, dlc, 12, 12) : 0xfff;
        speedValid = raw != 0xfff;
        speedKph = speedValid ? (static_cast<int32_t>(raw) - 500) * 0.08f : 0.0f;
        _speedMs = nowMs;
        if (speedValid && fabsf(speedKph) >= 0.5f) {
          _hadNonPark = true;
          _lastNonParkMs = nowMs;
        }
        break;
      }

      // Keep brake sources independent and supersede only matching observations.
      // DI_systemStatus cannot release an active brake reported by either.
      case 0x145:
      case 0x39D: {
        if (role != BUS_CHASSIS) return;
        if (id == 0x145) {
          _espBrake.observeBrake(dlc == 8 ? (d[3] >> 5) & 3 : 0, nowMs);
          brakeBar = _espBrake.valid && d[5] > 30 && d[5] != 0xff ? d[5] - 30 : 0;
        } else {
          _boosterBrake.observeBrake(dlc == 3 || dlc == 5 ? d[2] & 3 : 0, nowMs);
        }
        refreshBrake(nowMs);
        break;
      }

      case 0x370: {
        if (role != BUS_PARTY) return;
        const uint32_t raw = dlc == 8 ? CanCodec::getBitsBE(d, dlc, 19, 12) : 0xfff;
        torqueValid = raw > 0 && raw < 4094 && !(d[0] & 4);
        driverTorqueNm = torqueValid ? (static_cast<int32_t>(raw) - 2050) * 0.01f : 0.0f;
        handsOnLevel = torqueValid ? CanCodec::getBitsLE(d, dlc, 38, 2) : 0;
        _torqueMs = nowMs;
        break;
      }

      case 0x399: {
        if (role != dasBus) return;
        const uint8_t raw = d[0] & 15;
        if (dlc < 6 || !(raw <= 6 || raw == 8 || raw == 9 || raw == 14)) {
          clearAp();
          break;
        }
        const uint8_t prevAp = apState;
        const uint8_t prevAlc = alcState;
        const bool wasValid = apValid;
        if (raw != 5 || !apValid || nowMs - _apMs > AP_MS) clearPlanner();
        apValid = true;
        _apMs = nowMs;
        apState = raw;
        handsOnState = CanCodec::getBitsLE(d, dlc, 42, 4);
        alcState = dlc >= 7 ? CanCodec::getBitsLE(d, dlc, 46, 5) : 0;
        if (wasValid && raw != prevAp && (raw >= 3 || prevAp >= 3)) {
          logDiag(DIAG_AP_CHANGE, prevAp, apValid ? 1 : 0, gear, nowMs);
        }
        if (wasValid && alcState != prevAlc && (isApActive() || alcState != 0 || prevAlc != 0)) {
          logDiag(DIAG_ALC_CHANGE, prevAlc, plannerState, behaviorType, nowMs);
        }
        break;
      }

      case 0x24A: {
        if (role != dasBus) return;
        if (dlc != 8 || !apValid || apState != 5 || nowMs - _apMs > AP_MS) {
          clearPlanner();
          break;
        }
        _plannerMs = nowMs;
        plannerState = CanCodec::getBitsLE(d, dlc, 28, 4);
        ulcInProgress = CanCodec::getBitsLE(d, dlc, 52, 1);
        behaviorType = CanCodec::getBitsLE(d, dlc, 56, 2);
        break;
      }

      case 0x3F5: { // Actual indicator state, independent of momentary stalk/button presses.
        if (role != BUS_CHASSIS || yl) return;
        const uint8_t left = d[0] & 3, right = (d[0] >> 2) & 3;
        const uint8_t prevTurn = turnSignal;
        const bool prevValid = turnValid;
        turnValid = dlc == 8 && left < 3 && right < 3;
        turnSignal = turnValid && ((left != 0) != (right != 0)) ? (left ? 1 : 2) : 0;
        _turnMs = nowMs;
        if (prevValid && turnValid && turnSignal != prevTurn && (isApActive() || speedKph >= 15.0f)) {
          logDiag(DIAG_TURN, prevTurn, manualStalkTurn ? 1 : 0, gConfig.cfg.apTierMode, nowMs);
        }
        break;
      }

      case 0x249:
      case 0x3C2: {
        if (role != BUS_BODY) return;
        if (id == 0x249 && dlc == 4) {
          saveFrame(f249_leftStalk, d, dlc, nowMs);
          const uint8_t st = d[2] & 15;
          manualStalkTurn = st >= 1 && st <= 8;
        } else if (id == 0x3C2 && dlc == 8 && (d[0] & 3) == 1) {
          saveFrame(f3C2_swcMux1, d, dlc, nowMs);
          manualStalkTurn = ((d[3] >> 6) == 2) || (((d[5] >> 4) & 3) == 2);
        } else break;
        if (manualStalkTurn) lastManualTurnMs = nowMs;
        break;
      }

      case 0x229: { // SCCM_rightStalk (3B, BODY)
        if (role == BUS_BODY && dlc == 3) {
          saveFrame(f229_rightStalk, d, dlc, nowMs);
        }
        break;
      }

      case 0x331: { // Autopilot tier / config on CHASSIS (6..8B)
        if (role == BUS_CHASSIS && dlc >= 6) {
          saveFrame(f331_apTier, d, dlc, nowMs);
        }
        break;
      }

      case 0x3FD: { // UI_autopilotControl (8B, CHASSIS)
        if (role == BUS_CHASSIS && dlc == 8) {
          uint8_t mux = d[0] & 0x07U;
          if (mux == 0) saveFrame(f3FD_apMux0, d, dlc, nowMs);
          else if (mux == 1) saveFrame(f3FD_apMux1, d, dlc, nowMs);
        }
        break;
      }

      case 0x294: { // UI_vehicleControl3 (8B, BODY)
        if (dlc == 8 && role == BUS_BODY) {
          saveFrame(f294_wheel, d, dlc, nowMs);
          bool autoReq = (d[1] & 0x02U) != 0;
          uint8_t rawWl = (d[1] >> 2) & 0x03U;
          stockWheelLvl = autoReq ? 1U : ((rawWl == 3U) ? 3U : (rawWl == 1U ? 2U : 0U));
        }
        break;
      }

      case 0x273: { // UI_vehicleControl (8B, BODY)
        if (dlc == 8 && role == BUS_BODY) {
          saveFrame(f273_vehCtrl, d, dlc, nowMs);
          // Rear seat command levels are requests, not measured feedback.
        }
        break;
      }

      case 0x3B3: { // UI_vehicleControl2 (8B, BODY)
        if (dlc == 8 && role == BUS_BODY) {
          saveFrame(f3B3_vehCtrl2, d, dlc, nowMs);
        }
        break;
      }

      case 0x343: { // VCRIGHT_status (8B, BODY) - real steering heater PWM
        if (dlc == 8 && role == BUS_BODY) {
          wheelHeaterOn = ((d[6] & 0x80U) != 0);
          uint8_t pct   = d[7] & 0x7FU;
          wheelFeedbackValid = pct <= 100;
          wheelDutyPct = wheelFeedbackValid ? pct : 0;
          if (!wheelFeedbackValid) wheelHeaterOn = false;
          _wheelMs = nowMs;
        }
        break;
      }

      case 0x243: { // VCRIGHT_hvacStatus (8B, BODY) - real seat & wheel level + cabin temp
        if (dlc == 8 && role == BUS_BODY) {
          uint8_t mux = d[0] & 0x07U;
          if (mux == 0) {
            cabinTempValid = false;
            if (CanCodec::getBitsLE(d, dlc, 26, 1) == 1) {
              uint32_t rawCab = CanCodec::getBitsLE(d, dlc, 30, 11);
              if (rawCab < 2040) {
                cabinTempC     = rawCab * 0.1f - 40.0f;
                cabinTempValid = true;
                _cabinMs = nowMs;
              }
            }
          } else if (mux == 3) {
            uint8_t wl = d[3] & 0x03U;
            actualWheelLvl = (wl == 3) ? 2 : (wl == 1 ? 1 : 0);
            _rightSeatMs = nowMs;
            wheelLevelValid = seatFeedbackValid[1] = true;
            actualSeatLvl[1] = (d[0] >> 4) & 0x03U; // FR
          } else if (mux == 4) {
            _leftSeatMs = nowMs;
            seatFeedbackValid[0] = true;
            actualSeatLvl[0] = (d[2] >> 2) & 0x03U; // FL
          }
        }
        break;
      }

      case 0x353: { // UI_status (8B, CHASSIS/BODY) - MCU CPU & PCB temperature
        if (dlc == 8 && role != BUS_PARTY) {
          int32_t pcb = CanCodec::getSignedBitsLE(d, dlc, 48, 8) + 40;
          int32_t cpu = CanCodec::getSignedBitsLE(d, dlc, 56, 8) + 40;
          if (cpu > -30 && cpu < 130 && pcb > -30 && pcb < 130) {
            mcuCpuTempC  = static_cast<int16_t>(cpu);
            mcuPcbTempC  = static_cast<int16_t>(pcb);
            mcuTempValid = true;
            _mcuMs = nowMs;
          }
        }
        break;
      }

      case 0x321: { // VCFRONT_sensors (8B, BODY/CHASSIS) - Coolant inlet & ambient temps
        if (dlc == 8 && role != BUS_PARTY) {
          uint32_t rawBat = CanCodec::getBitsLE(d, dlc, 0, 10);
          uint32_t rawPt  = CanCodec::getBitsLE(d, dlc, 10, 11);
          uint8_t  rawAmb = d[3];
          coolantValid = ambientValid = false;
          if (rawBat < 1020 && rawPt < 2040) {
            batInletTempC = rawBat * 0.125f - 40.0f;
            ptInletTempC  = rawPt * 0.125f - 40.0f;
            ambientValid = rawAmb != 0 && rawAmb != 0xff;
            ambientTempC = ambientValid ? rawAmb * 0.5f - 40.0f : 0;
            coolantValid  = true;
            _coolantMs = nowMs;
          }
        }
        break;
      }

      case 0x241: { // VCFRONT_coolant (7B, BODY) - Battery & powertrain coolant pump flow (LPM)
        if (dlc >= 7 && role == BUS_BODY) {
          uint32_t bFlow = CanCodec::getBitsLE(d, dlc, 0, 9);
          uint32_t pFlow = CanCodec::getBitsLE(d, dlc, 22, 9);
          flowValid = bFlow <= 450 && pFlow <= 450;
          batFlowLpm = flowValid ? bFlow * 0.1f : 0;
          ptFlowLpm = flowValid ? pFlow * 0.1f : 0;
          _flowMs = nowMs;
        }
        break;
      }

      case 0x20C: { // VCRIGHT_hvacRequest (8B, BODY) - Evaporator temp, power, blower RPM
        if (dlc == 8 && role == BUS_BODY) {
          uint32_t wReq = CanCodec::getBitsLE(d, dlc, 0, 11);
          uint32_t evap = CanCodec::getBitsLE(d, dlc, 13, 11);
          uint32_t rpm  = CanCodec::getBitsLE(d, dlc, 32, 10);
          evapValid = wReq <= 2000 && evap < 2040 && rpm <= 1020;
          evapWatts = evapValid ? static_cast<uint16_t>(wReq * 5U) : 0;
          evapTempC = evapValid ? evap * 0.1f - 40.0f : 0;
          blowerRpm = evapValid ? static_cast<uint16_t>(rpm * 5U) : 0;
          _evapMs = nowMs;
        }
        break;
      }

      case 0x395: { // DIR_oilPump (8B, BODY/PARTY) - Rear drive unit oil temp & flow
        if (role != BUS_CHASSIS && dlc >= 4 && d[3] != 0xFF) {
          rearOilTempC   = static_cast<int16_t>(d[3]) - 40;
          rearOilFlowLpm = d[2] * 0.1f;
          rearOilValid   = true;
          _oilMs = nowMs;
        }
        break;
      }

      case 0x2A4: { // PCS_thermalStatus (8B, BODY) - PCS DCDC & Charger temp
        if (dlc == 8 && role == BUS_BODY) {
          int32_t rawA  = CanCodec::getSignedBitsLE(d, dlc, 0, 11);
          int32_t rawB  = CanCodec::getSignedBitsLE(d, dlc, 11, 11);
          int32_t rawC  = CanCodec::getSignedBitsLE(d, dlc, 22, 11);
          int32_t rawDc = CanCodec::getSignedBitsLE(d, dlc, 33, 11);
          int32_t hotChg = max(rawA, max(rawB, rawC));
          if (rawDc > -1000 && rawDc < 1000) {
            pcsDcdcTempC = rawDc * 0.1f + 40.0f;
            pcsChgTempC  = hotChg * 0.1f + 40.0f;
            pcsTempValid = true;
            _pcsMs = nowMs;
          }
        }
        break;
      }

      case 0x201: { // VCFRONT_status (8B) - Pumps, Fan & Octovalve mode
        if (dlc == 8 && role == BUS_BODY) {
          uint8_t mux = d[0] & 0x07U;
          if (mux == 0) {
            pumpBatRpm    = static_cast<uint16_t>(CanCodec::getBitsLE(d, dlc, 3, 8) * 30U);
            pumpPtRpm     = static_cast<uint16_t>(CanCodec::getBitsLE(d, dlc, 11, 8) * 30U);
            radFanRpm     = static_cast<uint16_t>(CanCodec::getBitsLE(d, dlc, 19, 8) * 40U);
            thVitalsValid = true;
            _vitalsMs = nowMs;
          } else if (mux == 1) {
            valveMode   = CanCodec::getBitsLE(d, dlc, 32, 2);
            hpReqMode   = CanCodec::getBitsLE(d, dlc, 51, 3);
            thModeValid = true;
            _modeMs = nowMs;
          }
        }
        break;
      }

      case 0x376: { // DIF_temperature (8B) - Front Drive Inverter stator
        if (role == BUS_BODY && dlc == 8 && (d[0] & 0x07U) == 0 && d[3] != 0 && d[3] != 0xff) {
          invFrontTempC = static_cast<int16_t>(d[3]) - 40;
          invFrontValid = true;
          _invFrontMs = nowMs;
        }
        break;
      }

      case 0x315: { // DIR_temperature (8B) - Rear Drive Inverter stator
        if (role == BUS_BODY && dlc == 8 && (d[0] & 0x07U) == 0 && d[3] != 0 && d[3] != 0xff) {
          invRearTempC = static_cast<int16_t>(d[3]) - 40;
          invRearValid = true;
          _invRearMs = nowMs;
        }
        break;
      }

      case 0x3FC: { // APP_boardTemperatures (8B, CHASSIS) - fallback if 0x5E9 m171 absent
        if (role == BUS_CHASSIS && d[0] != 0)
          updateApTemp(id, static_cast<int16_t>(d[0]) - 128, nowMs);
        break;
      }

      case 0x238: { // UI_driverAssistMapData (8B) - Highway / controlled-access road context
        if (dlc >= 5 && role == BUS_CHASSIS) {
          _highwayMs = nowMs;
          highwayValid = true;
          bool gpsMatch   = ((d[3] >> 4) & 0x01U) != 0;
          bool ctrlAccess = ((d[4] >> 5) & 0x01U) != 0;
          isHighway = (gpsMatch && ctrlAccess);
        }
        break;
      }

      case 0x5E9: { // APP_alertLog (8B, CHASSIS) - AP computer chip temps (mux 171)
        if (dlc >= 6 && role == BUS_CHASSIS) {
          uint16_t alertId = CanCodec::getBitsLE(d, dlc, 0, 14);
          if (alertId == 171) {
            int16_t tA = static_cast<int16_t>(d[2]) - 128;
            int16_t tB = static_cast<int16_t>(d[3]) - 128;
            int16_t tP = static_cast<int16_t>(d[4]) - 128;
            int16_t mx = max(tA, max(tB, tP));
            updateApTemp(id, mx, nowMs);
          }
        }
        break;
      }

      case 0x499: { // APP_cameraTemperatures (8B, CHASSIS) - fallback if 0x5E9 m171 not active
        if (dlc >= 5 && role == BUS_CHASSIS && d[3] != 0xff)
          updateApTemp(id, static_cast<int16_t>(d[3]) - 60, nowMs);
        break;
      }

      case 0x332: { // BMS pack thermistor minimum, maximum and measured mean.
        if (role != BUS_BODY || (d[0] & 3) != 0) return;
        battAvgMeasured = dlc >= 6 && d[2] != 0xff && d[3] <= d[4] && d[4] <= d[2];
        battTempValid = battAvgMeasured;
        if (battAvgMeasured) {
          battTempMaxC = d[2] * 0.5f - 40;
          battTempMinC = d[3] * 0.5f - 40;
          battTempAvgC = d[4] * 0.5f - 40;
          _battMs = nowMs;
        }
        break;
      }

      case 0x312: { // Display estimate only. Do not use midpoint for automatic heat control.
        if (role != BUS_BODY || dlc != 8 || (d[0] & 3) != 0) return;
        if (battAvgMeasured && nowMs - _battMs <= THERMAL_MS) break;
        battAvgMeasured = false;
        const uint32_t lo = CanCodec::getBitsLE(d, dlc, 32, 10);
        const uint32_t hi = CanCodec::getBitsLE(d, dlc, 43, 11);
        battTempValid = lo * 2 <= hi && hi < 1275;
        if (battTempValid) {
          battTempMinC = lo * 0.2f - 40;
          battTempMaxC = hi * 0.1f - 40;
          battTempAvgC = (battTempMinC + battTempMaxC) * 0.5f;
          _battMs = nowMs;
        }
        break;
      }

      case 0x082:
      case 0x347: { // BODY trip planning. A charger alert can share the second ID.
        if (role != BUS_BODY || dlc != 8) return;
        if (id == 0x347 && (tripPlanId == 0x082 || (d[5] & 0xfc))) return;
        tripPlanId = static_cast<uint16_t>(id);
        saveFrame(f347_tripPlan, d, dlc, nowMs);
        refreshHeating(nowMs);
        break;
      }

      case 0x2E5:
      case 0x266: { // Actual stator heating power. Only reliable on the 0x082 layout.
        if (role != BUS_BODY || dlc != 8) return;
        auto& side = id == 0x2E5 ? _frontHeat : _rearHeat;
        side.valid = d[4] != 0xff;
        side.active = side.valid && d[4] > 0;
        side.ms = nowMs;
        refreshHeating(nowMs);
        break;
      }

      case 0x3A1: { // Vehicle-side heating power target, distinct from actual heat feedback.
        if (role != BUS_BODY || dlc != 8 || (d[0] & 1) != 1) return;
        uint8_t power = d[5] >> 1;
        battHeatRequestValid = power != 127;
        battHeatRequested = battHeatRequestValid && power != 0;
        _heatRequestMs = nowMs;
        break;
      }

      case 0x334: {
        if (dlc == 8 && role == BUS_BODY) {
          stockPedalMap = CanCodec::getBitsLE(d, dlc, 5, 2);
          pedalValid = stockPedalMap < 3;
          _pedalMs = nowMs;
        }
        break;
      }

      default:
        break;
    }
  }

private:
  static constexpr uint32_t DRIVE_MS = 500;
  static constexpr uint32_t AP_MS = 1000;
  static constexpr uint32_t PLANNER_MS = 2000;
  static constexpr uint32_t THERMAL_MS = 5000;
  uint32_t _gearMs = 0, _speedMs = 0, _torqueMs = 0, _turnMs = 0, _pedalMs = 0;
  uint32_t _lastNonParkMs = 0;
  bool     _hadNonPark = false;
  uint32_t _apMs = 0, _plannerMs = 0, _highwayMs = 0;
  uint32_t _battMs = 0, _heatRequestMs = 0;
  uint32_t _wheelMs = 0, _leftSeatMs = 0, _rightSeatMs = 0;
  uint32_t _mcuMs = 0, _apTempMs = 0, _coolantMs = 0, _flowMs = 0;
  uint32_t _cabinMs = 0, _evapMs = 0, _oilMs = 0, _pcsMs = 0;
  uint32_t _invFrontMs = 0, _invRearMs = 0, _vitalsMs = 0, _modeMs = 0;

  struct Feedback {
    bool valid = false;
    bool active = false;
    uint32_t ms = 0;
    void expire(uint32_t now, uint32_t timeout) {
      if (now - ms > timeout) active = valid = false;
    }
    void observeBrake(uint8_t code, uint32_t now) {
      valid = code == 1 || code == 2;
      active = code == 2;
      ms = now;
    }
  };
  Feedback _espBrake, _boosterBrake, _frontHeat, _rearHeat;

  void refreshBrake(uint32_t now) {
    _espBrake.expire(now, 250);
    _boosterBrake.expire(now, 250);
    if (!_espBrake.valid) brakeBar = 0;
    brakeApplied = _espBrake.active || _boosterBrake.active;
    brakeValid = (_espBrake.valid || _boosterBrake.valid) &&
                 !(_espBrake.valid && _boosterBrake.valid && _espBrake.active != _boosterBrake.active);
  }

  void refreshHeating(uint32_t now) {
    _frontHeat.expire(now, 2000);
    _rearHeat.expire(now, 2000);
    battHeatValid = tripPlanId == 0x082 && (_frontHeat.valid || _rearHeat.valid);
    battHeatActive = battHeatValid && (_frontHeat.active || _rearHeat.active);
    if (now - _heatRequestMs > 2000) battHeatRequested = battHeatRequestValid = false;
  }

  void clearAp() {
    apValid = false;
    handsOnState = alcState = apState = 0;
    clearPlanner();
  }

  void clearPlanner() {
    plannerState = behaviorType = 0;
    ulcInProgress = false;
  }

  void updateApTemp(uint16_t id, int16_t temp, uint32_t now) {
    if (temp <= -30 || temp >= 130) return;
    if (apTempValid && now - _apTempMs <= THERMAL_MS) {
      if (apTempSource == 0x5E9 && id != 0x5E9) return;
      if (apTempSource == 0x3FC && id == 0x499) return;
    }
    apSocTempC = temp;
    apTempValid = true;
    apTempSource = id;
    _apTempMs = now;
  }

  static void expireFrame(CachedCanFrame& slot, uint32_t now) {
    if (slot.valid && now - slot.rxMs > STOCK_SILENCE_TIMEOUT_MS) slot = {};
  }

  static void saveFrame(CachedCanFrame& slot, const uint8_t* d, uint8_t dlc, uint32_t nowMs) {
    if (dlc != sizeof(slot.data)) return;
    memcpy(slot.data, d, dlc);
    slot.dlc = dlc;
    slot.rxMs = nowMs;
    slot.valid = true;
  }
};

extern VehicleState gState;
