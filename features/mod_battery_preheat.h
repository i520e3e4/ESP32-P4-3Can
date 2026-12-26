#pragma once
#include "../core/twai_manager.h"

class ModBatteryPreheat {
public:
  uint32_t txCount = 0;
  const char* reason = "";

  bool isArmed() const { return _layout != 0; }

  void reset(const char* message) {
    gConfig.cfg.battPreheat = false;
    _layout = 0;
    reason = message;
  }

  const char* blocked(uint8_t target, uint32_t now) const {
    if (!gCan.canRequestHeat()) return "车身总线未就绪";
    const auto& body = gState.bus[BUS_BODY];
    if (now - body.sessionStartMs < 3000 || body.sessionRx < 50) return "等待车身总线稳定";
    if (!gState.battTempValid || !gState.battAvgMeasured) return "缺少有效的电池实测均温";
    if (gState.battTempAvgC >= target) return "电池已达到目标温度";
    if (!gState.tripPlanId || !gState.f347_tripPlan.valid) return "未识别本次连接的原车行程报文 (0x347/0x082)";
    return nullptr;
  }

  bool start(uint32_t now) {
    if (gConfig.cfg.battPreheat) return true;
    const char* error = blocked(gConfig.cfg.battTargetC, now);
    if (error) { reset(error); return false; }
    _layout = gState.tripPlanId;
    _startMs = _lastFeedbackMs = now;
    _lastKeepAliveMs = 0;
    reason = "已请求预热，等待车端加热反馈";
    gConfig.cfg.battPreheat = true;
    return true;
  }

  void tick(uint32_t now) {
    if (!gConfig.cfg.battPreheat) return;
    const char* error = blocked(gConfig.cfg.battTargetC, now);
    if (error) return reset(error);
    if (_layout != gState.tripPlanId) return reset("温控数据来源已变化");
    if (now - _startMs >= 30U * 60U * 1000U) return reset("本次请求已满 30 分钟");

    if (gState.battHeatValid && gState.battHeatActive) {
      reason = "检测到电池加热功率";
      _lastFeedbackMs = now;
    } else if (_layout == 0x347 && gState.battHeatRequestValid && gState.battHeatRequested) {
      reason = "车端已请求加热";
      _lastFeedbackMs = now;
    } else if (now - _lastFeedbackMs >= 45000U) {
      reset("45 秒未检测到加热反馈，已停止请求");
      return;
    } else {
      reason = "已请求预热，等待车端加热反馈";
    }

    // 250 ms keep-alive on live UI_tripPlanning template (0x347 or 0x082)
    if (gState.f347_tripPlan.valid && (now - _lastKeepAliveMs >= 250)) {
      _lastKeepAliveMs = now;
      uint8_t out[8];
      memcpy(out, gState.f347_tripPlan.data, 8);
      buildTripPlan(out);
      if (gCan.sendFrame(BUS_BODY, _layout, out, 8)) ++txCount;
    }
  }

  void onRxFrame(BusRole role, uint32_t id, const uint8_t* d, uint8_t dlc, uint32_t now) {
    if (role != BUS_BODY || dlc != 8 || !gConfig.cfg.battPreheat) return;

    // 1. UI_tripPlanning (0x347 / 0x082) — primary supercharger preconditioning trigger
    // Only act on frames accepted by VehicleState (filters out non-trip-planning alerts sharing 0x347)
    if (id == _layout && (id == 0x347 || id == 0x082)) {
      if (!gState.f347_tripPlan.valid || gState.f347_tripPlan.rxMs != now) return;
      tick(now);
      if (!gConfig.cfg.battPreheat) return;
      uint8_t out[8];
      memcpy(out, d, 8);
      buildTripPlan(out);
      if (memcmp(out, d, 8) != 0 && gCan.requestHeat(id, out)) {
        ++txCount;
        _lastKeepAliveMs = now;
      }
      return;
    }

    // 2. UI_vehicleControl2 (0x3B3) — companion preconditioning bit 23
    if (id == 0x3B3) {
      tick(now);
      if (!gConfig.cfg.battPreheat || (d[2] & 0x80U)) return;
      uint8_t out[8];
      memcpy(out, d, 8);
      out[2] |= 0x80U;
      if (gCan.requestHeat(id, out)) ++txCount;
    }
  }

private:
  uint16_t _layout = 0;
  uint32_t _startMs = 0, _lastFeedbackMs = 0, _lastKeepAliveMs = 0;

  static void buildTripPlan(uint8_t out[8]) {
    out[0] = 0xAFU; // tripPlanningActive + navToSupercharger + V3 + ACTIVE_HEAT + requestActiveBatteryHeating
    out[1] = 56U;   // 56 * 125W = 7000W
    out[2] = static_cast<uint8_t>(constrain(gConfig.cfg.battTargetC, 25, 45) * 4U);
  }
};
