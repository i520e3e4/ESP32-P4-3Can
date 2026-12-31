#pragma once
#include <Arduino.h>
#include <WebServer.h>
#include <Update.h>
#include "../core/board_config.h"
#include "../core/settings.h"
#include "../core/vehicle_state.h"
#include "../features/feature_hub.h"
#include "../ui/web_ui_gz.h"
#include "net_manager.h"

class AppWebServer {
public:
  void begin() {
    const char* extra[] = { "X-P4-Request" };
    _srv.collectHeaders(extra,1);
    _srv.on("/", HTTP_GET, [this]() { handleRoot(); });
    _srv.on("/api/state", HTTP_GET, [this]() { handleState(); });
    _srv.on("/api/set", HTTP_POST, [this]() { if (isPageRequest()) handleSet(); });
    _srv.on("/api/service_mode", HTTP_POST, [this]() { if (isPageRequest()) handleServiceMode(); });
    _srv.on("/api/selftest", HTTP_POST, [this]() { if (isPageRequest()) handleSelfTest(); });
    _srv.on("/api/diag", HTTP_GET, [this]() { handleDiag(); });
    _srv.on("/api/diag_clear", HTTP_POST, [this]() { if (isPageRequest()) handleDiagClear(); });
    _srv.on("/api/sys", HTTP_POST, [this]() { if (isPageRequest()) handleSystem(); });
    _srv.on("/api/ota", HTTP_POST, [this]() { handleOtaDone(); }, [this]() { handleOtaChunk(); });
    _srv.onNotFound([this]() { reply(404,"接口不存在或已停用"); });
    _srv.begin();
  }

  void tick() {
    if (_pendingReboot) {
      if (int32_t(millis()-_rebootAtMs)>=0) ESP.restart();
      return;
    }
    _srv.handleClient();
    if (_uploadOpen && millis()-_lastUploadMs>15000) stopUpload("上传超时");
  }

private:
  WebServer _srv{80};
  bool _pendingReboot=false, _uploadOpen=false, _fileComplete=false;
  uint32_t _rebootAtMs=0, _lastUploadMs=0;
  String _otaErr;
  uint8_t _otaHeader[24]={};
  size_t _received=0;
  static constexpr size_t appCapacity=0x300000;
#ifdef P4_BUILD_VARIANT
  // Detect a non-matching brand signature (π3.14) or board image (C5/C6/Rev1/Rev3) inside the binary
  // before Update selects the new partition, independent of filename.
  size_t _signPos=0, _targetPos=0;
  template<size_t N>
  static void scanTag(const char (&tag)[N], size_t& pos, const uint8_t* bytes, size_t n) {
    for (size_t i=0; i<n && pos<N; ++i) {
      if (bytes[i]==uint8_t(tag[pos])) ++pos;
      else pos=bytes[i]==uint8_t(tag[0]) ? 1 : 0;
    }
  }
  static constexpr char signTag[]="P4_SIGN=\xCF\x80" "3.14";
  static constexpr char boardTag[]="P4_TARGET=" P4_BUILD_VARIANT;
#endif
  VehicleState _view;

  // No second login. The custom header keeps ordinary cross-site forms
  // from issuing a write. It is not a password or an authentication token.
  bool isPageRequest(bool respond=true) {
    if (_srv.header("X-P4-Request")!="1") {
      if (respond) reply(403,"请求已拒绝，请刷新页面");
      return false;
    }
    return true;
  }

  void reply(int code, const char* message, bool reboot=false) {
    String body = code==200 ? "{\"ok\":true,\"msg\":" : "{\"ok\":false,\"msg\":";
    appendEscapedJson(body,message);
    body += reboot ? ",\"reboot\":true}" : "}";
    _srv.sendHeader("Cache-Control","no-store");
    _srv.send(code,"application/json; charset=utf-8",body);
    if (reboot) {
      _pendingReboot=true;
      _rebootAtMs=millis()+700;
    }
  }

