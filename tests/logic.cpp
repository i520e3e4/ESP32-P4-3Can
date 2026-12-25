// Only the in-memory TWAI and Preferences stubs are linked by tests/run.py.
#include "core/settings.h"
#include "features/feature_hub.h"
#include <array>
#include <cassert>
#include <cstdio>
#ifdef NDEBUG
#error "Tests need active assertions."
#endif

ConfigStore gConfig;
VehicleState gState;
TwaiBusManager gCan;
FeatureHub gFeatures;
using Frame = std::array<uint8_t,8>;
static unsigned resets;
static auto& cfg=gConfig.cfg;

static void frameHook(BusRole role,uint32_t id,const uint8_t* data,uint8_t size,uint32_t ms) {
  gFeatures.onRxFrame(role,id,data,size,ms);
}
static void sessionEnd() {
  ++resets;
  gFeatures.cancelDriving();
  gFeatures.battPreheat.reset("session reset");
}
static void boot(int profile=0) {
  now_ms=100;
  maintenance=false;
  resets=0;
  for (auto& p:ports) p={};
  Preferences::failWrite=false;
  Preferences::db.clear();
  gConfig={}; gCan={}; gFeatures={}; gState={};
  assert(gConfig.begin());
  assert(!gCan.begin(frameHook,sessionEnd));
  assert(!gCan.canRequestHeat() && !cfg.modelConfirmed);
  assert(applySetting(cfg,"assist","1") && applySetting(cfg,"htOn","1"));
  cfg.modelConfirmed=1;
  cfg.profile=profile;
  assert(gCan.begin(frameHook,sessionEnd));
  for (int i=0;i<BUS_COUNT;++i) {
    assert(ports[i].mode==(physPortToRole(profile,i)==BUS_BODY ? TWAI_MODE_NORMAL : TWAI_MODE_LISTEN_ONLY));
  }
}
static void process(unsigned elapsed=0) {
  now_ms+=elapsed;
  gCan.checkBusHealth(now_ms);
  gCan.pollRx();
  gFeatures.tick(now_ms);
}
static Port& port(BusRole role) {return ports[roleToPhysPort(cfg.profile,role)];}
static void receive(BusRole role,uint32_t id,Frame d={},uint8_t dlc=8) {
  twai_message_t m{};
  m.identifier=id;
  m.data_length_code=dlc;
  memcpy(m.data,d.data(),8);
  port(role).rx.push_back(m);
  process();
}
static void noTx() {
  for (const auto& p:ports) assert(p.tx.empty());
}
static void set(const char* key,const char* value="1") {
  assert(!applySetting(cfg,key,value));
}

static void settings() {
  boot();
  for (const char* k:{"pedal","brkMode","apChill","wHeat","s3"})
    assert(applySetting(cfg,k,"1"));
  for (const char* s:{"00","+1","1a","-0","99999","","2"," 1"}) assert(applySetting(cfg,"assist",s));
  for (const char* s:{"46","24","30.5","-1","35 "}) assert(applySetting(cfg,"bTgt",s));
  set("assist");
  for (const char* k:{"pedal","brkMode","apChill"}) assert(applySetting(cfg,k,"3"));
  set("pedal","-1"); set("pedal","0"); set("apChill"); set("brkMode","2");
  set("assist","0");
  assert(!cfg.driveEnabled() && cfg.apAutoChill && cfg.brakeStrobeMode==2 && cfg.pedalMode==0);
  for (const char* k:{"tier","sum85","summon85m","apTier","dms","nag","blink","cont","viz","service","foo"})
    assert(applySetting(cfg,k,"1"));
  set("sum85","0");
  assert(gConfig.save(cfg) && gConfig.begin());
  assert(!cfg.driveEnabled() && cfg.apAutoChill && cfg.brakeStrobeMode==2 && cfg.pedalMode==0);
  set("assist");
  assert(cfg.driveEnabled() && cfg.apAutoChill && cfg.brakeStrobeMode==2 && cfg.pedalMode==0);
  for (int pin:{-1,14,16,18,20,25,28,29,30,34,35,49,50,51,52,54,55}) {
    auto copy=cfg;
    copy.canRx[2]=pin;
    assert(!gConfig.save(copy));
  }
  assert(gConfig.factoryReset() && Preferences::db.empty());
  assert(gConfig.begin() && cfg.initialPassword && !cfg.modelConfirmed && !cfg.driveEnabled());
  assert(strlen(cfg.wifiPass)==16 && strcmp(cfg.wifiPass,"12345678"));
  assert(gConfig.factoryReset());
  Preferences::db["pass"]={'1','2','3','4','5','6','7','8',0};
  assert(gConfig.begin() && !cfg.initialPassword && !strcmp(cfg.wifiPass,"12345678"));
  puts("PASS  input validation, persisted preferences, master, invalid pins and hotspot migration");
}

