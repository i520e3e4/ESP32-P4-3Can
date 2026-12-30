#pragma once
#include <Arduino.h>
#include "driver/twai.h"
#include "board_config.h"
#include "config_store.h"
#include "vehicle_state.h"
#include "runtime.h"

typedef void (*CanRxHookFn)(BusRole, uint32_t, const uint8_t*, uint8_t, uint32_t);
typedef void (*CanResetHookFn)();

class TwaiBusManager {
public:
  bool begin(CanRxHookFn hook, CanResetHookFn reset) {
    const auto& c = gConfig.cfg;
    if (!gConfig.ready || !c.modelConfirmed || !ConfigStore::valid(c)) return false;
    _profile = c.profile;
    _autoMap = (c.busAutoMap != 0);
    resetAutoMap();
    _rxHook = hook;
    _reset = reset;
    _ready = true;
    for (uint8_t port=0; port<BUS_COUNT; ++port) {
      BusRole role = physPortToRole(_profile, port);
      twai_general_config_t gen = TWAI_GENERAL_CONFIG_DEFAULT(
          static_cast<gpio_num_t>(c.canTx[port]), static_cast<gpio_num_t>(c.canRx[port]),
          TWAI_MODE_NORMAL);
      gen.controller_id = port;
      gen.tx_queue_len = 16; // Hardware arbitration retry prevents dropped 0x331 follow frames
      gen.rx_queue_len = 64;
      twai_timing_config_t timing = TWAI_TIMING_CONFIG_500KBITS();
      twai_filter_config_t filter = TWAI_FILTER_CONFIG_ACCEPT_ALL();
      if (twai_driver_install_v2(&gen,&timing,&filter,&_handles[port]) == ESP_OK &&
          twai_start_v2(_handles[port]) == ESP_OK) {
        _installed[port] = true;
        gState.bus[role].driverInstalled = true;
      } else {
        _ready = false;
      }
    }
    return _ready;
  }

  void setAutoMap(bool enable) {
    if (_autoMap == enable) return;
    _autoMap = enable;
    invalidate();
    for (uint8_t r = 0; r < BUS_COUNT; ++r) {
      gState.bus[r].driverInstalled = _autoMap ? _ready : _installed[roleToPhysPort(_profile, static_cast<BusRole>(r))];
    }
  }

  bool isAutoMap() const { return _autoMap; }
  bool hasAutoConflict() const { return _autoMap && _autoConflict; }

  uint8_t effectivePortForRole(BusRole role) const {
    if (role >= BUS_COUNT) return 0xFF;
    return _autoMap ? _rolePort[role] : roleToPhysPort(_profile, role);
  }

  uint8_t effectiveRoleForPort(uint8_t port) const {
    if (port >= BUS_COUNT) return 0xFF;
    return _autoMap ? _portRole[port] : static_cast<uint8_t>(physPortToRole(_profile, port));
  }

  bool canRequestHeat() const { return bodyReady(); }

  bool roleReady(BusRole role) const {
    if (role >= BUS_COUNT || !_ready || maintenance || !gConfig.ready ||
        !gConfig.cfg.modelConfirmed || gConfig.cfg.profile != _profile) return false;
    if (_autoMap) {
      if (_autoConflict || _rolePort[role] >= BUS_COUNT || !_installed[_rolePort[role]]) return false;
      if (gState.bus[role].busOff) return false;
    } else {
      if (gState.anyRoleMismatch()) return false;
      for (const auto& status : gState.bus) if (status.busOff) return false;
    }
    return gState.isRoleFresh(role, millis());
  }

  bool bodyReady() const { return roleReady(BUS_BODY); }

  void clearTxQueues() {
    for (uint8_t port = 0; port < BUS_COUNT; ++port) {
      if (_installed[port]) twai_clear_transmit_queue_v2(_handles[port]);
    }
  }