  static void appendEscapedJson(String& out, const char* s) {
    out += '"';
    for (const char* p = s; *p; ++p) {
      char c = *p;
      if (c == '"' || c == '\\') {
        out += '\\';
        out += c;
      } else if (static_cast<uint8_t>(c) >= 0x20) {
        out += c;
      }
    }
    out += '"';
  }

  void handleRoot() {
    _srv.sendHeader("Content-Encoding", "gzip");
    _srv.sendHeader("Cache-Control", "no-store");
    _srv.send_P(200, "text/html; charset=utf-8",
                reinterpret_cast<const char*>(WEB_UI_HTML_GZ),
                WEB_UI_HTML_GZ_LEN);
  }

  void handleState() {
    AppConfig c;
    uint32_t nowMs;
    bool strobe, serviceReady, autoConflict;
    uint8_t rolePorts[BUS_COUNT];
    int pedal;
    const char* reason;
    {
      RuntimeLock lock;
      nowMs=millis();
      gState.expire(nowMs);
      _view=gState;
      c=gConfig.cfg;
      strobe=c.modelConfirmed && gFeatures.driveAux.isStrobeActive();
      pedal=gFeatures.driveAux.effectivePedalTarget();
      serviceReady=_view.isPark() && gCan.bodyReady();
      reason=gFeatures.battPreheat.reason;
      autoConflict=gCan.hasAutoConflict();
      for (uint8_t r=0; r<BUS_COUNT; ++r) rolePorts[r]=gCan.effectivePortForRole(static_cast<BusRole>(r));
    }
    String j;
    if (!j.reserve(3200)) return reply(503,"内存不足");

    j += '{';
    j += "\"ver\":\"" FW_VERSION "\",";
#ifdef P4_BUILD_VARIANT
    j += "\"target\":\"" P4_BUILD_VARIANT "\",";
#else
    j += "\"target\":\"UNKNOWN\",";
#endif
    j += "\"up\":" + String(nowMs / 1000UL) + ",";
    j += "\"gear\":\"";
    j += _view.gearLabel();
    j += "\",";
    j += "\"spd\":" + String(_view.speedKph, 1) + ",";
    j += "\"ap\":" + String(_view.isApActive() ? 1 : 0) + ",";
    j += "\"basicAp\":" + String(_view.isBasicApActive() ? 1 : 0) + ",";
    j += "\"apRaw\":" + String(_view.apState) + ",";
    j += "\"nagReq\":" + String(_view.handsOnState) + ",";
    j += "\"apValid\":" + String(_view.apValid ? 1 : 0) + ",";
    j += "\"spdValid\":" + String(_view.speedValid ? 1 : 0) + ",";
    j += "\"parkReady\":" + String(_view.isPark() ? 1 : 0) + ",";
    j += "\"strobe\":" + String(strobe ? 1 : 0) + ",";
    j += "\"serviceReady\":" + String(serviceReady ? 1 : 0) + ",";
    j += "\"effPedal\":" + String(pedal) + ",";
    j += "\"stkPedal\":" + String(_view.pedalValid ? _view.stockPedalMap : -1) + ",";
    j += "\"turn\":" + String(_view.turnSignal) + ",";
    j += "\"trq\":" + String(_view.driverTorqueNm, 2) + ",";
    j += "\"brk\":" + String(_view.brakeApplied ? 1 : 0) + ",";
    // Battery & cabin heating feedback
    j += "\"bValid\":" + String(_view.battTempValid ? 1 : 0) + ",";
    j += "\"bTemp\":" + String(_view.battTempAvgC, 1) + ",";
    j += "\"bMin\":" + String(_view.battTempMinC, 1) + ",";
    j += "\"bMax\":" + String(_view.battTempMaxC, 1) + ",";
    j += "\"bHeat\":" + String(_view.battHeatActive ? 1 : 0) + ",";
    j += "\"bHeatValid\":" + String(_view.battHeatValid ? 1 : 0) + ",";
    j += "\"bRequested\":" + String(_view.battHeatRequested ? 1 : 0) + ",";
    j += "\"bRequestValid\":" + String(_view.battHeatRequestValid ? 1 : 0) + ",";
    j += "\"bMeasured\":" + String(_view.battAvgMeasured ? 1 : 0) + ",";
    j += "\"wValid\":" + String(_view.wheelFeedbackValid ? 1 : 0) + ",";
    j += "\"wActValid\":" + String(_view.wheelLevelValid ? 1 : 0) + ",";
    j += "\"wStkValid\":" + String(_view.f294_wheel.valid ? 1 : 0) + ",";
    j += "\"bReason\":";
    appendEscapedJson(j,reason);
    j += ",\"sValid\":[";
    for (int i=0;i<5;++i) {
      if (i) j += ',';
      j += _view.seatFeedbackValid[i] ? '1' : '0';
    }
    j += "],";
    j += "\"wDuty\":" + String(_view.wheelDutyPct) + ",";
    j += "\"wOn\":" + String(_view.wheelHeaterOn ? 1 : 0) + ",";
    j += "\"wAct\":" + String(_view.actualWheelLvl) + ",";
    j += "\"wStk\":" + String(_view.stockWheelLvl) + ",";
    j += "\"sAct\":[";
    for (int i = 0; i < 5; ++i) {
      if (i) j += ',';
      j += String(_view.actualSeatLvl[i]);
    }
    j += "],";
    // Thermal loop & compute unit chip temperatures + ESP32-P4 board SoC temperature
    static float p4TempC = 0.0f;
    static bool  p4TempOk = false;
    static uint32_t lastP4TempMs = 0;
    if (!p4TempOk || (nowMs - lastP4TempMs >= 2000U)) {
      lastP4TempMs = nowMs;
      float t = temperatureRead();
      if (isfinite(t) && t > -30.0f && t < 130.0f) {
        p4TempC = t;
        p4TempOk = true;
      }
    }
    j += "\"thm\":{";
    j += "\"p4Ok\":" + String(p4TempOk ? 1 : 0) + ",";
    j += "\"p4T\":" + String(p4TempC, 1) + ",";
    j += "\"apSource\":" + String(_view.apTempSource) + ",";
    j += "\"ambOk\":" + String(_view.ambientValid ? 1 : 0) + ",";
    j += "\"flowOk\":" + String(_view.flowValid ? 1 : 0) + ",";
    j += "\"evapOk\":" + String(_view.evapValid ? 1 : 0) + ",";
    j += "\"mcuOk\":" + String(_view.mcuTempValid ? 1 : 0) + ",";
    j += "\"mcuCpu\":" + String(_view.mcuCpuTempC) + ",";
    j += "\"mcuPcb\":" + String(_view.mcuPcbTempC) + ",";
    j += "\"apOk\":" + String(_view.apTempValid ? 1 : 0) + ",";
    j += "\"apSoc\":" + String(_view.apSocTempC) + ",";
    j += "\"coolOk\":" + String(_view.coolantValid ? 1 : 0) + ",";
    j += "\"batIn\":" + String(_view.batInletTempC, 1) + ",";
    j += "\"ptIn\":" + String(_view.ptInletTempC, 1) + ",";
    j += "\"amb\":" + String(_view.ambientTempC, 1) + ",";
    j += "\"batFlw\":" + String(_view.batFlowLpm, 1) + ",";
    j += "\"ptFlw\":" + String(_view.ptFlowLpm, 1) + ",";
    j += "\"cabOk\":" + String(_view.cabinTempValid ? 1 : 0) + ",";
    j += "\"cabT\":" + String(_view.cabinTempC, 1) + ",";
    j += "\"evapT\":" + String(_view.evapTempC, 1) + ",";
    j += "\"rpm\":" + String(_view.blowerRpm) + ",";
    j += "\"evapW\":" + String(_view.evapWatts) + ",";
    j += "\"oilOk\":" + String(_view.rearOilValid ? 1 : 0) + ",";
    j += "\"oilT\":" + String(_view.rearOilTempC) + ",";
    j += "\"oilFlw\":" + String(_view.rearOilFlowLpm, 1) + ",";
    j += "\"pcsOk\":" + String(_view.pcsTempValid ? 1 : 0) + ",";
    j += "\"pcsT\":" + String(_view.pcsDcdcTempC, 1) + ",";
    j += "\"chgT\":" + String(_view.pcsChgTempC, 1) + ",";
    j += "\"invFOk\":" + String(_view.invFrontValid ? 1 : 0) + ",";
    j += "\"invFT\":" + String(_view.invFrontTempC) + ",";
    j += "\"invROk\":" + String(_view.invRearValid ? 1 : 0) + ",";
    j += "\"invRT\":" + String(_view.invRearTempC) + ",";
    j += "\"vitOk\":" + String(_view.thVitalsValid ? 1 : 0) + ",";
    j += "\"pBat\":" + String(_view.pumpBatRpm) + ",";
    j += "\"pPt\":" + String(_view.pumpPtRpm) + ",";
    j += "\"fan\":" + String(_view.radFanRpm) + ",";
    j += "\"mdOk\":" + String(_view.thModeValid ? 1 : 0) + ",";
    j += "\"vMd\":" + String(_view.valveMode) + ",";
    j += "\"hpReq\":" + String(_view.hpReqMode);
    j += "},";

    // 3 CAN role statuses (BODY=0, CHASSIS=1, PARTY=2)
    j += "\"autoConflict\":" + String(autoConflict ? 1 : 0) + ",";
    j += "\"bus\":[";
    for (uint8_t r = 0; r < BUS_COUNT; ++r) {
      if (r) j += ',';
      BusRole role  = static_cast<BusRole>(r);
      uint8_t port  = rolePorts[r];
      bool    bound = (port < BUS_COUNT);
      bool    fresh = _view.isRoleFresh(role, nowMs);
      uint32_t age  = (_view.bus[r].lastRealRxMs == 0) ? 99999UL : (nowMs - _view.bus[r].lastRealRxMs);
      j += '{';
      j += "\"name\":\"";
      j += roleName(role);
      j += "\",";
      j += "\"bound\":" + String(bound ? 1 : 0) + ",";
      j += "\"port\":" + String(bound ? (port + 1) : 0) + ",";
      j += "\"txPin\":" + String(bound ? c.canTx[port] : -1) + ",";
      j += "\"rxPin\":" + String(bound ? c.canRx[port] : -1) + ",";
      j += "\"rx\":" + String(_view.bus[r].rxFrames) + ",";
      j += "\"tx\":" + String(_view.bus[r].txFrames) + ",";
      j += "\"blk\":" + String(_view.bus[r].silentBlocked) + ",";
      j += "\"fresh\":" + String(fresh ? 1 : 0) + ",";
      j += "\"age\":" + String(age) + ",";
      j += "\"off\":" + String(_view.bus[r].busOff ? 1 : 0) + ",";
      j += "\"ok\":" + String(_view.bus[r].driverInstalled ? 1 : 0) + ",";
      j += "\"rxErr\":" + String(_view.bus[r].rxErr) + ",";
      j += "\"txErr\":" + String(_view.bus[r].txErr) + ",";
      j += "\"busErr\":" + String(_view.bus[r].busErr) + ",";
      int mis = (_view.bus[r].detectedRole < BUS_COUNT && _view.bus[r].detectedRole != r) ? _view.bus[r].detectedRole : -1;
      j += "\"mis\":" + String(mis) + ",";
      j += "\"st\":" + String(_view.bus[r].selfTest);
      j += '}';
    }
    j += "],";

    // Active configuration
    j += "\"cfg\":{";
    j += "\"profile\":" + String(c.profile) + ",";
    j += "\"mdlOk\":" + String(c.modelConfirmed ? 1 : 0) + ",";
    j += "\"skin\":" + String(c.carSkin) + ",";
    j += "\"assist\":" + String(c.assist ? 1 : 0) + ",";
    j += "\"nag\":" + String(c.nagKiller ? 1 : 0) + ",";
    j += "\"autoLc\":" + String((c.apTierMode & 4U) ? 1 : 0) + ",";
    j += "\"blinker\":" + String(c.autoBlinker ? 1 : 0) + ",";
    j += "\"contAp\":" + String(c.continuousAp ? 1 : 0) + ",";
    j += "\"tlssc\":" + String((c.apTierMode & 1U) ? 1 : 0) + ",";
    j += "\"burst331\":" + String((c.apTierMode & 8U) ? 1 : 0) + ",";
    j += "\"hlStrobe\":" + String((c.apTierMode & 16U) ? 1 : 0) + ",";
    j += "\"tlHwy\":" + String(c.tlsscHighwayBlock ? 1 : 0) + ",";
    j += "\"tlNoa\":" + String(c.tlsscNoaBlock ? 1 : 0) + ",";
    j += "\"dmsOff\":" + String(c.dmsSuppress ? 1 : 0) + ",";
    j += "\"fsdViz\":" + String(c.fsdViz ? 1 : 0) + ",";
    j += "\"vizPause\":" + String(c.fsdVizPauseOnAp ? 1 : 0) + ",";
    j += "\"fbRst\":" + String(c.fastBootRestore) + ",";
    j += "\"pedal\":" + String(c.pedalMode) + ",";
    j += "\"apChill\":" + String(c.apAutoChill ? 1 : 0) + ",";
    j += "\"brkMode\":" + String(c.brakeStrobeMode) + ",";
    j += "\"busAutoMap\":" + String(c.busAutoMap ? 1 : 0) + ",";
    j += "\"hwy\":" + String(_view.isHighway ? 1 : 0) + ",";
    j += "\"noa\":" + String(_view.isNoaActive() ? 1 : 0) + ",";
    j += "\"htOn\":" + String(c.heatOverride ? 1 : 0) + ",";
    j += "\"wHeat\":" + String(c.wheelHeat) + ",";
    j += "\"sHeat\":[";
    for (int i = 0; i < 5; ++i) {
      if (i) j += ',';
      j += String(c.seatHeat[i]);
    }
    j += "],";
    j += "\"bPre\":" + String(c.battPreheat ? 1 : 0) + ",";
    j += "\"bTgt\":" + String(c.battTargetC) + ",";
    j += "\"txPins\":[" + String(c.canTx[0]) + "," + String(c.canTx[1]) + "," + String(c.canTx[2]) + "],";
    j += "\"rxPins\":[" + String(c.canRx[0]) + "," + String(c.canRx[1]) + "," + String(c.canRx[2]) + "],";
    j += "\"wfHide\":" + String(c.wifiHidden ? 1 : 0) + ",";
    j += "\"wfDriveOff\":" + String((c.wifiAutoOffDrive & 0x01U) ? 1 : 0) + ",";
    j += "\"wfIdleOff\":" + String((c.wifiAutoOffDrive & 0x02U) ? 1 : 0) + ",";
    j += "\"ssid\":";
    appendEscapedJson(j, c.wifiSsid);
    j += "},";

    // Network info
    j += "\"net\":{";
    j += "\"mode\":\"";
    j += gNet.modeLabel();
    j += "\",\"ip\":\"";
    j += gNet.currentIp();
    j += "\",\"clients\":" + String(gNet.connectedClients());
    j += "}";

    j += '}';

    _srv.sendHeader("Cache-Control", "no-store");
    _srv.send(200, "application/json; charset=utf-8", j);
  }

