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
    c.battTargetC=n;
    return nullptr;
  }
  const bool seat = strlen(key)==2 && key[0]=='s' && key[1]>='0' && key[1]<='4';
  if (seat || !strcmp(key,"wHeat")) {
    if (!c.heatOverride) return "请先开启自定义加热";
    if (!parseNumber(value,-1,3,n)) return bad;
    if (seat) c.seatHeat[key[1]-'0']=n;
    else c.wheelHeat=n;
    return nullptr;
  }
  if (!strcmp(key,"pedal") || !strcmp(key,"brkMode") || !strcmp(key,"apChill") ||
      !strcmp(key,"nag") || !strcmp(key,"blinker") || !strcmp(key,"contAp") ||
      !strcmp(key,"lane") || !strcmp(key,"eap22") || !strcmp(key,"tlssc") ||
      !strcmp(key,"tlHwy") || !strcmp(key,"tlNoa") || !strcmp(key,"dmsOff") ||
      !strcmp(key,"fsdViz") || !strcmp(key,"vizPause") || !strcmp(key,"sum85") ||
      !strcmp(key,"fbRst")) {
    if (!c.driveEnabled()) return "请先开启辅助增强";
    if (!strcmp(key,"pedal")) {
      if (!parseNumber(value,-1,2,n)) return bad;
      c.pedalMode=n;
    } else if (!strcmp(key,"brkMode")) {
      if (!parseNumber(value,0,2,n)) return bad;
      c.brakeStrobeMode=n;
    } else {
      if (!parseNumber(value,0,1,n)) return bad;
      if (!strcmp(key,"apChill")) c.apAutoChill=n;
      else if (!strcmp(key,"nag")) c.nagKiller=n;
      else if (!strcmp(key,"blinker")) c.autoBlinker=n;
      else if (!strcmp(key,"contAp")) c.continuousAp=n;
      else if (!strcmp(key,"lane")) { c.autoBlinker=n; c.continuousAp=n; }
      else if (!strcmp(key,"eap22")) c.apTierMode = n ? (c.apTierMode | 2U) : (c.apTierMode & ~2U);
      else if (!strcmp(key,"tlssc")) c.apTierMode = n ? (c.apTierMode | 1U) : (c.apTierMode & ~1U);
      else if (!strcmp(key,"tlHwy")) {
        if (n && !(c.apTierMode & 1U)) return "请先开启红绿灯识别";
        c.tlsscHighwayBlock=n;
      } else if (!strcmp(key,"tlNoa")) {
        if (n && !(c.apTierMode & 1U)) return "请先开启红绿灯识别";
        c.tlsscNoaBlock=n;
      } else if (!strcmp(key,"dmsOff")) c.dmsSuppress=n;
      else if (!strcmp(key,"fsdViz")) c.fsdViz=n;
      else if (!strcmp(key,"vizPause")) {
        if (n && !c.fsdViz) return "请先开启扩展道路感知渲染";
        c.fsdVizPauseOnAp=n;
      } else if (!strcmp(key,"sum85")) c.summon85m=n;
      else if (!strcmp(key,"fbRst")) c.fastBootRestore=n;
    }
    return nullptr;
  }
  if (!parseNumber(value,0,1,n)) return bad;
  if (!strcmp(key,"assist")) c.assist=n;
  else if (!strcmp(key,"htOn")) {
    if (!n) c.stopCabinHeat();
    else c.heatOverride=true;
  } else if (!strcmp(key,"bPre")) c.battPreheat=n;
  else return bad;
  return nullptr;
}
