#pragma once
#include <Arduino.h>
#include <WebServer.h>
#include <Update.h>
#include "../core/board_config.h"
#include "../core/config_store.h"
#include "../core/vehicle_state.h"
#include "../features/feature_hub.h"
#include "../ui/web_ui_gz.h"
#include "net_manager.h"

class AppWebServer {
public:
  void begin() {
    _srv.on("/", HTTP_GET, [this]() { handleRoot(); });
    _srv.on("/api/state", HTTP_GET, [this]() { handleState(); });
    _srv.on("/api/set", HTTP_POST, [this]() { handleSet(); });
    _srv.on("/api/service_mode", HTTP_POST, [this]() { handleServiceMode(); });
    _srv.on("/api/sys", HTTP_POST, [this]() { handleSystem(); });
    _srv.on(
        "/api/ota",
        HTTP_POST,
        [this]() { handleOtaDone(); },
        [this]() { handleOtaChunk(); });
    _srv.onNotFound([this]() { handleRoot(); });
    _srv.begin();
  }

  void tick() {
    _srv.handleClient();
    if (_pendingReboot && millis() >= _rebootAtMs) {
      ESP.restart();
    }
  }

private:
  WebServer _srv{80};
  bool      _pendingReboot = false;
  uint32_t  _rebootAtMs    = 0;
  bool      _otaOk         = false;
  String    _otaErr;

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
    uint32_t nowMs = millis();
    String j;
    j.reserve(1150);

    j += '{';
    j += "\"ver\":\"" FW_VERSION "\",";
    j += "\"up\":" + String(nowMs / 1000UL) + ",";
    j += "\"gear\":\"";
    j += gState.gearLabel();
    j += "\",";
    j += "\"spd\":" + String(gState.speedKph, 1) + ",";
    j += "\"ap\":" + String(gState.isApActive() ? 1 : 0) + ",";
    j += "\"apRaw\":" + String(gState.apState) + ",";
    j += "\"nagReq\":" + String(gState.handsOnState) + ",";
    j += "\"nagPulse\":" + String(gFeatures.nag.isPulsing() ? 1 : 0) + ",";
    j += "\"turn\":" + String(gState.turnSignal) + ",";
    j += "\"trq\":" + String(gState.driverTorqueNm, 2) + ",";
    j += "\"brk\":" + String(gState.brakeApplied ? 1 : 0) + ",";
    j += "\"strobe\":" + String(gFeatures.driveAux.isStrobeActive() ? 1 : 0) + ",";

    // Battery & cabin heating feedback
    j += "\"bValid\":" + String(gState.battTempValid ? 1 : 0) + ",";
    j += "\"bTemp\":" + String(gState.battTempAvgC, 1) + ",";
    j += "\"bMin\":" + String(gState.battTempMinC, 1) + ",";
    j += "\"bMax\":" + String(gState.battTempMaxC, 1) + ",";
    j += "\"bHeat\":" + String(gConfig.cfg.battPreheat ? 1 : 0) + ",";
    j += "\"wDuty\":" + String(gState.wheelDutyPct) + ",";
    j += "\"wOn\":" + String(gState.wheelHeaterOn ? 1 : 0) + ",";
    j += "\"wAct\":" + String(gState.actualWheelLvl) + ",";
    j += "\"wStk\":" + String(gState.stockWheelLvl) + ",";
    j += "\"sAct\":[";
    for (int i = 0; i < 5; ++i) {
      if (i) j += ',';
      j += String(gState.actualSeatLvl[i]);
    }
    j += "],";
    j += "\"effPedal\":" + String(gFeatures.driveAux.effectivePedalTarget()) + ",";
    j += "\"stkPedal\":" + String(gState.stockPedalMap) + ",";

