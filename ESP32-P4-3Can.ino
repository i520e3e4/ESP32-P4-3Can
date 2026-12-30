#include <Arduino.h>
#include "core/board_config.h"
#include "core/config_store.h"
#include "core/diag_log.h"
#include "core/vehicle_state.h"
#include "core/twai_manager.h"
#include "features/feature_hub.h"
#include "net/net_manager.h"
#include "net/web_server.h"

ConfigStore    gConfig;
DiagLog        gDiag;
VehicleState   gState;
TwaiBusManager gCan;
FeatureHub     gFeatures;
NetManager     gNet;
AppWebServer   gWeb;

static void onCanStockFrame(BusRole role, uint32_t id, const uint8_t* data, uint8_t dlc, uint32_t nowMs) {
  gFeatures.onRxFrame(role, id, data, dlc, nowMs);
}

static void onSessionEnd() {
  gFeatures.cancelDriving();
  gFeatures.battPreheat.reset("连接已重置，预热请求已停止");
}

static void canRealtimeTask(void*) {
  for (;;) {
    if (maintenance) {
      {
        RuntimeLock lock;
        if (otaKeep331) gCan.serviceOta331KeepAlive(0x12U);
      }
      vTaskDelay(15);
      continue;
    }
    {
      RuntimeLock lock;
      gCan.checkBusHealth(millis());
      gCan.pollRx();
      gFeatures.tick(millis());
    }
    vTaskDelay(1);
  }
}

void setup() {
  runtimeMutex = xSemaphoreCreateMutex();
  if (!runtimeMutex || !gConfig.begin()) {
    for (uint8_t i = 0; i < BUS_COUNT; ++i) {
      pinMode(DEFAULT_CAN_TX[i], OUTPUT);
      digitalWrite(DEFAULT_CAN_TX[i], HIGH);
    }
    Serial.begin(115200);
    Serial.println("Settings unavailable. CAN and network disabled.");
    return;
  }
  if (gConfig.cfg.modelConfirmed) {
    gCan.begin(onCanStockFrame, onSessionEnd);
    gFeatures.apUnlock.startBootBurst(millis());
    if (xTaskCreatePinnedToCore(canRealtimeTask,"can_rt",8192,nullptr,5,nullptr,1)!=pdPASS) {
      Serial.begin(115200);
      Serial.println("CAN task unavailable. No vehicle requests.");
    }
  } else {
    // Keep uninitialized CAN TX pins driven HIGH (recessive) so transceivers never pull the vehicle bus dominant
    for (uint8_t i = 0; i < BUS_COUNT; ++i) {
      if (gConfig.cfg.canTx[i] >= 0) {
        pinMode(gConfig.cfg.canTx[i], OUTPUT);
        digitalWrite(gConfig.cfg.canTx[i], HIGH);
      }
    }
  }
  Serial.begin(115200);
  gNet.begin();
  gWeb.begin();
#ifdef P4_BUILD_VARIANT
  Serial.println("P4_SIGN=\xCF\x80" "3.14");
  Serial.println("P4_TARGET=" P4_BUILD_VARIANT);
#endif
  Serial.printf("[%s v%s] Ready | Net=%s IP=%s\n", FW_NAME, FW_VERSION,
                gNet.modeLabel(), gNet.currentIp().c_str());
}

void loop() {
  if (!gConfig.ready) { delay(1000); return; }
  // A newly generated setup credential is available locally until changed.
  // Never print the user's own Wi-Fi password.
  static bool shown=false;
  if (!Serial) shown=false;
  if (!shown && Serial && gConfig.cfg.initialPassword) {
    Serial.printf("Setup Wi-Fi password: %s\n",gConfig.cfg.wifiPass);
    shown=true;
  }
  // Lazy NVS persistence for live 0x331 snapshot on Core 0 (never blocks CAN task)
  CanSnapshotBlob snap = {};
  bool saveSnap = false;
  if (!maintenance) {
    RuntimeLock lock;
    saveSnap = gFeatures.apUnlock.takePendingSnapshot(snap) &&
               memcmp(&snap, &gConfig.savedSnap, sizeof(CanSnapshotBlob)) != 0;
  }
  if (saveSnap && gConfig.writeSnapshotNvs(snap)) {
    RuntimeLock lock;
    gConfig.savedSnap = snap;
  }
  static uint32_t lastWifiChkMs = 0;
  static uint32_t lastTempReadMs = 0;
  static float    cachedSocTempC = NAN;
  const uint32_t nowLoop = millis();
  if (!maintenance && (nowLoop - lastWifiChkMs >= 250U)) {
    lastWifiChkMs = nowLoop;
    if (isnan(cachedSocTempC) || (nowLoop - lastTempReadMs >= 2000U)) {
      lastTempReadMs = nowLoop;
      float t = temperatureRead();
      if (isfinite(t) && t > -30.0f && t < 130.0f) cachedSocTempC = t;
    }
    bool wfDriveOff = false, wfIdleOff = false, inDriveOrRev = false, inPark = false, brakeNow = false, anyBusFresh = false;
    {
      RuntimeLock lock;
      wfDriveOff   = (gConfig.cfg.wifiAutoOffDrive & 0x01U) != 0;
      wfIdleOff    = (gConfig.cfg.wifiAutoOffDrive & 0x02U) != 0;
      inDriveOrRev = gState.gearValid && (gState.gear == 4 || gState.gear == 2);
      inPark       = gState.gearValid && gState.gear == 1;
      brakeNow     = gState.brakeValid && gState.brakeApplied;
      anyBusFresh  = gState.isRoleFresh(BUS_BODY, nowLoop) ||
                     gState.isRoleFresh(BUS_CHASSIS, nowLoop) ||
                     gState.isRoleFresh(BUS_PARTY, nowLoop);
    }
    gNet.tickWifiPower(wfDriveOff, wfIdleOff, inDriveOrRev, inPark, brakeNow, anyBusFresh, cachedSocTempC, nowLoop);
    gDiag.tickPersist(nowLoop, inPark || !anyBusFresh);
  }
  gWeb.tick();
  delay(2);
}