  AppConfig readConfig() {
    RuntimeLock lock;
    return gConfig.cfg;
  }

  void handleSet() {
    if (maintenance || _srv.args()!=1) return reply(400,"每次只能更改一项设置");
    String key=_srv.argName(0), value=_srv.arg(0);
    if (key=="bPre" || key=="htOn" || key=="wHeat" ||
        (key.length()==2 && key[0]=='s')) {
      // A heat request belongs only to the live session. Validate and apply
      // it in one critical section, without saving a stale copy to flash.
      const char* error;
      int code=400;
      {
        RuntimeLock lock;
        AppConfig next=gConfig.cfg;
        error=applySetting(next,key.c_str(),value.c_str());
        if (!error) {
          code=409;
          gState.expire(millis());
          if (key=="bPre") {
            auto& preheat=gFeatures.battPreheat;
            if (!next.battPreheat) preheat.reset("已手动停止");
            else if (!preheat.start(millis())) error=preheat.reason;
          } else if (next.heatOverride && !gCan.canRequestHeat()) {
            error="车身总线未就绪";
          } else {
            gConfig.cfg=next;
          }
        }
      }
      return error ? reply(code,error) : reply(200,"");
    }
    AppConfig next=readConfig();
    if (key=="busAutoMap" && isDrivingBlocked())
      return reply(409,"行车中禁止切换总线认路模式，请挂入 P 挡停稳后操作");
    const char* error=applySetting(next,key.c_str(),value.c_str());
    if (error) return reply(400,error);
    if (key=="assist" && !next.assist) {
      RuntimeLock lock;
      gConfig.cfg.assist=false;
      gFeatures.cancelDriving();
    }
    if (!gConfig.save(next)) return reply(503,"保存失败，请检查设备存储并重新读取状态");
    {
      RuntimeLock lock;
      // A timeout or bus fault may have ended a session during the NVS write.
      auto& live=gConfig.cfg;
      if (key=="assist" || key=="brkMode" || key=="hlStrobe" || key=="nag" || key=="autoLc" ||
          key=="blinker" || key=="contAp") gFeatures.cancelDriving();
      live.assist=next.assist;
      live.nagKiller=next.nagKiller;
      live.autoBlinker=next.autoBlinker;
      live.continuousAp=next.continuousAp;
      live.apTierMode=next.apTierMode;
      live.tlsscHighwayBlock=next.tlsscHighwayBlock;
      live.tlsscNoaBlock=next.tlsscNoaBlock;
      live.dmsSuppress=next.dmsSuppress;
      live.fsdViz=next.fsdViz;
      live.fsdVizPauseOnAp=next.fsdVizPauseOnAp;
      live.fastBootRestore=next.fastBootRestore;
      live.pedalMode=next.pedalMode;
      live.apAutoChill=next.apAutoChill;
      live.brakeStrobeMode=next.brakeStrobeMode;
      live.battTargetC=next.battTargetC;
      live.busAutoMap=next.busAutoMap;
      live.wifiAutoOffDrive=next.wifiAutoOffDrive;
      if (key=="busAutoMap") gCan.setAutoMap(live.busAutoMap != 0);
      gState.expire(millis());
      gFeatures.battPreheat.tick(millis());
    }
    reply(200,"");
  }