static void driving() {
  for (unsigned p=0;p<PROFILE_COUNT;++p) {
    boot(p);
    const BusRole das=p==PROFILE_MODEL_YL ? BUS_PARTY : BUS_CHASSIS;
    for (int enabled:{0,1}) {
      if (enabled) set("assist");
      for (unsigned r=0;r<BUS_COUNT;++r) {
        for (unsigned i=0;i<=0x7ff;++i) receive(BusRole(r),i,{5,0,0x80,0x30,0,8,0,2});
      }
      noTx();
    }
    receive(das,0x399,{3});
    assert(gState.isApActive() && !gState.isNoaActive());
    receive(BUS_BODY,0x399,{5});
    assert(gState.apState==3);
    receive(das,0x24a,{0,0,0,0x30,0,0,0,2});
    assert(!gState.laneProposal());
    set("assist","0");
    cfg.apAutoChill=1;
    cfg.brakeStrobeMode=2;
    cfg.pedalMode=0;
    cfg.summon85m=1; // A stale preference must not generate output.
    assert(gFeatures.driveAux.effectivePedalTarget()==-1);
    for (unsigned r=0;r<BUS_COUNT;++r) {
      for (unsigned i=0;i<=0x7ff;++i) receive(BusRole(r),i,{5,0,0x80,0x30,0,8,0,2});
    }
    process(1100);
    assert(!gState.apValid);
    process(3001);
    noTx();
  }
  puts("PASS  49,152 inputs (4 profiles x 2 master states x 3 buses x 2048 IDs, no child selected), zero writes");
  puts("PASS  24,576 inputs (master off with retained preferences), zero writes, no delayed replay");
  puts("PASS  ordinary AP vs NOA, wrong source and stale AP state");
}

// Non-interference test: changing a saved preference must not generate AP
// commands. Feed only stock state observations and unrelated traffic.
static void ordinaryAp() {
  unsigned cases=0;
  for (unsigned profile=0; profile<PROFILE_COUNT; ++profile) {
    const BusRole das=profile==PROFILE_MODEL_YL ? BUS_PARTY : BUS_CHASSIS;
    for (int master:{0,1}) for (int pedal:{-1,0,1,2}) for (int chill:{0,1})
      for (int brake:{0,1,2}) for (int oldRange:{0,1}) {
        boot(profile);
        cfg.assist=master;
        cfg.pedalMode=pedal;
        cfg.apAutoChill=chill;
        cfg.brakeStrobeMode=brake;
        cfg.summon85m=oldRange;
        receive(BUS_BODY,0x11);
        receive(das,0x399,{2});
        assert(gState.apValid && !gState.isApActive());
        assert(gFeatures.driveAux.effectivePedalTarget()==(master ? pedal : -1));
        receive(das,0x399,{3});
        assert(gState.isBasicApActive() && !gState.isNoaActive());
        assert(gFeatures.driveAux.effectivePedalTarget()==(master ? (chill ? 0 : pedal) : -1));
        receive(das,0x399,{5});
        assert(!gState.isBasicApActive() && gState.isNoaActive());
        receive(das,0x399,{3});
        receive(das,0x399,{2});
        assert(!gState.isApActive() && gFeatures.driveAux.effectivePedalTarget()==(master ? pedal : -1));
        process(1001);
        assert(!gState.apValid && !gState.isBasicApActive());
        process(3000);
        noTx();
        ++cases;
      }
  }
  assert(cases==384);
  puts("PASS  384 combinations of profile, master, drive options and stale range flag under AP-only observations, zero writes");
}

