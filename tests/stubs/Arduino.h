#pragma once
// Host-only dependencies. The simulated clock advances only in the test.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
using std::max;
using String = std::string;
inline uint32_t now_ms = 0;
inline uint32_t millis() { return now_ms; }
template<class T, class U, class V>
T constrain(T n, U lo, V hi) { return std::clamp(n, T(lo), T(hi)); }
#if !defined(__APPLE__)
inline size_t strlcpy(char *to, const char *from, size_t n) {
  return std::snprintf(to, n, "%s", from);
}
#endif
using SemaphoreHandle_t = void*;
inline int fake_lock;
inline SemaphoreHandle_t xSemaphoreCreateMutex() { return &fake_lock; }
constexpr int pdTRUE = 1;
inline int pdMS_TO_TICKS(int t) { return t; }
inline int xSemaphoreTake(SemaphoreHandle_t, int) { return pdTRUE; }
inline void xSemaphoreGive(SemaphoreHandle_t) {}
constexpr unsigned portMAX_DELAY=0x7fffffff;
