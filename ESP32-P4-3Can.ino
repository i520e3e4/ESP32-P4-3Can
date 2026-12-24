#include <Arduino.h>
#include "core/board_config.h"
#include "core/config_store.h"
#include "core/vehicle_state.h"
#include "core/twai_manager.h"
#include "features/feature_hub.h"
#include "net/net_manager.h"
#include "net/web_server.h"

ConfigStore    gConfig;
VehicleState   gState;
TwaiBusManager gCan;
FeatureHub     gFeatures;
NetManager     gNet;
AppWebServer   gWeb;

static void onCanStockFrame(BusRole role, uint32_t id, const uint8_t* data, uint8_t dlc, uint32_t nowMs) {
  gFeatures.onRxFrame(role, id, data, dlc, nowMs);
}

static void canRealtimeTask(void* /*arg*/) {
  for (;;) {
    gCan.pollRx();
    uint32_t nowMs = millis();
    gFeatures.tick(nowMs);
    gCan.checkBusHealth(nowMs);
    gState.tickSnapshotSupervisor(nowMs);
    vTaskDelay(pdMS_TO_TICKS(1));
  }
}

void setup() {
  Serial.begin(115200);
  gConfig.begin();
  if (gConfig.cfg.fastBootRestore && gConfig.hasValidSnapshot()) {
    gState.restoreFromSnapshot(gConfig.savedSnap);
  }
  gCan.begin(onCanStockFrame);

  // Pin deterministic CAN RX/TX processing to Core 1 so Web/OTA traffic never stalls CAN timing
  xTaskCreatePinnedToCore(
      canRealtimeTask,
      "can_rt",
      6144,
      nullptr,
      5,
      nullptr,
      1);

  // Start Wi-Fi AP (ESP-Hosted C6/C5) with automatic fallback to RMII Ethernet (192.168.4.1)
  gNet.begin();
  gWeb.begin();

  Serial.printf("[%s v%s] Ready | Net=%s IP=%s\n",
                FW_NAME, FW_VERSION,
                gNet.modeLabel(), gNet.currentIp().c_str());
}

void loop() {
  gWeb.tick();
  delay(2);
}