  void handleSelfTest() {
    if (maintenance || _srv.args()) return reply(409,"设备忙或请求参数无效");
    String err;
    bool ok = false;
    {
      RuntimeLock lock;
      ok = gCan.runBenchSelfTest(err);
    }
    if (!ok) return reply(409, err.c_str());
    reply(200, "自检已完成，请查看下方三路状态");
  }

  void handleDiag() {
    int lim = 100;
    if (_srv.hasArg("limit")) {
      int n = _srv.arg("limit").toInt();
      if (n >= 1 && n <= 500) lim = n;
    }
    String text;
    gDiag.formatText(text, static_cast<uint16_t>(lim));
    _srv.sendHeader("Cache-Control", "no-store");
    _srv.send(200, "text/plain; charset=utf-8", text);
  }

  void handleDiagClear() {
    if (maintenance || _srv.args()) return reply(409, "设备忙或请求参数无效");
    if (!gDiag.clearAll()) return reply(503, "清空日志失败");
    reply(200, "诊断日志已清空");
  }

  void handleServiceMode() {
    if (_srv.args()) return reply(400,"请求参数无效");
    String err;
    bool ok=false;
    {
      RuntimeLock lock;
      gState.expire(millis());
      if (!gCan.bodyReady() || !gState.isPark()) err="需要本次连接的有效 P 挡、零车速和车身总线";
      else ok=gFeatures.driveAux.triggerServiceMode(err);
    }
    reply(ok ? 200 : 409, ok ? "已提交请求，请在车机确认结果" : err.c_str());
  }