  void pauseDrivers(bool keepChassis = false) {
    const uint8_t chassisPort = effectivePortForRole(BUS_CHASSIS);
    for (uint8_t port = 0; port < BUS_COUNT; ++port) {
      if (!_installed[port]) continue;
      twai_clear_transmit_queue_v2(_handles[port]);
      if (keepChassis && port == chassisPort) continue;
      twai_stop_v2(_handles[port]);
    }
  }

  void resumeDrivers() {
    for (uint8_t port = 0; port < BUS_COUNT; ++port) {
      if (!_installed[port]) continue;
      twai_status_info_t st{};
      if (twai_get_status_info_v2(_handles[port], &st) == ESP_OK && st.state == TWAI_STATE_STOPPED) {
        twai_clear_receive_queue_v2(_handles[port]);
        twai_start_v2(_handles[port]);
      }
    }
  }

  // Lightweight Park-only 0x331 responder during OTA so MCU never reboots mid-upload
  void serviceOta331KeepAlive(uint8_t targetLow6) {
    if (!_ready) return;
    const uint8_t port = effectivePortForRole(BUS_CHASSIS);
    if (port >= BUS_COUNT || !_installed[port]) return;
    twai_message_t msg;
    for (int n = 0; n < 64; ++n) {
      if (twai_receive_v2(_handles[port], &msg, 0) != ESP_OK) break;
      if (msg.extd || msg.rtr || msg.identifier != 0x331 ||
          msg.data_length_code < 6 || msg.data_length_code > 8) continue;
      const uint32_t ms = millis();
      if (isEcho(BUS_CHASSIS, msg, ms)) continue;
      uint8_t wantByte0 = static_cast<uint8_t>((msg.data[0] & 0xC0U) | (targetLow6 & 0x3FU));
      if (msg.data[0] != wantByte0) {
        uint8_t out[8] = {0};
        memcpy(out, msg.data, msg.data_length_code);
        out[0] = wantByte0;
        sendRoleFrame(BUS_CHASSIS, 0x331, out, msg.data_length_code);
      }
    }
  }

  void invalidate() {
    _current = nullptr;
    for (auto& e : _echo) e = {};
    _seenMask = 0;
    resetAutoMap();
    clearTxQueues();
    gConfig.cfg.stopRequests();
    gState.invalidate();
    if (_reset) _reset();
  }

  void pollRx() {
    // Track per-bus silence independently so PARTY sleeping in Park never wipes CHASSIS 0x331.
    const uint32_t now = millis();
    bool anyFresh = false;
    for (uint8_t r=0; r<BUS_COUNT; ++r) {
      if (gState.isRoleFresh(static_cast<BusRole>(r), now)) {
        anyFresh = true;
      } else if (_seenMask & (1u << r)) {
        _seenMask &= static_cast<uint8_t>(~(1u << r));
        if (r == BUS_BODY) {
          gConfig.cfg.stopRequests();
          gState.bus[BUS_BODY].sessionRx = 0;
          gState.bus[BUS_BODY].sessionStartMs = 0;
          gState.tripPlanId = 0;
        }
      }
    }
    if (!anyFresh && _seenMask == 0 && (gState.bus[BUS_BODY].sessionRx || gState.bus[BUS_CHASSIS].sessionRx)) {
      // Whole vehicle entered sleep -> clean session reset
      if (!gState.isRoleFresh(BUS_BODY, now) && !gState.isRoleFresh(BUS_CHASSIS, now) && !gState.isRoleFresh(BUS_PARTY, now)) {
        invalidate();
      }
    }
    gState.expire(now);
    for (uint8_t port=0; port<BUS_COUNT; ++port) {
      if (!_installed[port]) continue;
      twai_message_t msg;
      for (int n=0; n<24; ++n) {
        if (twai_receive_v2(_handles[port], &msg, 0)!=ESP_OK) break;
        if (maintenance || msg.extd || msg.rtr ||
            msg.identifier > 0x7ff || !msg.data_length_code || msg.data_length_code>8) continue;
        const uint32_t ms = millis();
        BusRole role;
        if (_autoMap) {
          _portLastRxMs[port] = ms;
          updateAutoBinding(port, msg.identifier, ms);
          if (_portRole[port] >= BUS_COUNT) continue; // Listen-only until role is fingerprinted
          role = static_cast<BusRole>(_portRole[port]);
        } else {
          role = physPortToRole(_profile, port);
        }
        if (gState.bus[role].busOff) continue;
        if (isEcho(role, msg, ms)) continue;
        _seenMask |= 1u << role;
        gState.onStockFrame(role,msg.identifier,msg.data,msg.data_length_code,ms);
        if (_rxHook) {
          _current = role==BUS_BODY && msg.data_length_code==8 ? &msg : nullptr;
          _rxHook(role,msg.identifier,msg.data,msg.data_length_code,ms);
          _current = nullptr;
        }
      }
    }
  }

