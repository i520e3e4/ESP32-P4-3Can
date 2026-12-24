#pragma once
#include <Arduino.h>
#include "board_config.h"
#include "can_codec.h"
#include "config_store.h"

struct CachedCanFrame {
  uint8_t  data[8]   = {0};
  uint8_t  dlc       = 0;
  uint32_t rxMs      = 0;
  bool     valid     = false;
};

struct BusTelemetry {
  uint32_t rxFrames      = 0;
  uint32_t txFrames      = 0;
  uint32_t silentBlocked = 0;
  uint32_t lastRealRxMs  = 0;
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
  bool     isHighway      = false; // 0x238 controlledAccess && gpsRoadMatch

  // Per-role bus telemetry
  BusTelemetry bus[BUS_COUNT];

  // Stock frame templates for clean read-modify-write overrides
  CachedCanFrame f294_wheel;
  CachedCanFrame f273_vehCtrl;
  CachedCanFrame f3B3_vehCtrl2;
  CachedCanFrame f347_tripPlan;
  uint16_t       tripPlanId = 0x347; // Auto-detected: 0x082 (early HW3) or 0x347 (AMD HW3/HW4)
  CachedCanFrame f334_powertrain;
  CachedCanFrame f284_vehModes;
  CachedCanFrame f3E9_bodyCtrl;
  CachedCanFrame f249_leftStalk;
  CachedCanFrame f229_rightStalk;
  CachedCanFrame f3C2_swcMux1;
  CachedCanFrame f331_apTier;
  CachedCanFrame f3FD_apMux0;
  CachedCanFrame f3FD_apMux1;
  CachedCanFrame f370_epasParty;
  CachedCanFrame f370_epasChassis;

  bool isApActive() const {
    return apState >= 3 && apState <= 6;
  }

  bool isNoaActive() const {
    return apState == 5;
  }

  bool isPark() const {
    return (gear == 1 || gear == 0) && speedKph < 0.5f;
  }

  const char* gearLabel() const {
    switch (gear) {
      case 1: return "P";
      case 2: return "R";
      case 3: return "N";
      case 4: return "D";
      default: return (speedKph < 0.5f && (bus[BUS_BODY].rxFrames > 0 || bus[BUS_CHASSIS].rxFrames > 0)) ? "P" : "--";
    }
  }

  bool isRoleFresh(BusRole role, uint32_t nowMs) const {
    uint32_t last = bus[role].lastRealRxMs;
    return (last != 0) && ((nowMs - last) <= STOCK_SILENCE_TIMEOUT_MS);
  }

  // Load pre-sleep stock CAN frame templates into RAM right at power-on
  void restoreFromSnapshot(const CanSnapshotBlob& snap) {
    if (snap.magic != SNAPSHOT_MAGIC) return;
    if (snap.f331Dlc >= 6 && snap.f331Dlc <= 8) {
      memcpy(f331_apTier.data, snap.f331, snap.f331Dlc);
      f331_apTier.dlc   = snap.f331Dlc;
      f331_apTier.valid = true;
    }
    if (snap.f3FD0Valid) {
      memcpy(f3FD_apMux0.data, snap.f3FD0, 8);
      f3FD_apMux0.dlc   = 8;
      f3FD_apMux0.valid = true;
    }
    if (snap.f3FD1Valid) {
      memcpy(f3FD_apMux1.data, snap.f3FD1, 8);
      f3FD_apMux1.dlc   = 8;
      f3FD_apMux1.valid = true;
    }
    if (snap.f294Valid) {
      memcpy(f294_wheel.data, snap.f294, 8);
      f294_wheel.dlc   = 8;
      f294_wheel.valid = true;
    }
    if (snap.f273Valid) {
      memcpy(f273_vehCtrl.data, snap.f273, 8);
      f273_vehCtrl.dlc   = 8;
      f273_vehCtrl.valid = true;
    }
  }

