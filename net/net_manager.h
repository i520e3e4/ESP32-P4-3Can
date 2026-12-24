#pragma once
#include <Arduino.h>
#include <WiFi.h>
#include <ETH.h>
#include "../core/board_config.h"
#include "../core/config_store.h"

enum NetActiveMode : uint8_t {
  NET_MODE_NONE    = 0,
  NET_MODE_WIFI_AP = 1,
  NET_MODE_ETH     = 2
};

class NetManager {
public:
  NetActiveMode activeMode = NET_MODE_NONE;

  void begin() {
    IPAddress localIp(192, 168, 4, 1);
    IPAddress gateway(192, 168, 4, 1);
    IPAddress subnet(255, 255, 255, 0);

    // Step 1: Attempt ESP-Hosted SDIO Wi-Fi AP first (supports C6 and C5 slave targets)
    WiFi.setPins(
        PIN_SDIO_CLK, PIN_SDIO_CMD,
        PIN_SDIO_D0, PIN_SDIO_D1, PIN_SDIO_D2, PIN_SDIO_D3,
        PIN_SLAVE_RESET);

    bool wifiOk = false;
    if (WiFi.mode(WIFI_AP)) {
      WiFi.softAPConfig(localIp, gateway, subnet);
      const char* pass = (strlen(gConfig.cfg.wifiPass) >= 8) ? gConfig.cfg.wifiPass : nullptr;
      int hidden       = gConfig.cfg.wifiHidden ? 1 : 0;
      if (WiFi.softAP(gConfig.cfg.wifiSsid, pass, 1, hidden, 4)) {
        delay(80);
        if (WiFi.getMode() == WIFI_AP) {
          wifiOk     = true;
          activeMode = NET_MODE_WIFI_AP;
        }
      }
    }

    if (wifiOk) return;

    // Step 2: No Wi-Fi co-processor detected (e.g. Waveshare ESP32-P4-ETH-M) -> fallback to RMII Ethernet
    bool ethStarted = ETH.begin(
        ETH_PHY_TLK110,
        PIN_ETH_PHY_ADDR,
        PIN_ETH_MDC,
        PIN_ETH_MDIO,
        PIN_ETH_POWER,
        EMAC_CLK_EXT_IN);

    if (!ethStarted) {
      ethStarted = ETH.begin(
          ETH_PHY_IP101,
          PIN_ETH_PHY_ADDR,
          PIN_ETH_MDC,
          PIN_ETH_MDIO,
          PIN_ETH_POWER,
          EMAC_CLK_EXT_IN);
    }

    if (ethStarted) {
      // Configure static IP 192.168.4.1 AFTER ETH.begin() initializes esp_netif
      ETH.config(localIp, gateway, subnet);
      activeMode = NET_MODE_ETH;
    } else {
      activeMode = NET_MODE_NONE;
    }
  }

  const char* modeLabel() const {
    switch (activeMode) {
      case NET_MODE_WIFI_AP: return "WIFI";
      case NET_MODE_ETH:     return "ETH";
      default:               return "NONE";
    }
  }

  String currentIp() const {
    if (activeMode == NET_MODE_WIFI_AP) return WiFi.softAPIP().toString();
    if (activeMode == NET_MODE_ETH)     return ETH.localIP().toString();
    return "0.0.0.0";
  }

  uint8_t connectedClients() const {
    if (activeMode == NET_MODE_WIFI_AP) return WiFi.softAPgetStationNum();
    if (activeMode == NET_MODE_ETH)     return ETH.linkUp() ? 1 : 0;
    return 0;
  }
};

extern NetManager gNet;