  bool sendFrame(BusRole role, uint32_t id, const uint8_t* data, uint8_t dlc) {
    if (!data || !dlc || dlc > 8 || !roleReady(role)) return false;
    const auto& c = gConfig.cfg;
    if (role == BUS_BODY) {
      if (id == 0x339) {
        if (dlc != 8 || !gState.isPark()) return false;
      } else if (id == 0x347 || id == 0x082) {
        if (dlc != 8 || !c.battPreheat) return false;
      } else if (id == 0x334) {
        if (dlc != 8 || !_current || _current->identifier != id || !gState.pedalValid ||
            (!c.apAutoChill && c.pedalMode < 0)) return false;
      } else if (id == 0x3E9) {
        if (dlc != 8 || !_current || _current->identifier != id || !c.brakeStrobeMode ||
            !gState.gearValid || gState.gear != 4 || !gState.speedValid || !gState.brakeValid) return false;
      } else if (id == 0x293) {
        if (dlc != 8 || !(c.apTierMode & 4U) || !gState.isApActive()) return false;
      } else if (id == 0x249) {
        if (dlc != 4 || (!(c.apTierMode & 16U) && !(c.driveEnabled() && c.autoBlinker))) return false;
      } else if (id == 0x229) {
        if (dlc != 3 || !c.continuousAp) return false;
      } else if (id == 0x3C2) {
        if (dlc != 8 || (!(c.apTierMode & 16U) && !c.continuousAp && !(c.driveEnabled() && c.autoBlinker))) return false;
      } else return false;
      return sendRoleFrame(BUS_BODY, id, data, dlc);
    }
    if (role == BUS_CHASSIS) {
      if (id == 0x331 && dlc >= 6 && dlc <= 8 && c.driveEnabled()) return sendRoleFrame(BUS_CHASSIS, id, data, dlc);
      if (id == 0x3FD && dlc == 8) return sendRoleFrame(BUS_CHASSIS, id, data, dlc);
      if (id == 0x293 && dlc == 8 && (c.apTierMode & 4U) && gState.isApActive()) return sendRoleFrame(BUS_CHASSIS, id, data, dlc);
      if (id == 0x370 && dlc == 8 && c.nagKiller) return sendRoleFrame(BUS_CHASSIS, id, data, dlc);
      return false;
    }
    if (role == BUS_PARTY) {
      if (id == 0x370 && dlc == 8 && c.nagKiller) return sendRoleFrame(BUS_PARTY, id, data, dlc);
      return false;
    }
    return false;
  }