  CanSnapshotBlob exportSnapshot() const {
    CanSnapshotBlob s = {};
    s.magic = SNAPSHOT_MAGIC;
    if (f331_apTier.valid && f331_apTier.dlc >= 6) {
      memcpy(s.f331, f331_apTier.data, f331_apTier.dlc);
      s.f331Dlc = f331_apTier.dlc;
    }
    if (f3FD_apMux0.valid) {
      memcpy(s.f3FD0, f3FD_apMux0.data, 8);
      s.f3FD0Valid = 1;
    }
    if (f3FD_apMux1.valid) {
      memcpy(s.f3FD1, f3FD_apMux1.data, 8);
      s.f3FD1Valid = 1;
    }
    if (f294_wheel.valid) {
      memcpy(s.f294, f294_wheel.data, 8);
      s.f294Valid = 1;
    }
    if (f273_vehCtrl.valid) {
      memcpy(s.f273, f273_vehCtrl.data, 8);
      s.f273Valid = 1;
    }
    return s;
  }

  // Automatically persist stock frame templates once captured and whenever vehicle enters sleep
  void tickSnapshotSupervisor(uint32_t nowMs) {
    bool anyAwake = isRoleFresh(BUS_BODY, nowMs) || isRoleFresh(BUS_CHASSIS, nowMs);

    // Save once as soon as live CHASSIS templates are first acquired after boot
    if (!_bootSnapChecked && f331_apTier.rxMs != 0 && f3FD_apMux0.rxMs != 0 && f3FD_apMux1.rxMs != 0) {
      _bootSnapChecked = true;
      gConfig.saveSnapshotIfChanged(exportSnapshot());
    }

    // Save when vehicle transitions from awake -> sleep silence (while USB/12V power is still alive)
    if (_wasAnyBusAwake && !anyAwake) {
      if (f331_apTier.valid || f3FD_apMux0.valid || f294_wheel.valid) {
        gConfig.saveSnapshotIfChanged(exportSnapshot());
      }
    }
    _wasAnyBusAwake = anyAwake;
  }

