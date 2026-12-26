#pragma once
#include <Arduino.h>

// Only the CAN task accesses the transport. Copy state under this lock and do
// not hold it over network responses, OTA operations or Preferences writes.
inline SemaphoreHandle_t runtimeMutex = nullptr;
inline bool maintenance = false;
inline bool otaKeep331  = false;
class RuntimeLock {
public:
  RuntimeLock() { xSemaphoreTake(runtimeMutex, portMAX_DELAY); }
  ~RuntimeLock() { xSemaphoreGive(runtimeMutex); }
  RuntimeLock(const RuntimeLock&) = delete;
  RuntimeLock& operator=(const RuntimeLock&) = delete;
};
