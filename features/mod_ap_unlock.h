#pragma once
#include <Arduino.h>
#include "../core/board_config.h"
#include "../core/config_store.h"
#include "../core/vehicle_state.h"
#include "../core/twai_manager.h"

class ModApUnlock {
public:
  uint32_t tx331Count = 0;
  uint32_t tx3FDCount = 0;
  uint32_t tx238Count = 0;
  uint32_t tx7FFCount = 0;

  void onRxFrame(BusRole role, uint32_t id, const uint8_t* d, uint8_t dlc, uint32_t nowMs) {
    // R79 +-85m Summon country override: UI_driverAssistMapData (0x238) + GTW_carConfig (0x7FF mux 1)
    if ((role == BUS_CHASSIS || role == BUS_BODY) && dlc == 8 &&
        gConfig.cfg.apTierMode >= 2 && gConfig.cfg.summon85m) {
      if (id == 0x238) {
        uint8_t out[8];
        memcpy(out, d, 8);
        if (apply238CountryUS(out)) {
          if (gCan.sendFrame(role, 0x238, out, 8)) tx238Count++;
        }
        if (role == BUS_BODY) return;
      } else if (id == 0x7FF) {
        if (d[0] == 0x01U && d[2] >= 'A' && d[2] <= 'Z' && d[3] >= 'A' && d[3] <= 'Z' &&
            (d[2] != 'S' || d[3] != 'U')) {
          uint8_t out[8];
          memcpy(out, d, 8);
          out[2] = 'S'; // Little-endian "US" (0x5553)
          out[3] = 'U';
          if (gCan.sendFrame(role, 0x7FF, out, 8)) tx7FFCount++;
        } else if (d[0] == 0x03U && (d[1] & 0x0FU) <= 10U && (d[1] & 0x0FU) != 0U) {
          uint8_t out[8];
          memcpy(out, d, 8);
          out[1] = static_cast<uint8_t>(out[1] & 0xF0U); // GTW_mapRegion = 0 (US)
          if (gCan.sendFrame(role, 0x7FF, out, 8)) tx7FFCount++;
        }
        if (role == BUS_BODY) return;
      }
    }

    if (role != BUS_CHASSIS) return;

    // Sub-millisecond wake-up restore on the very first genuine CHASSIS frame
    if (!_chassisWasFresh && gConfig.cfg.fastBootRestore) {
      _chassisWasFresh = true;
      pushImmediate();
      _last331BurstMs = nowMs;
    }

    // 1. 0x331 tier override on CHASSIS (0x12 = 2+2, 0x1B = 3+3)
    if (id == 0x331 && dlc >= 6) {
      uint8_t target = target331Byte0();
      if (target != 0 && d[0] != target) {
        send331Override(d, dlc, target);
      }
      return;
    }

    // 2. UI_autopilotControl (0x3FD) mux 0 & mux 1 follow-override (+ Post-MUX2 mux1 reinjection)
    if (id == 0x3FD && dlc == 8) {
      uint8_t mux = d[0] & 0x07U;
      if (mux == 2 && gConfig.cfg.apTierMode >= 2 && gConfig.cfg.summon85m && gState.f3FD_apMux1.valid) {
        memcpy(_reinforce3FD, gState.f3FD_apMux1.data, 8);
        if (apply3FDOverrides(_reinforce3FD)) {
          _reinforce3FDAtMs    = nowMs + 150;
          _reinforce3FDPending = true;
        }
        return;
      }
      uint8_t out[8];
      memcpy(out, d, 8);
      if (apply3FDOverrides(out)) {
        if (memcmp(out, d, 8) != 0) {
          if (gCan.sendFrame(BUS_CHASSIS, 0x3FD, out, 8)) {
            tx3FDCount++;
            memcpy(_reinforce3FD, out, 8);
            _reinforce3FDAtMs = nowMs + 15;
            _reinforce3FDPending = true;
          }
        }
      }
    }
  }

  void tick(uint32_t nowMs) {
    bool chassisFresh = gState.isRoleFresh(BUS_CHASSIS, nowMs);

    // Instant wake-up restore: the very first millisecond CHASSIS wakes up, push cached snapshot immediately
    if (chassisFresh && !_chassisWasFresh && gConfig.cfg.fastBootRestore) {
      pushImmediate();
      _last331BurstMs = nowMs;
    }
    _chassisWasFresh = chassisFresh;

    // 15 ms delayed reinforcement for 0x3FD
    if (_reinforce3FDPending && nowMs >= _reinforce3FDAtMs) {
      _reinforce3FDPending = false;
      if (gCan.sendFrame(BUS_CHASSIS, 0x3FD, _reinforce3FD, 8)) {
        tx3FDCount++;
      }
    }

    // 100 ms periodic 0x331 override on CHASSIS (strictly gated by 3s bus freshness in gCan)
    uint8_t target = target331Byte0();
    if (target != 0 && chassisFresh && (nowMs - _last331BurstMs >= 100)) {
      _last331BurstMs = nowMs;
      if (gState.f331_apTier.valid) {
        send331Override(gState.f331_apTier.data, gState.f331_apTier.dlc, target);
      } else {
        uint8_t blank[6] = {target, 0, 0, 0, 0, 0};
        if (gCan.sendFrame(BUS_CHASSIS, 0x331, blank, 6)) tx331Count++;
      }
    }
  }

