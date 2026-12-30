#pragma once
#include <Arduino.h>
#include "../core/board_config.h"
#include "../core/can_codec.h"
#include "../core/config_store.h"
#include "../core/vehicle_state.h"
#include "../core/twai_manager.h"

class ModApUnlock {
public:
  uint32_t tx331Count = 0;
  uint32_t tx3FDCount = 0;
  uint32_t tx293Count = 0;

  void cancel() {
    _reinforce3FDPending = false;
    _reinforce293Pending = false;
    _logged293ThisAp     = false;
    _chassisWasFresh     = false;
    _bootSnapFired       = false;
    _bootBurstUntilMs    = 0;
    _last331BurstMs      = 0;
  }

  // Mode 3: immediate boot-time 0x331 send + 3s 100ms suppression window
  void startBootBurst(uint32_t nowMs) {
    if (!gConfig.cfg.driveEnabled() || gConfig.cfg.fastBootRestore != 3 || !gConfig.hasValid331Snapshot()) return;
    _bootSnapFired    = true;
    _bootBurstUntilMs = nowMs + 3000U;
    _last331BurstMs   = nowMs;
    if (gCan.sendBootSnapshot331(gConfig.savedSnap.f331, gConfig.savedSnap.f331Dlc, 0x12U)) {
      tx331Count++;
    }
  }

  bool takePendingSnapshot(CanSnapshotBlob& out) {
    if (!_snapSavePending) return false;
    out = _pendingSnap;
    _snapSavePending = false;
    return true;
  }

  void onRxFrame(BusRole role, uint32_t id, const uint8_t* d, uint8_t dlc, uint32_t nowMs) {
    if (!gConfig.cfg.modelConfirmed) {
      _reinforce3FDPending = false;
      return;
    }

    // 0. Standard-AP Blinker Auto Lane Change Enable (0x293 UI_chassisControl) — NO 2+2 required
    // Forces UI_autoLaneChangeEnable (bits 24..25 = d[3] bits 0..1) -> 1 while AP is actively engaged
    if ((role == BUS_BODY || role == BUS_CHASSIS) && id == 0x293 && dlc == 8) {
      if ((gConfig.cfg.apTierMode & 0x04U) && gState.isApActive() && ((d[3] & 0x03U) != 0x01U)) {
        uint8_t out[8];
        memcpy(out, d, 8);
        out[3] = static_cast<uint8_t>((out[3] & 0xFCU) | 0x01U);
        uint8_t cnt = static_cast<uint8_t>((((out[6] >> 4) + 1U) & 0x0FU));
        out[6] = static_cast<uint8_t>((out[6] & 0x0FU) | (cnt << 4));
        CanCodec::signChecksumLastByte(0x293, out, 8);
        if (gCan.sendFrame(role, 0x293, out, 8)) {
          tx293Count++;
          if (!_logged293ThisAp) {
            _logged293ThisAp = true;
            gState.logDiag(DIAG_293_TX, 0, d[3], static_cast<uint8_t>(role), nowMs);
          }
        } else if (nowMs - _last293ErrLogMs >= 1000U) {
          _last293ErrLogMs = nowMs;
          gState.logDiag(DIAG_293_TX, gCan.roleReady(role) ? 1 : 3, d[3], static_cast<uint8_t>(role), nowMs);
        }
      }
      if (role == BUS_BODY) return;
    }

    if (role != BUS_CHASSIS) return;

    // Cold-boot fast restore strategy (fbRst):
    // 0 = Off (follow stock 0x331 only)
    // 1 = Fire 1 snapshot frame on first CHASSIS RX
    // 2 = Fire snapshot on first CHASSIS RX + 3s 100ms suppression window
    // 3 = Immediate boot-time send + 3s 100ms suppression window
    const uint8_t fbMode = gConfig.cfg.fastBootRestore;
    if (!_bootSnapFired && fbMode >= 1 &&
        gConfig.cfg.driveEnabled() && isNonDrivingGear()) {
      _bootSnapFired = true;
      if (fbMode >= 2) _bootBurstUntilMs = nowMs + 3000U;
      if (id != 0x331 && !gState.f331_apTier.valid && gConfig.hasValid331Snapshot()) {
        send331Override(gConfig.savedSnap.f331, gConfig.savedSnap.f331Dlc, 0x12U);
        _last331BurstMs = nowMs;
      }
    }

    // 1. EAP 2+2 tier follow-on-RX override on CHASSIS (0x331 = (orig & 0xC0) | 0x12) — non-D/N/R only
    if (id == 0x331 && dlc >= 6 && dlc <= 8) {
      _bootSnapFired = true;
      // Stage live stock 0x331 + real DLC + profile for lazy NVS persistence on Core 0
      CanSnapshotBlob next = {};
      next.magic      = SNAPSHOT_MAGIC;
      next.f331Dlc    = dlc;
      next.f3FD0Valid = gConfig.cfg.profile;
      memcpy(next.f331, d, dlc);
      if (memcmp(&next, &gConfig.savedSnap, sizeof(CanSnapshotBlob)) != 0) {
        _pendingSnap     = next;
        _snapSavePending = true;
      }
      uint8_t wantByte0 = static_cast<uint8_t>((d[0] & 0xC0U) | 0x12U);
      if (gConfig.cfg.driveEnabled() && isNonDrivingGear() && d[0] != wantByte0) {
        send331Override(d, dlc, 0x12U);
        _last331BurstMs = nowMs;
      }
      return;
    }

    // 2. UI_autopilotControl (0x3FD) mux 0 & mux 1 follow-override
    if (id == 0x3FD && dlc == 8) {
      uint8_t mux = d[0] & 0x07U;
      if (mux == 0 || mux == 1) {
        uint8_t out[8];
        memcpy(out, d, 8);
        if (apply3FDOverrides(out) && memcmp(out, d, 8) != 0) {
          if (gCan.sendFrame(BUS_CHASSIS, 0x3FD, out, 8)) {
            tx3FDCount++;
            _reinforceMux        = mux;
            _reinforce3FDAtMs    = nowMs + 15;
            _reinforce3FDPending = true;
          }
        }
      }
    }
  }

