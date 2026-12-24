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
  uint8_t  stockPedalMap  = 0;     // 0=Chill, 1=Standard/Sport, 2=Performance

  // Per-role bus telemetry
  BusTelemetry bus[BUS_COUNT];

  // Stock frame templates for clean read-modify-write overrides
  CachedCanFrame f294_wheel;
  CachedCanFrame f273_vehCtrl;
  CachedCanFrame f3B3_vehCtrl2;
  CachedCanFrame f347_tripPlan;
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

  bool isPark() const {
    return gear == 1 && speedKph < 0.5f;
  }

  const char* gearLabel() const {
    switch (gear) {
      case 1: return "P";
      case 2: return "R";
      case 3: return "N";
      case 4: return "D";
      default: return "--";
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
          if (g >= 1 && g <= 4) gear = g;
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

      case 0x243: { // VCRIGHT_hvacStatus (8B, BODY) - real seat & wheel level
        if (dlc == 8 && role == BUS_BODY) {
          uint8_t mux = d[0] & 0x07U;
          if (mux == 3) {
            uint8_t wl = d[3] & 0x03U;
            actualWheelLvl = (wl == 3) ? 2 : (wl == 1 ? 1 : 0);
            actualSeatLvl[1] = (d[0] >> 4) & 0x03U; // FR
          } else if (mux == 4) {
            actualSeatLvl[0] = (d[2] >> 2) & 0x03U; // FL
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
          battHeatActive = (CanCodec::getBitsLE(d, 30, 1) == 1);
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

      case 0x347: { // UI_tripPlanning (8B, BODY)
        if (dlc == 8 && role == BUS_BODY) {
          saveFrame(f347_tripPlan, d, dlc, nowMs);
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