  // Boot-time immediate 0x331 send before first CHASSIS RX arrives.
  // Uses single-shot (ss=1) when bus isn't fresh yet so an asleep/unplugged bus never hits Bus-Off.
  bool sendBootSnapshot331(const uint8_t* src, uint8_t dlc, uint8_t targetLow6) {
    if (!_ready || maintenance || !gConfig.ready || !gConfig.cfg.driveEnabled() ||
        !src || dlc < 6 || dlc > 8) return false;
    const uint8_t port = effectivePortForRole(BUS_CHASSIS);
    if (port >= BUS_COUNT || !_installed[port] || gState.bus[BUS_CHASSIS].busOff) return false;
    uint8_t out[8] = {0};
    memcpy(out, src, dlc);
    out[0] = static_cast<uint8_t>((src[0] & 0xC0U) | (targetLow6 & 0x3FU));
    const bool fresh = gState.isRoleFresh(BUS_CHASSIS, millis());
    if (fresh) return sendRoleFrame(BUS_CHASSIS, 0x331, out, dlc);
    twai_message_t msg = {};
    msg.identifier = 0x331;
    msg.data_length_code = dlc;
    msg.ss = 1; // Single-shot before first RX: safe on asleep/unplugged bus
    memcpy(msg.data, out, dlc);
    if (twai_transmit_v2(_handles[port], &msg, 0) != ESP_OK) return false;
    auto& echo = _echo[BUS_CHASSIS].slots[_echo[BUS_CHASSIS].index++ % 12];
    echo.id = 0x331;
    echo.dlc = dlc;
    echo.ms = millis();
    memcpy(echo.data, out, dlc);
    ++gState.bus[BUS_CHASSIS].txFrames;
    return true;
  }

  // Only the current BODY comfort input can be answered.
  bool requestHeat(uint32_t id, const uint8_t (&data)[8]) {
    if (!canRequestHeat() || !_current || _current->identifier != id ||
        !allowedChange(id, _current->data, data)) {
      ++gState.bus[BUS_BODY].silentBlocked;
      return false;
    }
    return sendRoleFrame(BUS_BODY, id, data, 8);
  }

private:
  bool sendRoleFrame(BusRole role, uint32_t id, const uint8_t* data, uint8_t dlc) {
    if (role == BUS_BODY) _current = nullptr;
    twai_message_t msg = {};
    msg.identifier = id;
    msg.data_length_code = dlc;
    msg.ss = 0; // Normal CAN arbitration (do not drop on first collision)
    memcpy(msg.data, data, dlc);
    const uint8_t port = effectivePortForRole(role);
    if (port >= BUS_COUNT || !_installed[port]) return false;
    if (twai_transmit_v2(_handles[port], &msg, 0) != ESP_OK) return false;
    auto& echo = _echo[role].slots[_echo[role].index++ % 12];
    echo.id = id;
    echo.dlc = dlc;
    echo.ms = millis();
    memcpy(echo.data, data, dlc);
    ++gState.bus[role].txFrames;
    return true;
  }

public:
  void checkBusHealth(uint32_t nowMs) {
    if (nowMs-_lastHealthMs<250) return;
    _lastHealthMs=nowMs;
    for (uint8_t port=0; port<BUS_COUNT; ++port) {
      if (!_installed[port]) continue;
      twai_status_info_t st{};
      const bool ok = twai_get_status_info_v2(_handles[port],&st)==ESP_OK;
      const uint8_t rIdx = effectiveRoleForPort(port);
      if (rIdx < BUS_COUNT) {
        auto& status = gState.bus[rIdx];
        if (ok) {
          status.rxErr  = st.rx_error_counter;
          status.txErr  = st.tx_error_counter;
          status.busErr = st.bus_error_count;
        }
        const bool fault = !ok || st.state!=TWAI_STATE_RUNNING;
        if (status.busOff!=fault) {
          if (fault) gState.logDiag(DIAG_BUS_EVENT, 3, port + 1, rIdx, nowMs);
          invalidate();
        }
        status.busOff = fault;
      }
      if (!ok) continue;
      if (st.state==TWAI_STATE_BUS_OFF) twai_initiate_recovery_v2(_handles[port]);
      if (st.state==TWAI_STATE_STOPPED) twai_start_v2(_handles[port]);
    }
  }