    // Thermal loop & compute unit chip temperatures
    j += "\"thm\":{";
    j += "\"mcuOk\":" + String(gState.mcuTempValid ? 1 : 0) + ",";
    j += "\"mcuCpu\":" + String(gState.mcuCpuTempC) + ",";
    j += "\"mcuPcb\":" + String(gState.mcuPcbTempC) + ",";
    j += "\"apOk\":" + String(gState.apTempValid ? 1 : 0) + ",";
    j += "\"apSoc\":" + String(gState.apSocTempC) + ",";
    j += "\"coolOk\":" + String(gState.coolantValid ? 1 : 0) + ",";
    j += "\"batIn\":" + String(gState.batInletTempC, 1) + ",";
    j += "\"ptIn\":" + String(gState.ptInletTempC, 1) + ",";
    j += "\"amb\":" + String(gState.ambientTempC, 1) + ",";
    j += "\"batFlw\":" + String(gState.batFlowLpm, 1) + ",";
    j += "\"ptFlw\":" + String(gState.ptFlowLpm, 1) + ",";
    j += "\"cabOk\":" + String(gState.cabinTempValid ? 1 : 0) + ",";
    j += "\"cabT\":" + String(gState.cabinTempC, 1) + ",";
    j += "\"evapT\":" + String(gState.evapTempC, 1) + ",";
    j += "\"rpm\":" + String(gState.blowerRpm) + ",";
    j += "\"evapW\":" + String(gState.evapWatts) + ",";
    j += "\"oilOk\":" + String(gState.rearOilValid ? 1 : 0) + ",";
    j += "\"oilT\":" + String(gState.rearOilTempC) + ",";
    j += "\"oilFlw\":" + String(gState.rearOilFlowLpm, 1) + ",";
    j += "\"pcsOk\":" + String(gState.pcsTempValid ? 1 : 0) + ",";
    j += "\"pcsT\":" + String(gState.pcsDcdcTempC, 1) + ",";
    j += "\"chgT\":" + String(gState.pcsChgTempC, 1) + ",";
    j += "\"invFOk\":" + String(gState.invFrontValid ? 1 : 0) + ",";
    j += "\"invFT\":" + String(gState.invFrontTempC) + ",";
    j += "\"invROk\":" + String(gState.invRearValid ? 1 : 0) + ",";
    j += "\"invRT\":" + String(gState.invRearTempC) + ",";
    j += "\"vitOk\":" + String(gState.thVitalsValid ? 1 : 0) + ",";
    j += "\"pBat\":" + String(gState.pumpBatRpm) + ",";
    j += "\"pPt\":" + String(gState.pumpPtRpm) + ",";
    j += "\"fan\":" + String(gState.radFanRpm) + ",";
    j += "\"mdOk\":" + String(gState.thModeValid ? 1 : 0) + ",";
    j += "\"vMd\":" + String(gState.valveMode) + ",";
    j += "\"hpReq\":" + String(gState.hpReqMode);
    j += "},";

    // 3 CAN role statuses (BODY=0, CHASSIS=1, PARTY=2)
    j += "\"bus\":[";
    for (uint8_t r = 0; r < BUS_COUNT; ++r) {
      if (r) j += ',';
      BusRole role  = static_cast<BusRole>(r);
      uint8_t port  = roleToPhysPort(gConfig.cfg.profile, role);
      bool    fresh = gState.isRoleFresh(role, nowMs);
      uint32_t age  = (gState.bus[r].lastRealRxMs == 0) ? 99999UL : (nowMs - gState.bus[r].lastRealRxMs);
      j += '{';
      j += "\"name\":\"";
      j += roleName(role);
      j += "\",";
      j += "\"port\":" + String(port + 1) + ",";
      j += "\"txPin\":" + String(gConfig.cfg.canTx[port]) + ",";
      j += "\"rxPin\":" + String(gConfig.cfg.canRx[port]) + ",";
      j += "\"rx\":" + String(gState.bus[r].rxFrames) + ",";
      j += "\"tx\":" + String(gState.bus[r].txFrames) + ",";
      j += "\"blk\":" + String(gState.bus[r].silentBlocked) + ",";
      j += "\"fresh\":" + String(fresh ? 1 : 0) + ",";
      j += "\"age\":" + String(age) + ",";
      j += "\"off\":" + String(gState.bus[r].busOff ? 1 : 0) + ",";
      j += "\"ok\":" + String(gState.bus[r].driverInstalled ? 1 : 0);
      j += '}';
    }
    j += "],";

