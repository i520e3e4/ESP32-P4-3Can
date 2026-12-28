#pragma once
#include <Arduino.h>
#include <WiFi.h>
#include <ETH.h>
#include <esp_wifi.h>
#include <esp_netif.h>
#include <esp_netif_net_stack.h>
#include <dhcpserver/dhcpserver.h>
#include <dhcpserver/dhcpserver_options.h>
#include <lwip/tcpip.h>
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

    if (startWifiAp()) return;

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
      // Start built-in DHCP server on ETH so direct cable connections auto-obtain 192.168.4.x
      esp_netif_t* en = ETH.netif();
      struct netif* lwipNetif = en ? static_cast<struct netif*>(esp_netif_get_netif_impl(en)) : nullptr;
      if (lwipNetif) {
        LOCK_TCPIP_CORE();
        if (!_ethDhcps) _ethDhcps = dhcps_new();
        if (_ethDhcps) {
          dhcps_lease_t lease = {};
          lease.enable = true;
          IP4_ADDR(&lease.start_ip, 192, 168, 4, 2);
          IP4_ADDR(&lease.end_ip,   192, 168, 4, 20);
          dhcps_set_option_info(_ethDhcps, REQUESTED_IP_ADDRESS, &lease, sizeof(lease));
          ip4_addr_t srvIp;
          IP4_ADDR(&srvIp, 192, 168, 4, 1);
          dhcps_start(_ethDhcps, lwipNetif, srvIp);
        }
        UNLOCK_TCPIP_CORE();
      }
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
    if (activeMode == NET_MODE_WIFI_AP) return _wifiPausedForDrive ? 0 : WiFi.softAPgetStationNum();
    if (activeMode == NET_MODE_ETH)     return ETH.linkUp() ? 1 : 0;
    return 0;
  }

  // Called on Core 0 from loop(): pauses Wi-Fi RF via esp_wifi_stop() after 3s in D/R gear
  // without tearing down esp_netif / DHCP / ESP-Hosted, and resumes cleanly in Park or idle.
  void tickDriveWifiPower(bool enabled, bool inDriveOrRev, bool inParkOrIdle, uint32_t nowMs) {
    if (activeMode != NET_MODE_WIFI_AP) return;
    if (!enabled) {
      _driveSinceMs = 0;
      if (_wifiPausedForDrive) {
        if (resumeWifiRadio()) _wifiPausedForDrive = false;
      }
      return;
    }
    if (!_wifiPausedForDrive) {
      if (inDriveOrRev) {
        if (_driveSinceMs == 0) _driveSinceMs = nowMs;
        else if (nowMs - _driveSinceMs >= 3000U) {
          if (esp_wifi_stop() == ESP_OK) {
            _wifiPausedForDrive = true;
          }
          _driveSinceMs = 0;
        }
      } else {
        _driveSinceMs = 0;
      }
    } else {
      if (inParkOrIdle) {
        if (resumeWifiRadio()) {
          _wifiPausedForDrive = false;
        }
      }
    }
  }

private:
  dhcps_t* _ethDhcps = nullptr;
  bool     _wifiPausedForDrive = false;
  uint32_t _driveSinceMs = 0;

  bool resumeWifiRadio() {
    if (esp_wifi_start() != ESP_OK) return false;
    WiFi.setTxPower(WIFI_POWER_11dBm);
    delay(80);
    esp_netif_t* apNetif = WiFi.AP.netif();
    if (apNetif) {
      esp_netif_dhcp_status_t st = ESP_NETIF_DHCP_INIT;
      if (esp_netif_dhcps_get_status(apNetif, &st) == ESP_OK && st != ESP_NETIF_DHCP_STARTED) {
        esp_netif_dhcps_start(apNetif);
      }
    }
    return true;
  }

  bool startWifiAp() {
    IPAddress localIp(192, 168, 4, 1);
    IPAddress gateway(192, 168, 4, 1);
    IPAddress subnet(255, 255, 255, 0);
    if (!WiFi.mode(WIFI_AP)) return false;
    WiFi.softAPConfig(localIp, gateway, subnet);
    const char* pass = (strlen(gConfig.cfg.wifiPass) >= 8) ? gConfig.cfg.wifiPass : nullptr;
    int hidden       = gConfig.cfg.wifiHidden ? 1 : 0;
    if (!WiFi.softAP(gConfig.cfg.wifiSsid, pass, 1, hidden, 4)) return false;
    // Lower cabin TX power to 11 dBm: full signal inside car, ~35-40% less RF heat, harder to spot outside
    WiFi.setTxPower(WIFI_POWER_11dBm);
    delay(80);
    if (WiFi.getMode() == WIFI_AP) {
      activeMode = NET_MODE_WIFI_AP;
      return true;
    }
    return false;
  }
};

extern NetManager gNet;
