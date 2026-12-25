#pragma once
#include <WiFi.h>
constexpr int ETH_PHY_TLK110 = 1, ETH_PHY_IP101 = 2, EMAC_CLK_EXT_IN = 3;
inline struct MockEth {
  bool begin(int, int, int, int, int, int) { return false; }
  void config(IPAddress, IPAddress, IPAddress) {}
  IPAddress localIP() const { return {192, 168, 4, 1}; }
  bool linkUp() const { return false; }
} ETH;
