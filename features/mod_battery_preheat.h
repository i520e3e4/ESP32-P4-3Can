#pragma once
#include "../core/twai_manager.h"

class ModBatteryPreheat {
public:
  uint32_t txCount = 0;
  const char* reason = "";

  void reset(const char* message) {
    gConfig.cfg.battPreheat = false;
    _layout = 0;
    reason = message;
  }

  const char* blocked(uint8_t target, uint32_t now) const {
    if (!gCan.canRequestHeat()) return "车身总线未就绪";
    const auto& body=gState.bus[BUS_BODY];
    if (now-body.sessionStartMs < 15000 || body.sessionRx <= 1000) return "等待车身总线稳定";
    if (!gState.battTempValid || !gState.battAvgMeasured) return "缺少有效的电池实测均温";
    if (gState.battTempAvgC >= target) return "电池已达到目标温度";
    if (!gState.tripPlanId || !gState.f347_tripPlan.valid || !gState.f3B3_vehCtrl2.valid) return "未识别本次连接的原车温控数据";
    return nullptr;
  }

  bool start(uint32_t now) {
    if (gConfig.cfg.battPreheat) return true;
    const char* error = blocked(gConfig.cfg.battTargetC,now);
    if (error) { reset(error); return false; }
    _layout = gState.tripPlanId;
    _startMs = _lastFeedbackMs = now;
    reason = "已请求，等待车端反馈";
    gConfig.cfg.battPreheat = true;
    return true;
  }

  void tick(uint32_t now) {
    if (!gConfig.cfg.battPreheat) return;
    const char* error = blocked(gConfig.cfg.battTargetC,now);
    if (error) return reset(error);
    if (_layout != gState.tripPlanId) return reset("温控数据来源已变化");
    if (now - _startMs >= 30U*60U*1000U) return reset("本次请求已满 30 分钟");
    if (gState.battHeatValid && gState.battHeatActive) {
      reason = "检测到加热功率";
      _lastFeedbackMs = now;
    } else if (_layout == 0x347 && gState.battHeatRequestValid && gState.battHeatRequested) {
      reason = "车端已请求加热，实际功率未知";
      _lastFeedbackMs = now;
    } else if (now - _lastFeedbackMs >= 30000U) {
      reset("30 秒未检测到有效反馈，已停止请求");
    } else {
      reason = "已请求，等待车端反馈";
    }
  }

  void onRxFrame(BusRole role, uint32_t id, const uint8_t* d, uint8_t dlc, uint32_t now) {
    if (role != BUS_BODY || id != 0x3B3 || dlc != 8 || !gConfig.cfg.battPreheat) return;
    tick(now);
    if (!gConfig.cfg.battPreheat || (d[2] & 0x80U)) return;
    // Only forward a request to the vehicle's own thermal controller.
    // Do not alter navigation, charge destination, target power or BMS data.
    uint8_t out[8];
    memcpy(out,d,8);
    out[2] |= 0x80U;
    if (gCan.requestHeat(id,out)) ++txCount;
  }

private:
  uint16_t _layout = 0;
  uint32_t _startMs = 0, _lastFeedbackMs = 0;
};