  void onStockFrame(BusRole role, uint32_t id, const uint8_t* d, uint8_t dlc, uint32_t nowMs) {
    bus[role].rxFrames++;
    bus[role].lastRealRxMs = nowMs;

    switch (id) {
      case 0x118: { // DI_systemStatus (8B)
        if (dlc >= 8) {
          uint8_t g = CanCodec::getBitsLE(d, 21, 3);
          if (g >= 1 && g <= 4) {
            gear = g;
          } else if ((g == 0 || g == 7) && speedKph < 0.5f) {
            // Drive inverter reports SNA (7) when parked & idle
            gear = 1;
          }
          uint8_t brk = CanCodec::getBitsLE(d, 19, 2);
          if (brk <= 1) brakeApplied = (brk == 1);
          int32_t accRaw = CanCodec::getSignedBitsLE(d, 52, 12);
          if (accRaw != -2048) accelMps2 = accRaw * 0.01f;
        }
        break;
      }

      case 0x257: { // DI_speed (8B)
        if (dlc >= 8) {
          uint32_t rawSpd = CanCodec::getBitsLE(d, 43, 13);
          if (rawSpd != 0x1FFF) {
            float s = rawSpd * 0.08f - 40.0f;
            speedKph = (s > 0.1f) ? s : 0.0f;
          }
        }
        break;
      }

      case 0x145: { // ESP_status (8B)
        if (dlc >= 6) {
          uint8_t apply = CanCodec::getBitsLE(d, 29, 2);
          if (apply == 1 || apply == 2) brakeApplied = true;
          float bar = static_cast<float>(d[5]) - 30.0f;
          brakeBar = (bar > 0.0f) ? bar : 0.0f;
        }
        break;
      }

      case 0x39D: { // IBST_status (5B)
        if (dlc >= 5) {
          uint8_t ibstBrk = CanCodec::getBitsLE(d, 16, 2);
          if (ibstBrk == 1 || ibstBrk == 2) brakeApplied = (ibstBrk >= 1);
        }
        break;
      }

      case 0x370: { // EPAS3P_sysStatus / EPAS3S_sysStatus (8B)
        if (dlc == 8 && role != BUS_BODY) {
          uint32_t rawTrq = CanCodec::getBitsBE(d, 19, 12);
          if (rawTrq != 0 && rawTrq != 0xFFF) {
            driverTorqueNm = static_cast<float>(rawTrq) * 0.01f - 20.5f;
          }
          handsOnLevel = CanCodec::getBitsLE(d, 38, 2);
          if (role == BUS_PARTY)   saveFrame(f370_epasParty, d, dlc, nowMs);
          if (role == BUS_CHASSIS) saveFrame(f370_epasChassis, d, dlc, nowMs);
        }
        break;
      }

      case 0x399: { // DAS_status (8B)
        if (dlc == 8) {
          apState      = CanCodec::getBitsLE(d, 0, 4);
          handsOnState = CanCodec::getBitsLE(d, 42, 4);
          alcState     = CanCodec::getBitsLE(d, 46, 5);
        }
        break;
      }

      case 0x24A: { // DAS_visualDebug (8B)
        if (dlc == 8) {
          plannerState  = CanCodec::getBitsLE(d, 28, 4);
          ulcInProgress = (CanCodec::getBitsLE(d, 52, 1) == 1);
          behaviorType  = CanCodec::getBitsLE(d, 56, 2);
        }
        break;
      }

      case 0x249: { // SCCM_leftStalk (4B)
        if (dlc == 4 && role == BUS_BODY) {
          saveFrame(f249_leftStalk, d, dlc, nowMs);
          uint8_t st = CanCodec::getBitsLE(d, 16, 4);
          if (st >= 1 && st <= 4) { // UP -> Right turn
            turnSignal = 2;
            manualStalkTurn = true;
            lastManualTurnMs = nowMs;
          } else if (st >= 5 && st <= 8) { // DOWN -> Left turn
            turnSignal = 1;
            manualStalkTurn = true;
            lastManualTurnMs = nowMs;
          }
        }
        break;
      }

      case 0x229: { // SCCM_rightStalk (3B)
        if (dlc == 3 && role == BUS_BODY) {
          saveFrame(f229_rightStalk, d, dlc, nowMs);
        }
        break;
      }

      case 0x3C2: { // VCLEFT_switchStatus (8B)
        if (dlc == 8 && role == BUS_BODY) {
          uint8_t mux = d[0] & 0x01U;
          if (mux == 1) {
            saveFrame(f3C2_swcMux1, d, dlc, nowMs);
            uint8_t lBtn = CanCodec::getBitsLE(d, 30, 2);
            uint8_t rBtn = CanCodec::getBitsLE(d, 44, 2);
            if (lBtn == 1 || lBtn == 2) {
              turnSignal = 1;
              manualStalkTurn = true;
              lastManualTurnMs = nowMs;
            } else if (rBtn == 1 || rBtn == 2) {
              turnSignal = 2;
              manualStalkTurn = true;
              lastManualTurnMs = nowMs;
            }
          }
        }
        break;
      }

      case 0x3E9: { // DAS_bodyControls (8B)
        if (dlc == 8 && role == BUS_BODY) {
          saveFrame(f3E9_bodyCtrl, d, dlc, nowMs);
          uint8_t ti = CanCodec::getBitsLE(d, 8, 3);
          if (ti == 1) turnSignal = 1;
          else if (ti == 2) turnSignal = 2;
          else if (ti == 0 && (nowMs - lastManualTurnMs > 1200)) turnSignal = 0;
        }
        break;
      }

      case 0x331: { // Autopilot tier / config on CHASSIS (6B)
        if (role == BUS_CHASSIS && dlc >= 6) {
          saveFrame(f331_apTier, d, dlc, nowMs);
        }
        break;
      }

      case 0x3FD: { // UI_autopilotControl (8B, mux = d[0] & 7)
        if (dlc == 8 && (role == BUS_CHASSIS || !f3FD_apMux0.valid)) {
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
          actualSeatLvl[2] = (d[5] >> 6) & 0x03U; // RL
          actualSeatLvl[3] = d[6] & 0x03U;        // RC
          actualSeatLvl[4] = (d[6] >> 2) & 0x03U; // RR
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
          if (pct <= 100) wheelDutyPct = pct;
        }
        break;
      }

      case 0x243: { // VCRIGHT_hvacStatus (8B, BODY) - real seat & wheel level + cabin temp
        if (dlc == 8 && role == BUS_BODY) {
          uint8_t mux = d[0] & 0x07U;
          if (mux == 0) {
            if (CanCodec::getBitsLE(d, 26, 1) == 1) {
              uint32_t rawCab = CanCodec::getBitsLE(d, 30, 11);
              if (rawCab < 2040) {
                cabinTempC     = rawCab * 0.1f - 40.0f;
                cabinTempValid = true;
              }
            }
          } else if (mux == 3) {
            uint8_t wl = d[3] & 0x03U;
            actualWheelLvl = (wl == 3) ? 2 : (wl == 1 ? 1 : 0);
            actualSeatLvl[1] = (d[0] >> 4) & 0x03U; // FR
          } else if (mux == 4) {
            actualSeatLvl[0] = (d[2] >> 2) & 0x03U; // FL
          }
        }
        break;
      }

      case 0x353: { // UI_status (8B, CHASSIS/BODY) - MCU CPU & PCB temperature
        if (dlc == 8) {
          int32_t pcb = CanCodec::getSignedBitsLE(d, 48, 8) + 40;
          int32_t cpu = CanCodec::getSignedBitsLE(d, 56, 8) + 40;
          if (cpu > -30 && cpu < 130 && pcb > -30 && pcb < 130) {
            mcuCpuTempC  = static_cast<int16_t>(cpu);
            mcuPcbTempC  = static_cast<int16_t>(pcb);
            mcuTempValid = true;
          }
        }
        break;
      }

      case 0x321: { // VCFRONT_sensors (8B, BODY/CHASSIS) - Coolant inlet & ambient temps
        if (dlc == 8) {
          uint32_t rawBat = CanCodec::getBitsLE(d, 0, 10);
          uint32_t rawPt  = CanCodec::getBitsLE(d, 10, 11);
          uint8_t  rawAmb = d[5];
          if (rawBat < 1020 && rawPt < 2040) {
            batInletTempC = rawBat * 0.125f - 40.0f;
            ptInletTempC  = rawPt * 0.125f - 40.0f;
            if (rawAmb != 0xFF) ambientTempC = rawAmb * 0.5f - 40.0f;
            coolantValid  = true;
          }
        }
        break;
      }

      case 0x241: { // VCFRONT_coolant (7B, BODY) - Battery & powertrain coolant pump flow (LPM)
        if (dlc >= 7 && role == BUS_BODY) {
          uint32_t bFlow = CanCodec::getBitsLE(d, 0, 9);
          uint32_t pFlow = CanCodec::getBitsLE(d, 22, 9);
          if (bFlow <= 450) batFlowLpm = bFlow * 0.1f;
          if (pFlow <= 450) ptFlowLpm  = pFlow * 0.1f;
        }
        break;
      }

      case 0x20C: { // VCRIGHT_hvacRequest (8B, BODY) - Evaporator temp, power, blower RPM
        if (dlc == 8 && role == BUS_BODY) {
          uint32_t wReq = CanCodec::getBitsLE(d, 0, 11);
          uint32_t evap = CanCodec::getBitsLE(d, 13, 11);
          uint32_t rpm  = CanCodec::getBitsLE(d, 32, 10);
          if (wReq <= 2000) evapWatts = static_cast<uint16_t>(wReq * 5U);
          if (evap < 2040)  evapTempC = evap * 0.1f - 40.0f;
          if (rpm <= 1020)  blowerRpm = static_cast<uint16_t>(rpm * 5U);
        }
        break;
      }

      case 0x395: { // DIR_oilPump (8B, BODY/PARTY) - Rear drive unit oil temp & flow
        if (dlc >= 4 && d[3] != 0xFF) {
          rearOilTempC   = static_cast<int16_t>(d[3]) - 40;
          rearOilFlowLpm = d[2] * 0.1f;
          rearOilValid   = true;
        }
        break;
      }

      case 0x2A4: { // PCS_thermalStatus (8B, BODY) - PCS DCDC & Charger temp
        if (dlc == 8 && role == BUS_BODY) {
          int32_t rawA  = CanCodec::getSignedBitsLE(d, 0, 11);
          int32_t rawB  = CanCodec::getSignedBitsLE(d, 11, 11);
          int32_t rawC  = CanCodec::getSignedBitsLE(d, 22, 11);
          int32_t rawDc = CanCodec::getSignedBitsLE(d, 33, 11);
          int32_t hotChg = max(rawA, max(rawB, rawC));
          if (rawDc > -1000 && rawDc < 1000) {
            pcsDcdcTempC = rawDc * 0.1f + 40.0f;
            pcsChgTempC  = hotChg * 0.1f + 40.0f;
            pcsTempValid = true;
          }
        }
        break;
      }

      case 0x201: { // VCFRONT_status (8B) - Pumps, Fan & Octovalve mode
        if (dlc == 8) {
          uint8_t mux = d[0] & 0x07U;
          if (mux == 0) {
            pumpBatRpm    = static_cast<uint16_t>(CanCodec::getBitsLE(d, 3, 8) * 30U);
            pumpPtRpm     = static_cast<uint16_t>(CanCodec::getBitsLE(d, 11, 8) * 30U);
            radFanRpm     = static_cast<uint16_t>(CanCodec::getBitsLE(d, 19, 8) * 40U);
            thVitalsValid = true;
          } else if (mux == 1) {
            valveMode   = CanCodec::getBitsLE(d, 32, 2);
            hpReqMode   = CanCodec::getBitsLE(d, 51, 3);
            thModeValid = true;
          }
        }
        break;
      }

      case 0x376: { // DIF_temperature (8B) - Front Drive Inverter stator
        if (dlc == 8 && (d[0] & 0x07U) == 0 && d[3] != 0) {
          invFrontTempC = static_cast<int16_t>(d[3]) - 40;
          invFrontValid = true;
        }
        break;
      }

      case 0x315: { // DIR_temperature (8B) - Rear Drive Inverter stator
        if (dlc == 8 && (d[0] & 0x07U) == 0 && d[3] != 0) {
          invRearTempC = static_cast<int16_t>(d[3]) - 40;
          invRearValid = true;
        }
        break;
      }

      case 0x3FC: { // APP_boardTemperatures (8B, CHASSIS) - fallback if 0x5E9 m171 absent
        if (dlc >= 1 && d[0] != 0 && !apTempValid) {
          int16_t tBoard = static_cast<int16_t>(d[0]) - 128;
          if (tBoard > -30 && tBoard < 130) {
            apSocTempC  = tBoard;
            apTempValid = true;
          }
        }
        break;
      }

      case 0x238: { // UI_driverAssistMapData (8B) - Highway / controlled-access road context
        if (dlc >= 5) {
          bool gpsMatch   = ((d[3] >> 4) & 0x01U) != 0;
          bool ctrlAccess = ((d[4] >> 5) & 0x01U) != 0;
          isHighway = (gpsMatch && ctrlAccess);
        }
        break;
      }

      case 0x5E9: { // APP_alertLog (8B, CHASSIS) - AP computer chip temps (mux 171)
        if (dlc >= 6 && role == BUS_CHASSIS) {
          uint16_t alertId = CanCodec::getBitsLE(d, 0, 14);
          if (alertId == 171) {
            int16_t tA = static_cast<int16_t>(d[2]) - 128;
            int16_t tB = static_cast<int16_t>(d[3]) - 128;
            int16_t tP = static_cast<int16_t>(d[4]) - 128;
            int16_t mx = max(tA, max(tB, tP));
            if (mx > -30 && mx < 130) {
              apSocTempC  = mx;
              apTempValid = true;
            }
          }
        }
        break;
      }

      case 0x499: { // APP_cameraTemperatures (8B, CHASSIS) - fallback if 0x5E9 m171 not active
        if (dlc >= 5 && role == BUS_CHASSIS && !apTempValid) {
          int16_t tCam = static_cast<int16_t>(d[3]) - 60;
          if (tCam > -30 && tCam < 120) {
            apSocTempC  = tCam;
            apTempValid = true;
          }
        }
        break;
      }

      case 0x332: { // BMS_bmbMinMax (6B, BODY/VEH)
        if (dlc >= 6 && (d[0] & 0x03U) == 0) {
          if (d[2] != 0xFF && d[4] != 0xFF) {
            battTempMaxC  = d[2] * 0.5f - 40.0f;
            battTempMinC  = d[3] * 0.5f - 40.0f;
            battTempAvgC  = d[4] * 0.5f - 40.0f;
            battTempValid = true;
          }
        }
        break;
      }

      case 0x312: { // BMS_thermalStatus (8B, BODY/VEH)
        if (dlc == 8 && (d[0] & 0x03U) == 0) {
          // Note: bit 30 is BMS_activeHeatingWorthwhile (advisory), not active heater state
          if (!battTempValid) {
            uint32_t minRaw = CanCodec::getBitsLE(d, 32, 10);
            uint32_t maxRaw = CanCodec::getBitsLE(d, 43, 11);
            if (minRaw < 1000 && maxRaw < 2000) {
              battTempMinC  = minRaw * 0.2f - 40.0f;
              battTempMaxC  = maxRaw * 0.1f - 40.0f;
              battTempAvgC  = (battTempMinC + battTempMaxC) * 0.5f;
              battTempValid = true;
            }
          }
        }
        break;
      }

      case 0x082:
      case 0x347: { // UI_tripPlanning (8B, BODY) - 0x082 on early HW3, 0x347 on newer HW3/HW4
        if (dlc == 8 && role == BUS_BODY) {
          if (id == 0x082 || tripPlanId != 0x082) {
            tripPlanId = static_cast<uint16_t>(id);
            saveFrame(f347_tripPlan, d, dlc, nowMs);
          }
        }
        break;
      }

      case 0x334: { // UI_powertrainControl (8B, BODY/CHASSIS)
        if (dlc == 8 && (role == BUS_BODY || !f334_powertrain.valid)) {
          saveFrame(f334_powertrain, d, dlc, nowMs);
          stockPedalMap = CanCodec::getBitsLE(d, 5, 2);
        }
        break;
      }

      case 0x284: { // UI_vehicleModes (8B, BODY/CHASSIS)
        if (dlc == 8 && (role == BUS_BODY || !f284_vehModes.valid)) {
          saveFrame(f284_vehModes, d, dlc, nowMs);
        }
        break;
      }

      default:
        break;
    }
  }

private:
  bool _bootSnapChecked = false;
  bool _wasAnyBusAwake  = false;

  static void saveFrame(CachedCanFrame& slot, const uint8_t* d, uint8_t dlc, uint32_t nowMs) {
    memcpy(slot.data, d, dlc);
    slot.dlc   = dlc;
    slot.rxMs  = nowMs;
    slot.valid = true;
  }
};

extern VehicleState gState;