  static bool isDrivingBlocked() {
    RuntimeLock lock;
    gState.expire(millis());
    if (gState.speedValid && fabsf(gState.speedKph) >= 0.5f) return true;
    if (gState.gearValid && (gState.gear == 2 || gState.gear == 3 || gState.gear == 4)) return true;
    return false;
  }

  void pauseRequests(bool keep331ForOta = false) {
    RuntimeLock lock;
    const bool keep = keep331ForOta && gConfig.cfg.driveEnabled() && gState.isPark() &&
                      gState.isRoleFresh(BUS_CHASSIS, millis());
    maintenance=true;
    otaKeep331=keep;
    gCan.invalidate();
    gCan.pauseDrivers(keep);
  }
  void resumeMonitoring() {
    RuntimeLock lock;
    otaKeep331=false;
    gCan.resumeDrivers();
    gCan.invalidate();
    maintenance=false;
  }

  void handleSystem() {
    if (maintenance || !_srv.args()) return reply(409,"设备忙或缺少参数");
    if (_srv.hasArg("action")) {
      String action=_srv.arg("action");
      if (_srv.args()!=1 || (action!="reset" && action!="reboot"))
        return reply(400,"不支持的系统操作");
      if (isDrivingBlocked())
        return reply(409,"行车中禁止重启或恢复出厂，请挂入 P 挡停稳后操作");
      pauseRequests();
      if (action=="reset" && !gConfig.factoryReset()) {
        resumeMonitoring();
        return reply(503,"清除失败，未重启");
      }
      return reply(200,"设备正在重启",true);
    }
    AppConfig next=readConfig();
    for (int i=0;i<_srv.args();++i) {
      String key=_srv.argName(i), val=_srv.arg(i);
      for (int k=0;k<i;++k)
        if (key==_srv.argName(k)) return reply(400,"参数重复");
      int n;
      if (key=="profile" && parseNumber(val.c_str(),0,PROFILE_COUNT-1,n)) {
        next.profile=n;
        next.modelConfirmed=true;
        next.assist=false;
        next.stopRequests();
      } else if (key=="skin" && parseNumber(val.c_str(),0,3,n)) {
        next.carSkin=n;
      } else if (key=="wfHide" && parseNumber(val.c_str(),0,1,n)) {
        next.wifiHidden=n;
      } else if (key=="ssid" && val.length()>0 && val.length()<=32) {
        strlcpy(next.wifiSsid,val.c_str(),sizeof(next.wifiSsid));
      } else if (key=="pass" && val.length()>=8 && val.length()<=32) {
        memset(next.wifiPass,0,sizeof(next.wifiPass));
        strlcpy(next.wifiPass,val.c_str(),sizeof(next.wifiPass));
        next.initialPassword=false;
      } else if (key.length()==3 && (key[0]=='t'||key[0]=='r') && key[1]=='x' &&
                 key[2]>='0' && key[2]<='2' && parseNumber(val.c_str(),0,54,n)) {
        (key[0]=='t' ? next.canTx : next.canRx)[key[2]-'0']=n;
        next.assist=false;
      } else return reply(400,"参数错误，请检查无线密码或引脚设置");
    }
    if (!ConfigStore::valid(next)) return reply(400,"请检查引脚重复、保留引脚、网络与车型配置");
    if (_srv.args()==1 && _srv.hasArg("skin")) {
      if (!gConfig.save(next)) return reply(503,"外观保存失败");
      {
        RuntimeLock lock;
        gConfig.cfg.carSkin=next.carSkin;
      }
      return reply(200,"");
    }
    if (isDrivingBlocked())
      return reply(409,"行车中禁止更改车型、引脚或重启热点，请挂入 P 挡停稳后操作");
    pauseRequests();
    if (!gConfig.save(next)) {
      resumeMonitoring();
      return reply(503,"保存失败，已保留当前配置");
    }
    // Pin assignments and bus roles become effective only in the next session.
    reply(200,"已保存，网关重启中",true);
  }