    // Active configuration
    const AppConfig& c = gConfig.cfg;
    j += "\"cfg\":{";
    j += "\"profile\":" + String(c.profile) + ",";
    j += "\"mdlOk\":" + String(c.modelConfirmed ? 1 : 0) + ",";
    j += "\"skin\":" + String(c.carSkin) + ",";
    j += "\"nag\":" + String(c.nagKiller ? 1 : 0) + ",";
    j += "\"blinker\":" + String(c.autoBlinker ? 1 : 0) + ",";
    j += "\"contAp\":" + String(c.continuousAp ? 1 : 0) + ",";
    j += "\"dmsOff\":" + String(c.dmsSuppress ? 1 : 0) + ",";
    j += "\"apTier\":" + String(c.apTierMode) + ",";
    j += "\"tlHwy\":" + String(c.tlsscHighwayBlock ? 1 : 0) + ",";
    j += "\"tlNoa\":" + String(c.tlsscNoaBlock ? 1 : 0) + ",";
    j += "\"hwy\":" + String(gState.isHighway ? 1 : 0) + ",";
    j += "\"noa\":" + String(gState.isNoaActive() ? 1 : 0) + ",";
    j += "\"fbRst\":" + String(c.fastBootRestore ? 1 : 0) + ",";
    j += "\"snapOk\":" + String(gConfig.hasValidSnapshot() ? 1 : 0) + ",";
    j += "\"fsdViz\":" + String(c.fsdViz ? 1 : 0) + ",";
    j += "\"vizPause\":" + String(c.fsdVizPauseOnAp ? 1 : 0) + ",";
    j += "\"sum85\":" + String(c.summon85m ? 1 : 0) + ",";
    j += "\"htOn\":" + String(c.heatOverride ? 1 : 0) + ",";
    j += "\"wHeat\":" + String(c.wheelHeat) + ",";
    j += "\"sHeat\":[";
    for (int i = 0; i < 5; ++i) {
      if (i) j += ',';
      j += String(c.seatHeat[i]);
    }
    j += "],";
    j += "\"htUnlock\":" + String(c.heatConfigUnlock ? 1 : 0) + ",";
    j += "\"bPre\":" + String(c.battPreheat ? 1 : 0) + ",";
    j += "\"bTgt\":" + String(c.battTargetC) + ",";
    j += "\"pedal\":" + String(c.pedalMode) + ",";
    j += "\"apChill\":" + String(c.apAutoChill ? 1 : 0) + ",";
    j += "\"brkMode\":" + String(c.brakeStrobeMode) + ",";
    j += "\"txPins\":[" + String(c.canTx[0]) + "," + String(c.canTx[1]) + "," + String(c.canTx[2]) + "],";
    j += "\"rxPins\":[" + String(c.canRx[0]) + "," + String(c.canRx[1]) + "," + String(c.canRx[2]) + "],";
    j += "\"wfHide\":" + String(c.wifiHidden ? 1 : 0) + ",";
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