  void tick(uint32_t nowMs) {
    if (!gConfig.cfg.modelConfirmed) {
      _reinforce3FDPending = false;
      _reinforce293Pending = false;
      _chassisWasFresh     = false;
      return;
    }

    if (!gState.isApActive()) {
      _logged293ThisAp     = false;
      _reinforce293Pending = false;
    }

    // Cold-boot 3s 100ms suppression window (non-D/N/R only), then auto-reverts to follow-on-RX
    if (_bootBurstUntilMs != 0) {
      if (int32_t(nowMs - _bootBurstUntilMs) >= 0 || !gConfig.cfg.driveEnabled() || !isNonDrivingGear()) {
        _bootBurstUntilMs = 0;
      } else if (nowMs - _last331BurstMs >= 100U) {
        _last331BurstMs = nowMs;
        if (gState.f331_apTier.valid) {
          send331Override(gState.f331_apTier.data, gState.f331_apTier.dlc, 0x12U);
        } else if (gConfig.hasValid331Snapshot()) {
          if (gCan.sendBootSnapshot331(gConfig.savedSnap.f331, gConfig.savedSnap.f331Dlc, 0x12U)) {
            tx331Count++;
          }
        }
      }
    }

    bool chassisFresh = gState.isRoleFresh(BUS_CHASSIS, nowMs);
    _chassisWasFresh = chassisFresh;
    if (!chassisFresh) {
      _reinforce3FDPending = false;
      return;
    }

    // Delayed reinforcement: ALWAYS re-evaluate live flags & fresh template
    if (_reinforce3FDPending && nowMs >= _reinforce3FDAtMs) {
      _reinforce3FDPending = false;
      const CachedCanFrame& tpl = (_reinforceMux == 0) ? gState.f3FD_apMux0 : gState.f3FD_apMux1;
      if (tpl.valid && tpl.dlc == 8) {
        uint8_t out[8];
        memcpy(out, tpl.data, 8);
        if (apply3FDOverrides(out) && memcmp(out, tpl.data, 8) != 0) {
          if (gCan.sendFrame(BUS_CHASSIS, 0x3FD, out, 8)) {
            tx3FDCount++;
          }
        }
      }
    }

    // Optional Park-only 100 ms periodic EAP 0x331 keep-alive (default OFF; D/R/N strictly follow-on-RX)
    if (gConfig.cfg.driveEnabled() && (gConfig.cfg.apTierMode & 0x08U) && gState.isPark() &&
        gState.f331_apTier.valid && (nowMs - _last331BurstMs >= 100)) {
      _last331BurstMs = nowMs;
      send331Override(gState.f331_apTier.data, gState.f331_apTier.dlc, 0x12U);
    }
  }

private:
  bool            _chassisWasFresh     = false;
  bool            _bootSnapFired       = false;
  uint32_t        _bootBurstUntilMs    = 0;
  uint32_t        _last331BurstMs      = 0;
  bool            _reinforce3FDPending = false;
  uint8_t         _reinforceMux        = 0;
  uint32_t        _reinforce3FDAtMs    = 0;
  bool            _reinforce293Pending = false;
  bool            _logged293ThisAp     = false;
  BusRole         _reinf293Role        = BUS_CHASSIS;
  uint32_t        _reinf293AtMs        = 0;
  uint32_t        _last293ErrLogMs     = 0;
  uint8_t         _reinf293Data[8]     = {};
  bool            _snapSavePending     = false;
  CanSnapshotBlob _pendingSnap         = {};