  // Bench pre-install hardware self-test (ONLY allowed when NO vehicle traffic has been observed).
  // Toggles TX LOW for 80us and checks transceiver RX echo:
  //   1 = PASS (idle HIGH, dominant LOW)
  //   2 = FAIL (RX stuck LOW at idle -> bus pulled dominant / short to GND)
  //   3 = FAIL (RX stayed HIGH on dominant TX -> CANH/CANL shorted together or transceiver/pin fault)
  bool runBenchSelfTest(String& errMsg) {
    const uint32_t now = millis();
    for (uint8_t r = 0; r < BUS_COUNT; ++r) {
      if (gState.bus[r].rxFrames > 0 || gState.isRoleFresh(static_cast<BusRole>(r), now)) {
        errMsg = "检测到车辆总线已有报文，请先断开车端插头再执行上车前自检";
        return false;
      }
    }
    const auto& c = gConfig.cfg;
    bool wasInstalled[BUS_COUNT] = {};
    for (uint8_t port = 0; port < BUS_COUNT; ++port) {
      wasInstalled[port] = _installed[port];
      if (_installed[port]) {
        twai_stop_v2(_handles[port]);
        twai_driver_uninstall_v2(_handles[port]);
        _handles[port] = nullptr;
        _installed[port] = false;
      }
    }

    for (uint8_t port = 0; port < BUS_COUNT; ++port) {
      const int8_t tx = c.canTx[port];
      const int8_t rx = c.canRx[port];
      const BusRole role = physPortToRole(c.profile, port);
      uint8_t res = 3;
      if (tx >= 0 && rx >= 0) {
        pinMode(rx, INPUT);
        pinMode(tx, OUTPUT);
        digitalWrite(tx, HIGH);
        delayMicroseconds(100);
        const int idleLvl = digitalRead(rx);
        if (idleLvl == LOW) {
          res = 2; // Stuck dominant / pulled low
        } else {
          digitalWrite(tx, LOW);
          delayMicroseconds(80);
          const int domLvl = digitalRead(rx);
          digitalWrite(tx, HIGH);
          res = (domLvl == LOW) ? 1 : 3;
        }
      }
      gState.bus[role].selfTest = res;
    }

    // Reinstall TWAI drivers if modelConfirmed was already active
    if (c.modelConfirmed && _rxHook) {
      begin(_rxHook, _reset);
    }
    return true;
  }

private:
  static bool allowedChange(uint32_t id,const uint8_t* in,const uint8_t* out) {
    uint8_t mask[8]={};
    if (id==0x294 && gConfig.cfg.heatOverride) mask[1]=0x0e;
    else if (id==0x273 && gConfig.cfg.heatOverride) { mask[5]=0xfc; mask[6]=0x0f; }
    else if (id==0x3b3 && gConfig.cfg.battPreheat) mask[2]=0x80;
    else if ((id==0x347 || id==0x082) && gConfig.cfg.battPreheat) { mask[0]=0xff; mask[1]=0xff; mask[2]=0xff; }
    else return false;
    for (int i=0;i<8;++i) if ((in[i]^out[i]) & ~mask[i]) return false;
    return memcmp(in,out,8)!=0;
  }

  struct Echo {
    struct Item { uint32_t id, ms; uint8_t dlc; uint8_t data[8]; } slots[12];
    uint8_t index;
  } _echo[BUS_COUNT]{};
  bool isEcho(BusRole role, const twai_message_t& msg, uint32_t ms) const {
    for (const auto& slot : _echo[role].slots)
      if (slot.id && slot.id == msg.identifier && slot.dlc == msg.data_length_code &&
          ms - slot.ms <= 25 && !memcmp(slot.data, msg.data, slot.dlc)) return true;
    return false;
  }
  void resetAutoMap() {
    for (uint8_t i = 0; i < BUS_COUNT; ++i) {
      _portRole[i] = 0xFF;
      _rolePort[i] = 0xFF;
      _portLastRxMs[i] = 0;
      for (uint8_t r = 0; r < BUS_COUNT; ++r) _portVotes[i][r] = 0;
    }
    _autoConflict = false;
  }