  void handleSet() {
    AppConfig& c    = gConfig.cfg;
    bool pushAp     = false;
    bool pushHeat   = false;
    bool saveNeeded = false;

    auto has = [this](const char* k) { return _srv.hasArg(k); };
    auto val = [this](const char* k) { return _srv.arg(k).toInt(); };

    if (has("nag"))      { c.nagKiller       = (val("nag") != 0);      saveNeeded = true; }
    if (has("blinker"))  { c.autoBlinker     = (val("blinker") != 0);  saveNeeded = true; }
    if (has("contAp"))   { c.continuousAp    = (val("contAp") != 0);   saveNeeded = true; }
    if (has("dmsOff"))   { c.dmsSuppress     = (val("dmsOff") != 0);   saveNeeded = true; pushAp = true; }
    if (has("apTier"))   {
      c.apTierMode = constrain(val("apTier"), 0, 3);
      if (c.apTierMode < 2) c.summon85m = false;
      saveNeeded = true;
      pushAp = true;
    }
    if (has("tlHwy"))    { c.tlsscHighwayBlock = (val("tlHwy") != 0); saveNeeded = true; pushAp = true; }
    if (has("tlNoa"))    { c.tlsscNoaBlock     = (val("tlNoa") != 0); saveNeeded = true; pushAp = true; }
    if (has("fbRst"))    { c.fastBootRestore = (val("fbRst") != 0);    saveNeeded = true; }
    if (has("fsdViz"))   { c.fsdViz          = (val("fsdViz") != 0);   saveNeeded = true; pushAp = true; }
    if (has("vizPause")) { c.fsdVizPauseOnAp = (val("vizPause") != 0); saveNeeded = true; pushAp = true; }
    if (has("sum85"))    {
      bool req = (val("sum85") != 0);
      c.summon85m = (req && c.apTierMode >= 2);
      saveNeeded = true;
      pushAp = true;
    }

    if (has("htOn"))     { c.heatOverride = (val("htOn") != 0); saveNeeded = true; pushHeat = true; }
    if (has("wHeat"))    { c.wheelHeat = constrain(val("wHeat"), -1, 3); saveNeeded = true; pushHeat = true; }
    for (int i = 0; i < 5; ++i) {
      char key[4];
      snprintf(key, sizeof(key), "s%d", i);
      if (has(key)) {
        c.seatHeat[i] = constrain(val(key), -1, 3);
        saveNeeded    = true;
        pushHeat      = true;
      }
    }
    if (has("htUnlock")) { c.heatConfigUnlock = (val("htUnlock") != 0); saveNeeded = true; pushHeat = true; }

    if (has("preset")) {
      String p = _srv.arg("preset");
      if (p == "all_stock") {
        c.heatOverride    = false;
        c.wheelHeat       = -1;
        for (int i = 0; i < 5; ++i) c.seatHeat[i] = -1;
        c.battPreheat     = false;
        c.pedalMode       = -1;
        c.apAutoChill     = false;
        c.brakeStrobeMode = 0;
        saveNeeded        = true;
        pushHeat          = true;
      }
    }

    if (has("bPre")) {
      c.battPreheat = (val("bPre") != 0);
      pushHeat      = true;
    }
    if (has("bTgt")) {
      c.battTargetC = constrain(val("bTgt"), 25, 45);
      saveNeeded    = true;
    }
    if (has("pedal")) {
      c.pedalMode = constrain(val("pedal"), -1, 2);
      saveNeeded  = true;
    }
    if (has("apChill")) {
      c.apAutoChill = (val("apChill") != 0);
      saveNeeded    = true;
    }
    if (has("brkMode")) {
      c.brakeStrobeMode = constrain(val("brkMode"), 0, 2);
      saveNeeded        = true;
    }

    if (saveNeeded) gConfig.save();
    if (pushAp)     gFeatures.apUnlock.pushImmediate();
    if (pushHeat)   gFeatures.cabinHeat.pushImmediate();

    _srv.send(200, "application/json; charset=utf-8", "{\"ok\":true}");
  }

  void handleServiceMode() {
    String err;
    if (gFeatures.driveAux.triggerServiceMode(err)) {
      _srv.send(200, "application/json; charset=utf-8", "{\"ok\":true,\"msg\":\"已发送服务模式请求，请查看车机屏幕提示\"}");
    } else {
      String resp = "{\"ok\":false,\"msg\":";
      appendEscapedJson(resp, err.c_str());
      resp += '}';
      _srv.send(200, "application/json; charset=utf-8", resp);
    }
  }