  static bool isNonDrivingGear() {
    // Allow 0x331 only when NOT in R(2), N(3), or D(4) — prevents mid-drive MCU config flap/reboot
    return !(gState.gearValid && (gState.gear == 2 || gState.gear == 3 || gState.gear == 4));
  }

  void send331Override(const uint8_t* src, uint8_t dlc, uint8_t targetLow6) {
    if (!src || dlc < 6 || dlc > 8) return;
    uint8_t out[8] = {0};
    memcpy(out, src, dlc);
    // Preserve original bits 6..7 (0xC0) exactly as in stock P4Can/service_settings.h
    out[0] = static_cast<uint8_t>((src[0] & 0xC0U) | (targetLow6 & 0x3FU));
    if (gCan.sendFrame(BUS_CHASSIS, 0x331, out, dlc)) {
      tx331Count++;
    }
  }

  static bool apply3FDOverrides(uint8_t out[8]) {
    if (!gConfig.cfg.modelConfirmed) return false;
    uint8_t mux = out[0] & 0x07U;
    bool touched = false;

    if (mux == 0) {
      // Traffic Light & Stop Sign Control (TLSSC) — NO 2+2 required; ONLY while basic AP is active,
      // with built-in always-on Highway & NOA auto-release safety guards (requires fresh non-highway 0x238)
      if ((gConfig.cfg.apTierMode & 0x01U) && gState.isBasicApActive()) {
        bool tlsscBlocked = !gState.highwayValid || gState.isHighway || gState.isNoaActive();
        if (tlsscBlocked) {
          out[4] &= static_cast<uint8_t>(~0xC0U);
        } else {
          out[4] |= 0xC0U; // bit 38 + bit 39
        }
        out[7] |= 0x80U;
        touched = true;
      }

      // Extended Road Visualization (requires 2+2 assist): pure visualization bit 37 ONLY
      if (gConfig.cfg.driveEnabled() && gConfig.cfg.fsdViz) {
        bool blockedByAp = gConfig.cfg.fsdVizPauseOnAp && (!gState.apValid || gState.isApActive());
        if (!blockedByAp) {
          out[4] |= 0x20U; // bit 37 UI_fsdVisualizationEnabled
          out[7] |= 0x80U;
          touched = true;
        }
      }
    } else if (mux == 1) {
      // Cabin Camera DMS Suppression — NO 2+2 required; ONLY while AP is actively engaged
      if (gConfig.cfg.dmsSuppress && gState.isApActive()) {
        out[5] &= static_cast<uint8_t>(~0x08U); // bit 43 = 0
        out[7] |= 0x80U;
        touched = true;
      }
    }
    return touched;
  }
};