static void cabin() {
  boot(PROFILE_MODEL_YL);
  set("htOn"); set("wHeat","3"); set("s0","2");
  receive(BUS_CHASSIS,0x294);
  receive(BUS_PARTY,0x273);
  receive(BUS_BODY,0x273,{},7);
  noTx();
  auto& body=port(BUS_BODY);
  uint8_t outside[8]={0,12};
  assert(!gCan.requestHeat(0x294,outside));
  receive(BUS_BODY,0x294);
  assert(body.tx.size()==1 && body.tx[0].ss && body.tx[0].data[1]==12);
  auto count=gState.bus[BUS_BODY].rxFrames;
  body.rx.push_back(body.tx.back());
  process();
  assert(gState.bus[BUS_BODY].rxFrames==count);
  receive(BUS_BODY,0x273);
  assert(body.tx.size()==2 && body.tx.back().data[5]==8);
  set("s0","1");
  process(200);
  assert(body.tx.size()==2);
  receive(BUS_BODY,0x273);
  assert(body.tx.size()==3 && body.tx.back().data[5]==4);
  set("htOn","0");
  receive(BUS_BODY,0x294);
  assert(body.tx.size()==3 && cfg.wheelHeat==-1 && cfg.seatHeat[0]==-1);
  set("htOn"); set("s0");
  receive(BUS_PARTY,0x399,{5});
  assert(gState.isApActive());
  port(BUS_CHASSIS).state=TWAI_STATE_BUS_OFF;
  process(300);
  assert(resets && !cfg.heatOverride && cfg.seatHeat[0]==-1 && !gState.isApActive());
  assert(gState.bus[BUS_CHASSIS].busOff && !gCan.canRequestHeat());
  port(BUS_CHASSIS).state=TWAI_STATE_STOPPED;
  process(300); process(300);
  assert(!gState.bus[BUS_CHASSIS].busOff && !gState.apValid);
  receive(BUS_BODY,0x273);
  assert(body.tx.size()==3);
  set("htOn"); set("s0","2");
  maintenance=true;
  receive(BUS_BODY,0x273);
  maintenance=false;
  process(3001);
  receive(BUS_BODY,0x273);
  assert(body.tx.size()==3 && !cfg.heatOverride && cfg.seatHeat[0]==-1);
  assert(port(BUS_PARTY).tx.empty() && port(BUS_CHASSIS).tx.empty());
  puts("PASS  cabin freshness, single shot, echo filter, mode changes, maintenance, sleep and bus-off recovery");
}

static void thermal(unsigned trip=0x082) {
  receive(BUS_BODY,trip);
  receive(BUS_BODY,0x332,{0,0,124,118,120});
  receive(BUS_BODY,0x3b3);
}
static void warmup() {
  for (unsigned i=0;i<1002;++i) {
    receive(BUS_BODY,0x11);
    now_ms+=15;
  }
}
static void battery() {
  boot();
  auto& mod=gFeatures.battPreheat;
  assert(!mod.start(now_ms));
  thermal();
  assert(!mod.start(now_ms));
  warmup();
  assert(!mod.start(now_ms));
  receive(BUS_BODY,0x312);
  receive(BUS_BODY,0x082);
  receive(BUS_BODY,0x3b3);
  assert(!mod.start(now_ms));
  thermal();
  assert(mod.start(now_ms) && !cfg.assist);
  noTx();
  receive(BUS_BODY,0x3b3);
  auto& body=port(BUS_BODY);
  assert(body.tx.size()==1 && body.tx.back().data[2]==128);
  receive(BUS_BODY,0x332,{0,0,160,140,150});
  receive(BUS_BODY,0x3b3);
  assert(!cfg.battPreheat && body.tx.size()==1);
  thermal();
  assert(mod.start(now_ms));
  for (int i=0;i<30;++i) {process(1000);thermal();}
  assert(!cfg.battPreheat && strstr(mod.reason,"30 "));
  assert(mod.start(now_ms));
  for (int i=0;i<4;++i) {
    process(1000);
    receive(BUS_BODY,0x332,{0,0,124,118,120});
    receive(BUS_BODY,0x3b3);
  }
  assert(!cfg.battPreheat);
  thermal();
  assert(mod.start(now_ms));
  for (int i=0;i<6;++i) {
    process(1000);
    receive(BUS_BODY,0x082);
    receive(BUS_BODY,0x3b3);
  }
  assert(!cfg.battPreheat);
  thermal();
  assert(mod.start(now_ms));
  process(3001);
  thermal();
  assert(!cfg.battPreheat && !mod.start(now_ms));
  warmup(); thermal(0x347);
  assert(gState.tripPlanId==0x082);
  process(3001);
  warmup(); thermal(0x347);
  assert(mod.start(now_ms));
  for (int i=0;i<35;++i) {
    process(1000);
    receive(BUS_BODY,0x3a1,{1,0,0,0,0,10});
    thermal(0x347);
  }
  assert(cfg.battPreheat && !gState.battHeatValid && gState.battHeatRequested);
  thermal();
  assert(!cfg.battPreheat);
  assert(mod.start(now_ms));
  for (int i=0;i<1800;++i) {
    process(1000);
    receive(BUS_BODY,0x2e5,{0,0,0,0,10});
    thermal();
  }
  assert(!cfg.battPreheat && strstr(mod.reason,"30 "));
  puts("PASS  battery start gate, measured vs estimated, source change, target, stale data, 30 s and 30 min stops");
}
int main() {
  settings(); driving(); ordinaryAp(); cabin(); battery();
}
