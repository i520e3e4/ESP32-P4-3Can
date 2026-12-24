#pragma once
#include <Arduino.h>
#include "driver/twai.h"
#include "board_config.h"
#include "config_store.h"
#include "vehicle_state.h"

typedef void (*CanRxHookFn)(BusRole role, uint32_t id, const uint8_t* data, uint8_t dlc, uint32_t nowMs);

class TwaiBusManager {
public:
  bool begin(CanRxHookFn hook) {
    _rxHook = hook;
    _txMux  = xSemaphoreCreateMutex();
    bool anyOk = false;

    for (uint8_t port = 0; port < BUS_COUNT; ++port) {
      int8_t txPin = gConfig.cfg.canTx[port];
      int8_t rxPin = gConfig.cfg.canRx[port];
      BusRole role = physPortToRole(gConfig.cfg.profile, port);

      twai_general_config_t g_cfg = TWAI_GENERAL_CONFIG_DEFAULT(
          static_cast<gpio_num_t>(txPin),
          static_cast<gpio_num_t>(rxPin),
          TWAI_MODE_NORMAL);
      g_cfg.controller_id = port;
      g_cfg.tx_queue_len  = 32;
      g_cfg.rx_queue_len  = 64;

      twai_timing_config_t t_cfg = TWAI_TIMING_CONFIG_500KBITS();
      twai_filter_config_t f_cfg = TWAI_FILTER_CONFIG_ACCEPT_ALL();

      if (twai_driver_install_v2(&g_cfg, &t_cfg, &f_cfg, &_handles[port]) == ESP_OK) {
        if (twai_start_v2(_handles[port]) == ESP_OK) {
          _installed[port] = true;
          gState.bus[role].driverInstalled = true;
          anyOk = true;
        }
      }
    }
    return anyOk;
  }

  // Poll all 3 TWAI controllers for incoming frames
  void pollRx() {
    twai_message_t msg;
    uint32_t nowMs = millis();

    for (uint8_t port = 0; port < BUS_COUNT; ++port) {
      if (!_installed[port]) continue;
      BusRole role = physPortToRole(gConfig.cfg.profile, port);

      // Drain up to 24 frames per controller per pass to avoid starvation
      for (uint8_t n = 0; n < 24; ++n) {
        if (twai_receive_v2(_handles[port], &msg, 0) != ESP_OK) break;
        if (msg.extd || msg.rtr || msg.data_length_code > 8) continue;

        // Filter out any self-echoed frame within 25 ms so our own TX never keeps a sleeping bus awake
        if (isRecentSelfTx(port, msg.identifier, msg.data, msg.data_length_code, nowMs)) {
          continue;
        }

        gState.onStockFrame(role, msg.identifier, msg.data, msg.data_length_code, nowMs);
        if (_rxHook) {
          _rxHook(role, msg.identifier, msg.data, msg.data_length_code, nowMs);
        }
      }
    }
  }

  // Safe CAN transmit gated by 3-second real-vehicle-frame freshness rule
  bool sendFrame(BusRole role, uint32_t id, const uint8_t* data, uint8_t dlc) {
    if (dlc > 8) return false;
    uint32_t nowMs = millis();

    // MANDATORY SAFETY GATE: zero transmission if no genuine vehicle frame arrived in last 3 seconds
    if (!gState.isRoleFresh(role, nowMs)) {
      gState.bus[role].silentBlocked++;
      return false;
    }

    uint8_t port = roleToPhysPort(gConfig.cfg.profile, role);
    if (port >= BUS_COUNT || !_installed[port] || gState.bus[role].busOff) {
      return false;
    }

    twai_message_t msg = {};
    msg.identifier       = id;
    msg.data_length_code = dlc;
    memcpy(msg.data, data, dlc);

    bool ok = false;
    if (xSemaphoreTake(_txMux, pdMS_TO_TICKS(5)) == pdTRUE) {
      recordSelfTx(port, id, data, dlc, nowMs);
      ok = (twai_transmit_v2(_handles[port], &msg, pdMS_TO_TICKS(2)) == ESP_OK);
      xSemaphoreGive(_txMux);
    }

    if (ok) {
      gState.bus[role].txFrames++;
    }
    return ok;
  }

  // Periodic Bus-Off health check and automatic recovery
  void checkBusHealth(uint32_t nowMs) {
    if (nowMs - _lastHealthMs < 500) return;
    _lastHealthMs = nowMs;

    for (uint8_t port = 0; port < BUS_COUNT; ++port) {
      BusRole role = physPortToRole(gConfig.cfg.profile, port);
      gState.bus[role].driverInstalled = _installed[port];
      if (!_installed[port]) continue;

      twai_status_info_t st;
      if (twai_get_status_info_v2(_handles[port], &st) == ESP_OK) {
        if (st.state == TWAI_STATE_BUS_OFF) {
          gState.bus[role].busOff = true;
          twai_initiate_recovery_v2(_handles[port]);
        } else if (st.state == TWAI_STATE_STOPPED) {
          twai_start_v2(_handles[port]);
          gState.bus[role].busOff = false;
        } else if (st.state == TWAI_STATE_RUNNING) {
          gState.bus[role].busOff = false;
        }
      }
    }
  }

private:
  struct SelfTxSlot {
    uint32_t id   = 0;
    uint8_t  dlc  = 0;
    uint8_t  d[8] = {0};
    uint32_t ms   = 0;
  };

  static constexpr uint8_t ECHO_RING_SIZE = 12;

  twai_handle_t     _handles[BUS_COUNT]   = {nullptr, nullptr, nullptr};
  bool              _installed[BUS_COUNT] = {false, false, false};
  SelfTxSlot        _echo[BUS_COUNT][ECHO_RING_SIZE];
  uint8_t           _echoIdx[BUS_COUNT]   = {0, 0, 0};
  SemaphoreHandle_t _txMux                = nullptr;
  CanRxHookFn       _rxHook               = nullptr;
  uint32_t          _lastHealthMs         = 0;

  void recordSelfTx(uint8_t port, uint32_t id, const uint8_t* data, uint8_t dlc, uint32_t nowMs) {
    SelfTxSlot& s = _echo[port][_echoIdx[port]];
    s.id  = id;
    s.dlc = dlc;
    memcpy(s.d, data, dlc);
    s.ms  = nowMs;
    _echoIdx[port] = (_echoIdx[port] + 1) % ECHO_RING_SIZE;
  }

  bool isRecentSelfTx(uint8_t port, uint32_t id, const uint8_t* data, uint8_t dlc, uint32_t nowMs) const {
    for (uint8_t i = 0; i < ECHO_RING_SIZE; ++i) {
      const SelfTxSlot& s = _echo[port][i];
      if (s.ms != 0 && (nowMs - s.ms) <= 25 && s.id == id && s.dlc == dlc) {
        if (memcmp(s.d, data, dlc) == 0) return true;
      }
    }
    return false;
  }
};

extern TwaiBusManager gCan;