  void handleSystem() {
    AppConfig& c    = gConfig.cfg;
    bool needReboot = false;

    if (_srv.hasArg("action")) {
      String act = _srv.arg("action");
      if (act == "reset") {
        gConfig.factoryReset();
        _srv.send(200, "application/json; charset=utf-8", "{\"ok\":true,\"reboot\":true}");
        scheduleReboot(500);
        return;
      }
      if (act == "reboot") {
        _srv.send(200, "application/json; charset=utf-8", "{\"ok\":true,\"reboot\":true}");
        scheduleReboot(400);
        return;
      }
      if (act == "save_snap") {
        gConfig.saveSnapshotIfChanged(gState.exportSnapshot());
        _srv.send(200, "application/json; charset=utf-8", "{\"ok\":true,\"reboot\":false}");
        return;
      }
    }

    if (_srv.hasArg("profile")) {
      c.profile        = constrain(_srv.arg("profile").toInt(), 0, PROFILE_COUNT - 1);
      c.modelConfirmed = true;
    }
    if (_srv.hasArg("skin")) {
      c.carSkin = constrain(_srv.arg("skin").toInt(), 0, 3);
    }

    for (int i = 0; i < 3; ++i) {
      char ktx[5], krx[5];
      snprintf(ktx, sizeof(ktx), "tx%d", i);
      snprintf(krx, sizeof(krx), "rx%d", i);
      if (_srv.hasArg(ktx)) {
        int8_t p = constrain(_srv.arg(ktx).toInt(), 0, 54);
        if (p != c.canTx[i]) { c.canTx[i] = p; needReboot = true; }
      }
      if (_srv.hasArg(krx)) {
        int8_t p = constrain(_srv.arg(krx).toInt(), 0, 54);
        if (p != c.canRx[i]) { c.canRx[i] = p; needReboot = true; }
      }
    }

    if (_srv.hasArg("ssid")) {
      String s = _srv.arg("ssid");
      s.trim();
      if (s.length() >= 1 && s.length() <= 32 && s != c.wifiSsid) {
        strlcpy(c.wifiSsid, s.c_str(), sizeof(c.wifiSsid));
        needReboot = true;
      }
    }
    if (_srv.hasArg("pass")) {
      String p = _srv.arg("pass");
      if (p.length() >= 8 && p.length() <= 32 && p != c.wifiPass) {
        strlcpy(c.wifiPass, p.c_str(), sizeof(c.wifiPass));
        needReboot = true;
      }
    }
    if (_srv.hasArg("wfHide")) {
      bool hid = (_srv.arg("wfHide").toInt() != 0);
      if (hid != c.wifiHidden) {
        c.wifiHidden = hid;
        needReboot   = true;
      }
    }

    gConfig.save();
    String resp = String("{\"ok\":true,\"reboot\":") + (needReboot ? "true" : "false") + "}";
    _srv.send(200, "application/json; charset=utf-8", resp);
    if (needReboot) scheduleReboot(600);
  }

  void handleOtaChunk() {
    HTTPUpload& up = _srv.upload();
    if (up.status == UPLOAD_FILE_START) {
      _otaOk  = false;
      _otaErr = "";
      if (!Update.begin(UPDATE_SIZE_UNKNOWN)) {
        _otaErr = Update.errorString();
      }
    } else if (up.status == UPLOAD_FILE_WRITE) {
      if (_otaErr.length() == 0) {
        if (Update.write(up.buf, up.currentSize) != up.currentSize) {
          _otaErr = Update.errorString();
        }
      }
    } else if (up.status == UPLOAD_FILE_END) {
      if (_otaErr.length() == 0) {
        if (Update.end(true)) {
          _otaOk = true;
        } else {
          _otaErr = Update.errorString();
        }
      }
    }
  }

  void handleOtaDone() {
    if (_otaOk) {
      bool resetAll = (_srv.hasArg("wipe") && _srv.arg("wipe") == "1");
      if (resetAll) {
        gConfig.factoryReset();
      } else {
        // Default OTA behavior: clear cached CAN snapshot/runtime artifacts, preserve Wi-Fi & user settings
        gConfig.clearSnapshot();
      }
      _srv.send(200, "application/json; charset=utf-8",
                resetAll ? "{\"ok\":true,\"msg\":\"升级成功并已恢复默认设置，正在重启...\"}"
                         : "{\"ok\":true,\"msg\":\"升级成功（已清理报文镜像并保留网络配置），正在重启...\"}");
      scheduleReboot(700);
    } else {
      String resp = "{\"ok\":false,\"msg\":";
      appendEscapedJson(resp, _otaErr.length() ? _otaErr.c_str() : "OTA 写入失败");
      resp += '}';
      _srv.send(200, "application/json; charset=utf-8", resp);
    }
  }

  void scheduleReboot(uint32_t delayMs) {
    _pendingReboot = true;
    _rebootAtMs    = millis() + delayMs;
  }
};

extern AppWebServer gWeb;
