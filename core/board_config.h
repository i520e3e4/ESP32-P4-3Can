#pragma once
#include <Arduino.h>

#define FW_NAME    "ESP32-P4-3Can"
#define FW_VERSION "1.1.14"

// Logical CAN bus roles across vehicle architectures
enum BusRole : uint8_t {
  BUS_BODY    = 0,
  BUS_CHASSIS = 1,
  BUS_PARTY   = 2,
  BUS_COUNT   = 3
};

// Supported vehicle architectures
enum VehicleProfile : uint8_t {
  PROFILE_LEGACY_3Y          = 0, // 2019-2023 Model 3 & 2020-2024 Model Y (Dual stalks)
  PROFILE_HIGHLAND_STALKLESS = 1, // 2024+ Model 3 Highland (Steering wheel turn buttons)
  PROFILE_JUNIPER            = 2, // 2025+ Model Y Juniper (Left turn stalk + screen shift)
  PROFILE_MODEL_YL           = 3, // 6-seat Model YL (CAN1/CAN2 swapped)
  PROFILE_COUNT              = 4
};

// Default TWAI controller pin mapping (safe from SDIO Wi-Fi & RMII ETH pins)
static constexpr int8_t DEFAULT_CAN_TX[BUS_COUNT] = {20, 22, 26};
static constexpr int8_t DEFAULT_CAN_RX[BUS_COUNT] = {21, 23, 27};

// ESP-Hosted SDIO co-processor pins (Waveshare / standard ESP32-P4 + C6/C5)
static constexpr int PIN_SDIO_CLK    = 18;
static constexpr int PIN_SDIO_CMD    = 19;
static constexpr int PIN_SDIO_D0     = 14;
static constexpr int PIN_SDIO_D1     = 15;
static constexpr int PIN_SDIO_D2     = 16;
static constexpr int PIN_SDIO_D3     = 17;
static constexpr int PIN_SLAVE_RESET = 54;

// Waveshare ESP32-P4-ETH-M RMII onboard IP101GRI PHY pins
static constexpr int     PIN_ETH_MDC      = 31;
static constexpr int     PIN_ETH_MDIO     = 52;
static constexpr int     PIN_ETH_POWER    = 51;
static constexpr uint8_t PIN_ETH_PHY_ADDR = 1;

// Safety gate: stop all CAN transmissions if no genuine vehicle frame arrives within 3000 ms
static constexpr uint32_t STOCK_SILENCE_TIMEOUT_MS = 3000;

inline uint8_t roleToPhysPort(uint8_t profile, BusRole role) {
  if (profile == PROFILE_MODEL_YL) {
    if (role == BUS_BODY)    return 1;
    if (role == BUS_CHASSIS) return 0;
    return 2;
  }
  return static_cast<uint8_t>(role);
}

inline BusRole physPortToRole(uint8_t profile, uint8_t port) {
  if (port >= BUS_COUNT) return BUS_PARTY;
  if (profile == PROFILE_MODEL_YL) {
    if (port == 0) return BUS_CHASSIS;
    if (port == 1) return BUS_BODY;
    return BUS_PARTY;
  }
  return static_cast<BusRole>(port);
}

inline const char* roleName(BusRole role) {
  switch (role) {
    case BUS_BODY:    return "BODY";
    case BUS_CHASSIS: return "CHASSIS";
    case BUS_PARTY:   return "PARTY";
    default:          return "UNKNOWN";
  }
}

// Reject pins already in use by SDIO, USB or Ethernet and duplicate assignments.
inline bool validCanPins(const int8_t* tx, const int8_t* rx) {
  uint64_t used = 0;
  constexpr int reserved[] = {6, PIN_SDIO_CLK, PIN_SDIO_CMD, PIN_SDIO_D0, PIN_SDIO_D1,
      PIN_SDIO_D2, PIN_SDIO_D3, PIN_SLAVE_RESET, 24, 25, PIN_ETH_MDC, PIN_ETH_MDIO, PIN_ETH_POWER,
      28, 29, 30, 34, 35, 49, 50};
  for (int pin : reserved) used |= 1ULL << pin;
  for (int i = 0; i < BUS_COUNT * 2; ++i) {
    int pin = (i % 2 ? rx : tx)[i/2];
    if (pin < 0 || pin > 54 || (used & (1ULL << pin))) return false;
    used |= 1ULL << pin;
  }
  return true;
}


inline bool profileIsStalkless(uint8_t profile) {
  return profile == PROFILE_HIGHLAND_STALKLESS;
}
