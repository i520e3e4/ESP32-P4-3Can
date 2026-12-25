#pragma once
#include <Arduino.h>
#include <string>
constexpr size_t UPDATE_SIZE_UNKNOWN = static_cast<size_t>(-1);
inline struct MockUpdate {
  bool beginOk = true, writeOk = true, endOk = true;
  unsigned begins = 0, aborts = 0, finishes = 0;
  size_t bytes = 0;
  std::string received;
  bool begin(size_t) { ++begins; return beginOk; }
  size_t write(uint8_t* data, size_t n) {
    if (!writeOk) return 0;
    received.append(reinterpret_cast<const char*>(data), n);
    bytes += n;
    return n;
  }
  bool end(bool) { ++finishes; return endOk && bytes != 0; }
  void abort() { ++aborts; }
} Update;
