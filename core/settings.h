#pragma once
#include "config_store.h"

// A single UI operation per request prevents ordering ambiguities such as
// turning assistance off and enabling one of its children in the same request.
inline bool parseNumber(const char* text, int low, int high, int& out) {
  if (!text || !text[0]) return false;
  const bool negative = *text == '-';
  if (negative) ++text;
  if (!*text || (text[0]=='0' && (negative || text[1]))) return false;
  int n = 0;
  for (; *text; ++text) {
    if (*text<'0' || *text>'9' || n>99) return false;
    n = n*10 + (*text - '0');
  }
  out = negative ? -n : n;
  return out >= low && out <= high;
}

inline const char* applySetting(AppConfig& c, const char* key, const char* value) {
  const char* bad = "不支持的设置或数值，请刷新页面";
  int n;
  if (!c.modelConfirmed) return "请先确认车型";

  if (!strcmp(key,"bTgt")) {
    if (!parseNumber(value,25,45,n)) return bad;
    c.battTargetC = n;
    return nullptr;
  }

  const bool seat = strlen(key)==2 && key[0]=='s' && key[1]>='0' && key[1]<='4';
  if (seat || !strcmp(key,"wHeat")) {
    if (!c.heatOverride) return "请先开启自定义加热";
    if (!parseNumber(value,-1,3,n)) return bad;
    if (seat) c.seatHeat[key[1]-'0'] = n;
    else c.wheelHeat = n;
    return nullptr;
  }

  // Daily driving features (NO 2+2 required, zero reboot risk)
  if (!strcmp(key,"pedal")) {
    if (!parseNumber(value,-1,2,n)) return bad;
    c.pedalMode = n;
    return nullptr;
  }
  if (!strcmp(key,"brkMode")) {
    if (!parseNumber(value,0,2,n)) return bad;
    c.brakeStrobeMode = n;
    return nullptr;
  }
  if (!strcmp(key,"fbRst")) {
    if (!c.driveEnabled()) return "请先开启「辅助增强 (2+2)」";
    if (!parseNumber(value,0,3,n)) return bad;
    c.fastBootRestore = n;
    return nullptr;
  }

  if (!parseNumber(value,0,1,n)) return bad;

  if (!strcmp(key,"nag"))          { c.nagKiller = n; return nullptr; }
  if (!strcmp(key,"autoLc"))       { c.apTierMode = n ? (c.apTierMode | 4U) : (c.apTierMode & ~4U); return nullptr; }
  if (!strcmp(key,"contAp"))       { c.continuousAp = n; return nullptr; }
  if (!strcmp(key,"dmsOff"))       { c.dmsSuppress = n; return nullptr; }
  if (!strcmp(key,"tlssc"))        { c.apTierMode = n ? (c.apTierMode | 1U) : (c.apTierMode & ~1U); return nullptr; }
  if (!strcmp(key,"hlStrobe"))     { c.apTierMode = n ? (c.apTierMode | 16U) : (c.apTierMode & ~16U); return nullptr; }
  if (!strcmp(key,"apChill"))      { c.apAutoChill = n; return nullptr; }
  if (!strcmp(key,"assist"))       { c.assist = n; return nullptr; }
  if (!strcmp(key,"htOn"))         { if (!n) c.stopCabinHeat(); else c.heatOverride = true; return nullptr; }
  if (!strcmp(key,"bPre"))         { c.battPreheat = n; return nullptr; }
  if (!strcmp(key,"wfDriveOff"))   { c.wifiAutoOffDrive = n ? (c.wifiAutoOffDrive | 0x01U) : (c.wifiAutoOffDrive & ~0x01U); return nullptr; }
  if (!strcmp(key,"wfIdleOff"))    { c.wifiAutoOffDrive = n ? (c.wifiAutoOffDrive | 0x02U) : (c.wifiAutoOffDrive & ~0x02U); return nullptr; }
  if (!strcmp(key,"busAutoMap"))   { c.busAutoMap = n; return nullptr; }

  // 2+2 EAP-dependent features (require assist == 1)
  if (!strcmp(key,"burst331") || !strcmp(key,"blinker") || !strcmp(key,"fsdViz") ||
      !strcmp(key,"vizPause")) {
    if (!c.driveEnabled()) return "请先开启「辅助增强 (2+2)」";
    if (!strcmp(key,"burst331"))     c.apTierMode = n ? (c.apTierMode | 8U) : (c.apTierMode & ~8U);
    else if (!strcmp(key,"blinker")) c.autoBlinker = n;
    else if (!strcmp(key,"fsdViz"))  c.fsdViz = n;
    else if (!strcmp(key,"vizPause")) {
      if (n && !c.fsdViz) return "请先开启扩展道路感知渲染";
      c.fsdVizPauseOnAp = n;
    }
    return nullptr;
  }

  return bad;
}