  void stopUpload(const char* msg) {
    _otaErr=msg;
    if (_uploadOpen) {
      Update.abort();
      resumeMonitoring();
    }
    _uploadOpen=false;
    _fileComplete=false;
  }

  void handleOtaChunk() {
    if (!_srv.hasUpload()) return;
    auto& up=_srv.upload();
    _lastUploadMs=millis();
    if (up.status==UPLOAD_FILE_START) {
      if (!isPageRequest(false)) return stopUpload("请求已拒绝");
      if (_uploadOpen || maintenance) return stopUpload("请一次上传一个固件");
      if (isDrivingBlocked()) return stopUpload("行车中禁止 OTA 升级，请挂入 P 挡停稳后操作");
      _otaErr="";
      _received=0;
      if (up.name!="firmware" || !up.filename.endsWith(".bin"))
        return stopUpload("请选择有效的 .bin 升级固件文件");
#ifdef P4_BUILD_VARIANT
      _signPos=_targetPos=0;
#endif
      pauseRequests(true);
      _uploadOpen=true;
      _fileComplete=false;
      if (!Update.begin(UPDATE_SIZE_UNKNOWN)) stopUpload("无法启动更新");
    } else if (_uploadOpen) {
      if (up.status==UPLOAD_FILE_ABORTED) return stopUpload("上传已中断");
      if (up.status==UPLOAD_FILE_WRITE) {
#ifdef P4_BUILD_VARIANT
        scanTag(signTag,_signPos,up.buf,up.currentSize);
        scanTag(boardTag,_targetPos,up.buf,up.currentSize);
#endif
        if (_fileComplete || up.currentSize>appCapacity-_received)
          return stopUpload("固件大小超出应用分区");
        size_t skip=0;
        if (_received<sizeof(_otaHeader)) {
          const size_t need=sizeof(_otaHeader)-_received;
          skip=up.currentSize<need ? up.currentSize : need;
          memcpy(_otaHeader+_received,up.buf,skip);
          _received+=skip;
          if (_received<sizeof(_otaHeader)) return;
          if (_otaHeader[0]!=0xe9 || !_otaHeader[1] || _otaHeader[1]>16 ||
              _otaHeader[12]!=0x12 || _otaHeader[13]!=0 || _otaHeader[23]!=1)
            return stopUpload("不是有效的 .OTA.bin 应用固件（请勿上传 FULLFLASH 整包或损坏文件）");
          if (Update.write(_otaHeader,sizeof(_otaHeader))!=sizeof(_otaHeader))
            return stopUpload("固件写入失败");
        }
        const size_t body=up.currentSize-skip;
        if (body && Update.write(up.buf+skip,body)!=body) return stopUpload("固件写入失败");
        _received+=body;
      }
      if (up.status==UPLOAD_FILE_END) {
        if (_received<64 || up.totalSize!=_received) return stopUpload("固件长度不符");
        _fileComplete=true;
      }
    }
  }