  // Push immediate 0x3FD / 0x331 update right after UI toggle
  void pushImmediate() {
    uint8_t target = target331Byte0();
    if (target != 0) {
      if (gState.f331_apTier.valid) {
        send331Override(gState.f331_apTier.data, gState.f331_apTier.dlc, target);
      } else {
        uint8_t blank[6] = {target, 0, 0, 0, 0, 0};
        if (gCan.sendFrame(BUS_CHASSIS, 0x331, blank, 6)) tx331Count++;
      }
    }
    if (gState.f3FD_apMux0.valid) {
      uint8_t out0[8];
      memcpy(out0, gState.f3FD_apMux0.data, 8);
      if (apply3FDOverrides(out0) && gCan.sendFrame(BUS_CHASSIS, 0x3FD, out0, 8)) tx3FDCount++;
    }
    if (gState.f3FD_apMux1.valid) {
      uint8_t out1[8];
      memcpy(out1, gState.f3FD_apMux1.data, 8);
      if (apply3FDOverrides(out1) && gCan.sendFrame(BUS_CHASSIS, 0x3FD, out1, 8)) tx3FDCount++;
    }
  }

private:
  bool     _chassisWasFresh     = false;
  uint32_t _last331BurstMs      = 0;
  bool     _reinforce3FDPending = false;
  uint32_t _reinforce3FDAtMs    = 0;
  uint8_t  _reinforce3FD[8]     = {0};

  static uint8_t target331Byte0() {
    // apTierMode: 0=Stock, 1=TLSSC (0x3FD only), 2=EAP 2+2 (0x12), 3=FSD 3+3 (0x1B)
    if (gConfig.cfg.apTierMode == 2) return 0x12U;
    if (gConfig.cfg.apTierMode == 3) return 0x1BU;
    return 0;
  }

  void send331Override(const uint8_t* src, uint8_t dlc, uint8_t targetByte0) {
    uint8_t out[8] = {0};
    uint8_t len = (dlc >= 6 && dlc <= 8) ? dlc : 6;
    memcpy(out, src, len);
    out[0] = targetByte0;
    if (gCan.sendFrame(BUS_CHASSIS, 0x331, out, len)) {
      tx331Count++;
    }
  }

  static uint8_t calc238Checksum(const uint8_t d[8]) {
    uint16_t sum = 0x38U + 0x02U;
    for (int i = 0; i < 7; ++i) sum += d[i];
    return static_cast<uint8_t>(sum & 0xFFU);
  }

  static bool apply238CountryUS(uint8_t out[8]) {
    if (out[7] != calc238Checksum(out)) return false;
    uint16_t src = static_cast<uint16_t>(out[2]) | (static_cast<uint16_t>(out[3] & 0x03U) << 8);
    if (src == 0 || src > 999 || src == 840) return false; // 840 = US
    out[2] = static_cast<uint8_t>(840U & 0xFFU);
    out[3] = static_cast<uint8_t>((out[3] & 0xFCU) | ((840U >> 8) & 0x03U));
    uint8_t cnt = static_cast<uint8_t>((((out[6] >> 4) & 0x0FU) + 1U) & 0x0FU);
    out[6] = static_cast<uint8_t>((out[6] & 0x0FU) | (cnt << 4));
    out[7] = calc238Checksum(out);
    return true;
  }

  static bool apply3FDOverrides(uint8_t out[8]) {
    uint8_t mux = out[0] & 0x07U;
    bool touched = false;

    if (mux == 0) {
      // Traffic Light & Stop Sign Control (TLSSC): bit 38 & bit 39
      // Automatically release override when blocked by highway or NOA condition
      if (gConfig.cfg.apTierMode >= 1) {
        bool tlsscBlocked = (gConfig.cfg.tlsscHighwayBlock && gState.isHighway) ||
                            (gConfig.cfg.tlsscNoaBlock && gState.isNoaActive());
        if (tlsscBlocked) {
          out[4] &= static_cast<uint8_t>(~0xC0U);
        } else {
          out[4] |= 0xC0U; // bit 38 (0x40) + bit 39 (0x80)
        }
        out[7] |= 0x80U; // mux valid bit 63
        touched = true;
      }

      // FSD Visualization: bit 37 (UI_fsdVisualizationEnabled) & bit 46 (UI_enableFullSelfDriving)
      if (gConfig.cfg.fsdViz) {
        bool pauseNow = gConfig.cfg.fsdVizPauseOnAp && gState.isApActive();
        if (!pauseNow) {
          out[4] |= 0x20U; // bit 37
          out[5] |= 0x40U; // bit 46
          out[7] |= 0x80U;
          touched = true;
        }
      }
    } else if (mux == 1) {
      // Cabin Camera DMS Monitor Suppression: clear bit 43 (UI_enableCabinCamera), set bit 17
      if (gConfig.cfg.dmsSuppress) {
        out[5] &= static_cast<uint8_t>(~0x08U); // bit 43 = 0
        out[2] |= 0x02U;                        // bit 17 = 1
        out[7] |= 0x80U;
        touched = true;
      }

      // +-85m Smart Summon / ECE R79 Distance Unlock:
      // bit 19 (UI_applyEceR79 = 0), bit 47 (UI_hardCoreSummon = 1), bit 55 (UI_applyEceR79SmartSummonOnly = 0)
      // Preserve stock bit 18 (UI_parkAssistUseVision) for HW3 USS compatibility
      if (gConfig.cfg.summon85m) {
        out[2] &= static_cast<uint8_t>(~0x08U); // bit 19 = 0
        out[5] |= 0x80U;                        // bit 47 = 1
        out[6] &= static_cast<uint8_t>(~0x80U); // bit 55 = 0
        out[7] |= 0x80U;
        touched = true;
      }
    }
    return touched;
  }
};
