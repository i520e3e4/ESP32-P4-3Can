#pragma once
#include <Arduino.h>
struct IPAddress {
  IPAddress(int, int, int, int) {}
  String toString() const { return "192.168.4.1"; }
};
constexpr int WIFI_AP = 1;
inline struct MockWiFi {
  void setPins(int, int, int, int, int, int, int) {}
  bool mode(int) { return true; }
  int getMode() { return WIFI_AP; }
  bool softAPConfig(IPAddress, IPAddress, IPAddress) { return true; }
  bool softAP(const char*, const char*, int, int, int) { return true; }
  IPAddress softAPIP() const { return {192, 168, 4, 1}; }
  uint8_t softAPgetStationNum() const { return 2; }
} WiFi;