  void handleOtaDone() {
    if (!isPageRequest()) return stopUpload("请求已拒绝");
    if (!_uploadOpen || !_fileComplete) {
      if (_uploadOpen) stopUpload("固件不完整");
      return reply(400,_otaErr.length() ? _otaErr.c_str() : "未接收到固件");
    }
#ifdef P4_BUILD_VARIANT
    if (_signPos!=sizeof(signTag)) {
      stopUpload("固件签名校验失败（非 π3.14 固件），未重启");
      return reply(400,_otaErr.c_str());
    }
    if (_targetPos!=sizeof(boardTag)) {
      stopUpload("固件板型校验失败（C5/C6/Rev1/Rev3 不匹配），未重启");
      return reply(400,_otaErr.c_str());
    }
#endif
    if (!Update.end(true)) {
      char msg[180];
      snprintf(msg, sizeof(msg),
               "固件完整性校验失败（错误码 %u，可能下载不完整、文件损坏或传输丢包），请重新下载 .OTA.bin 重试，未重启",
               static_cast<unsigned>(Update.getError()));
      stopUpload(msg);
      return reply(400,_otaErr.c_str());
    }
    _uploadOpen=false;
    _fileComplete=false;
    if (_srv.arg("wipe")=="1" && !gConfig.factoryReset())
      return reply(500,"升级已写入，但清除设置失败，设备将重启",true);
    reply(200,"固件已写入，重启后请核对版本",true);
  }

};

extern AppWebServer gWeb;