  void updateAutoBinding(uint8_t port, uint32_t id, uint32_t nowMs) {
    uint8_t cand = 0xFF;
    uint8_t weight = 0;
    uint8_t need = 3;
    if (id == 0x243 || id == 0x343 || id == 0x332 || id == 0x294 || id == 0x273) {
      cand = BUS_BODY; weight = 3; need = 3;
      _portVotes[port][BUS_PARTY] = 0;
    } else if (id == 0x331 || id == 0x3FD || id == 0x145) {
      cand = BUS_CHASSIS; weight = 3; need = 3;
      _portVotes[port][BUS_PARTY] = 0;
    } else if (id == 0x257 || id == 0x370) {
      if (_portVotes[port][BUS_BODY] == 0 && _portVotes[port][BUS_CHASSIS] == 0) {
        cand = BUS_PARTY; weight = 1; need = 6;
      }
    }
    if (cand >= BUS_COUNT) return;
    if (_portVotes[port][cand] < 20U) {
      uint8_t next = static_cast<uint8_t>(_portVotes[port][cand] + weight);
      _portVotes[port][cand] = next > 20U ? 20U : next;
    }
    if (_portVotes[port][cand] < need) return;
    if (_portRole[port] == cand) return;

    // Allow initial binding or upgrading a weak PARTY guess to a strong BODY/CHASSIS fingerprint
    if (_portRole[port] != 0xFF && !(_portRole[port] == BUS_PARTY && cand != BUS_PARTY)) return;

    const uint8_t prevHolder = _rolePort[cand];
    if (prevHolder < BUS_COUNT && prevHolder != port) {
      if (_portLastRxMs[prevHolder] != 0 && (nowMs - _portLastRxMs[prevHolder]) <= STOCK_SILENCE_TIMEOUT_MS) {
        if (!_autoConflict) gState.logDiag(DIAG_BUS_EVENT, 2, port + 1, cand, nowMs);
        _autoConflict = true;
        return;
      }
      // Previous port went silent (harness moved): detach old port cleanly
      _portRole[prevHolder] = 0xFF;
      for (uint8_t r = 0; r < BUS_COUNT; ++r) _portVotes[prevHolder][r] = 0;
    }
    if (_portRole[port] < BUS_COUNT && _rolePort[_portRole[port]] == port) {
      _rolePort[_portRole[port]] = 0xFF;
    }
    _portRole[port] = cand;
    _rolePort[cand] = port;
    gState.bus[cand].driverInstalled = true;
    gState.bus[cand].detectedRole = cand;
    gState.bus[cand].mismatchHits = 0;
    gState.logDiag(DIAG_BUS_EVENT, 4, port + 1, cand, nowMs);
  }

  twai_handle_t _handles[BUS_COUNT]={};
  bool _installed[BUS_COUNT]={};
  bool _ready=false;
  bool _autoMap=false;
  bool _autoConflict=false;
  uint8_t _portRole[BUS_COUNT]={0xFF,0xFF,0xFF};
  uint8_t _rolePort[BUS_COUNT]={0xFF,0xFF,0xFF};
  uint8_t _portVotes[BUS_COUNT][BUS_COUNT]={};
  uint32_t _portLastRxMs[BUS_COUNT]={};
  uint8_t _profile=PROFILE_LEGACY_3Y, _seenMask=0;
  uint32_t _lastHealthMs=0;
  const twai_message_t* _current=nullptr;
  CanRxHookFn _rxHook=nullptr;
  CanResetHookFn _reset=nullptr;
};

extern TwaiBusManager gCan;
