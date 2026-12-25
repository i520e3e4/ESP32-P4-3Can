// Host-only signal replay. No bus driver or physical CAN connection.
#include "core/vehicle_state.h"
#ifdef P4_REFERENCE_CHECK
#include <runtime_gate_pure.h>
#endif
#include <array>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <memory>

#ifdef NDEBUG
#error "Signal tests require assertions enabled"
#endif

ConfigStore gConfig;
VehicleState gState;

using Sample = std::array<uint8_t, 8>;

static void reset(uint8_t profile = PROFILE_LEGACY_3Y) {
  now_ms = 10000;
  gConfig.cfg.setDefaults();
  gConfig.cfg.profile = profile;
  gState = {};
}

static void receive(BusRole bus, uint16_t id, Sample data = {}, uint8_t dlc = 8) {
  gState.onStockFrame(bus, id, data.data(), dlc, now_ms);
}

static void step(uint32_t delta) {
  now_ms += delta;
  gState.expire(now_ms);
}

static void testParkAndSpeed() {
  reset();
  assert(!gState.isPark() && !gState.speedValid && !gState.gearValid);
  now_ms = UINT32_MAX - 100;
  const Sample parked = {0, 0, 0x20};
  const Sample stopped = {0, 0x40, 0x1f};
  receive(BUS_BODY, 0x118, parked);
  assert(!gState.gearValid);
  receive(BUS_CHASSIS, 0x118, parked);
  receive(BUS_CHASSIS, 0x257, stopped);
  assert(gState.gearValid && !gState.speedValid && !gState.isPark());
  receive(BUS_PARTY, 0x257, stopped);
  assert(gState.isPark());
  step(500); // Cross the 32-bit clock rollover.
  assert(gState.isPark());
  ++now_ms;
  assert(!gState.isPark()); // A query must be safe even before expire().
  step(0);
  assert(!gState.gearValid && !gState.speedValid);
  receive(BUS_CHASSIS, 0x118, parked);
  receive(BUS_PARTY, 0x257, {0, 0x80, 0x3e});
  assert(gState.speedValid && std::abs(gState.speedKph - 40) < 0.001f && !gState.isPark());
  receive(BUS_PARTY, 0x257, {0, 0x30, 0x1f});
  assert(gState.speedKph < 0 && !gState.isPark());
  receive(BUS_PARTY, 0x257, {0, 0xf0, 0xff});
  assert(!gState.speedValid && !gState.isPark());
  receive(BUS_PARTY, 0x257, stopped);
  receive(BUS_CHASSIS, 0x118, {0, 0, 0xe0});
  assert(!gState.gearValid && !gState.isPark());
  receive(BUS_CHASSIS, 0x118, {0, 0, 0x80});
  assert(gState.gear == 4 && !gState.isPark());
}

static void testDriverStatus() {
  const Sample proposal = {0, 0, 0, 0x30, 0, 0, 0, 2};
  for (unsigned profile = 0; profile < PROFILE_COUNT; ++profile) {
    reset(profile);
    const bool yl = profile == PROFILE_MODEL_YL;
    const BusRole das = yl ? BUS_PARTY : BUS_CHASSIS;
    const BusRole other = yl ? BUS_CHASSIS : BUS_PARTY;
    receive(other, 0x399, {5});
    assert(!gState.apValid && !gState.isApActive());
    receive(das, 0x399, {3, 0, 0, 0, 0, 12});
    receive(BUS_BODY, 0x399, {0});
    receive(das, 0x24a, proposal);
    assert(gState.isBasicApActive() && gState.isApActive() && gState.handsOnState == 3);
    assert(!gState.isNoaActive() && !gState.laneProposal());
    receive(das, 0x399, {5});
    receive(other, 0x24a, proposal);
    assert(gState.isNoaActive() && !gState.isBasicApActive() && !gState.laneProposal());
    receive(das, 0x24a, proposal);
    receive(BUS_BODY, 0x24a, {}, 4);
    assert(gState.laneProposal() && gState.behaviorType == 2);
    for (int i = 0; i < 2; ++i) {
      step(1000);
      receive(das, 0x399, {5});
    }
    step(1);
    assert(gState.isNoaActive() && !gState.laneProposal());
    receive(das, 0x24a, proposal);
    assert(gState.laneProposal());
    now_ms += 1001;
    assert(!gState.isApActive() && !gState.laneProposal());
    receive(das, 0x399, {5});
    assert(gState.isNoaActive() && !gState.laneProposal());
    receive(das, 0x399, {15});
    assert(!gState.apValid);
    receive(das, 0x399, {5}, 1);
    assert(!gState.apValid);
    receive(das, 0x118, {0, 0, 0x20});
    assert(gState.gearValid && gState.gear == 1);
  }
}

static void testBrakesAndTurns() {
  for (bool reverse : {false, true}) {
    reset();
    if (reverse) receive(BUS_CHASSIS, 0x39d, {0, 0, 1}, 3);
    receive(BUS_CHASSIS, 0x145, {0, 0, 0, 64});
    if (!reverse) receive(BUS_CHASSIS, 0x39d, {0, 0, 1}, 3);
    receive(BUS_CHASSIS, 0x118);
    assert(gState.brakeApplied && !gState.brakeValid);
    receive(BUS_CHASSIS, 0x39d, {0, 0, 2}, 3);
    assert(gState.brakeApplied && gState.brakeValid);
    step(251);
    assert(!gState.brakeValid && !gState.brakeApplied);
  }
  receive(BUS_BODY, 0x3f5, {1});
  assert(!gState.turnValid);
  receive(BUS_CHASSIS, 0x3f5, {1});
  receive(BUS_BODY, 0x249, {0, 0, 1}, 4);
  assert(gState.turnValid && gState.turnSignal == 1 && gState.manualStalkTurn);
  step(351);
  assert(!gState.turnValid && !gState.turnSignal && !gState.manualStalkTurn);
}

static void testTemperatures() {
  reset();
  Sample estimate{};
  for (unsigned t : {10u, 40u}) {
    assert(CanCodec::setBitsLE(estimate.data(), estimate.size(), 32, 10, (t + 39) * 5));
    assert(CanCodec::setBitsLE(estimate.data(), estimate.size(), 43, 11, (t + 41) * 10));
    receive(BUS_BODY, 0x312, estimate);
    assert(gState.battTempValid && !gState.battAvgMeasured);
    assert(std::abs(gState.battTempAvgC - t) < 0.0001f);
  }
  receive(BUS_BODY, 0x332, {0, 0, 134, 128, 130}, 6);
  receive(BUS_BODY, 0x312, estimate);
  assert(gState.battAvgMeasured && gState.battTempAvgC == 25);
  step(5001);
  assert(!gState.battAvgMeasured && !gState.battTempValid);
  receive(BUS_BODY, 0x312, estimate);
  assert(gState.battTempValid && std::abs(gState.battTempAvgC - 40) < 0.0001f);
  receive(BUS_BODY, 0x332, {0, 0, 128, 134, 130}, 6);
  assert(!gState.battTempValid);

  receive(BUS_BODY, 0x499, {0, 0, 0, 115});
  assert(!gState.apTempValid);
  receive(BUS_CHASSIS, 0x499, {0, 0, 0, 115});
  assert(gState.apTempValid && gState.apSocTempC == 55);
  receive(BUS_CHASSIS, 0x499, {0, 0, 0, 118});
  assert(gState.apSocTempC == 58);
  receive(BUS_CHASSIS, 0x3fc, {190});
  receive(BUS_CHASSIS, 0x499, {0, 0, 0, 118});
  assert(gState.apSocTempC == 62 && gState.apTempSource == 0x3fc);
  receive(BUS_CHASSIS, 0x5e9, {171, 0, 190, 194, 200});
  receive(BUS_CHASSIS, 0x3fc, {190});
  assert(gState.apSocTempC == 72 && gState.apTempSource == 0x5e9);
  step(5001);
  assert(!gState.apTempValid);
  receive(BUS_CHASSIS, 0x499, {0, 0, 0, 118});
  assert(gState.apSocTempC == 58 && gState.apTempSource == 0x499);
}

static void testHeatAndSession() {
  reset();
  receive(BUS_CHASSIS, 0x082);
  receive(BUS_BODY, 0x347, {0, 0, 0, 0, 0, 0x80});
  assert(!gState.f347_tripPlan.valid && !gState.tripPlanId);
  receive(BUS_BODY, 0x347);
  assert(gState.tripPlanId == 0x347 && gState.f347_tripPlan.valid);
  receive(BUS_BODY, 0x2e5, {0, 0, 0, 0, 1});
  receive(BUS_BODY, 0x3a1, {1, 0, 0, 0, 0, 10});
  assert(gState.battHeatRequested && gState.battHeatRequestValid && !gState.battHeatValid);
  receive(BUS_BODY, 0x082);
  receive(BUS_BODY, 0x347);
  assert(gState.tripPlanId == 0x082 && gState.battHeatValid && gState.battHeatActive);
  step(3001);
  assert(!gState.battHeatValid && !gState.battHeatRequestValid && !gState.f347_tripPlan.valid);
  receive(BUS_BODY, 0x294);
  receive(BUS_BODY, 0x273);
  receive(BUS_BODY, 0x3b3);
  receive(BUS_CHASSIS, 0x399, {5});
  assert(gState.f294_wheel.valid && gState.f273_vehCtrl.valid && gState.f3B3_vehCtrl2.valid);
  auto& body = gState.bus[BUS_BODY];
  body.driverInstalled = body.busOff = true;
  const auto count = body.rxFrames;
  gState.invalidate();
  assert(body.rxFrames == count && body.busOff && body.driverInstalled && !body.lastRealRxMs);
  assert(!gState.f294_wheel.valid && !gState.f273_vehCtrl.valid && !gState.f3B3_vehCtrl2.valid);
  assert(!gState.apValid && !gState.tripPlanId && !gState.isRoleFresh(BUS_CHASSIS, now_ms));
  receive(BUS_BODY, 0x294);
  assert(!gState.f294_wheel.valid && body.rxFrames == count);
}

static void testBounds() {
  reset();
  using namespace CanCodec;
  uint8_t fixed[4] = {};
  assert(setBitsLE(fixed, 0, 32, 0x80000000u));
  assert(getSignedBitsLE(fixed, 0, 32) == INT32_MIN);
  assert(getBitsBE(fixed, 31, 8) == 0x80);
  assert(!setBitsLE(nullptr, 8, 0, 1, 1));
  assert(!setBitsBE(nullptr, 8, 0, 1, 1));
  for (unsigned n = 1; n <= 8; ++n) {
    // Allocate exactly the DLC so ASan catches accidental 8-byte reads.
    auto bytes = std::make_unique<uint8_t[]>(n);
    auto p = bytes.get();
    for (unsigned bus = 0; bus < BUS_COUNT; ++bus) {
      for (unsigned id = 0; id <= 0x7ff; ++id) {
        for (unsigned i = 0; i < n; ++i) p[i] = i * 7 + id;
        gState.onStockFrame(static_cast<BusRole>(bus), id, p, n, now_ms);
      }
    }
    for (unsigned w = 0; w <= 33; ++w) {
      for (unsigned start = 0; start < 80; ++start) {
        const uint32_t value = 0xabcdef11u;
        const auto masked = value & ((1ULL << w) - 1);
        memset(p, 0xcc, n);
        const bool le = w > 0 && w <= 32 && start + w <= n * 8;
        assert(setBitsLE(p, n, start, w, value) == le);
        if (le) assert(getBitsLE(p, n, start, w) == masked);
        else {
          assert(getSignedBitsLE(p, n, start, w) == 0);
          for (unsigned j = 0; j < n; ++j) assert(p[j] == 0xcc);
        }
        memset(p, 0xcc, n);
        const bool be = w > 0 && w <= 32 && (start ^ 7u) + w <= n * 8;
        assert(setBitsBE(p, n, start, w, value) == be);
        if (be) assert(getBitsBE(p, n, start, w) == masked);
        else {
          assert(getBitsBE(p, n, start, w) == 0);
          for (unsigned j = 0; j < n; ++j) assert(p[j] == 0xcc);
        }
      }
    }
  }
}

#ifdef P4_REFERENCE_CHECK
// Compare the two projects on identical synthetic inputs. This check is
// host-only. The firmware never depends on the reference tree.
static void compareReference() {
  for (unsigned profile=0; profile<PROFILE_COUNT; ++profile) {
    reset(profile);
    const BusRole das=profile==PROFILE_MODEL_YL ? BUS_PARTY : BUS_CHASSIS;
    for (uint8_t raw=0; raw<16; ++raw) {
      receive(das,0x399,{raw});
      assert(gState.isBasicApActive()==dasStateAutosteerPure(true,raw));
      assert(gState.isApActive()==dasStateApActivePure(true,raw));
      assert(gState.isNoaActive()==dasStateNoaPure(true,raw));
      step(1001);
      assert(!gState.apValid && !gState.isApActive() && !gState.isNoaActive() && !gState.isBasicApActive());
    }
    for (unsigned i=0;i<4096;++i) {
      const Sample data={0,uint8_t(i<<4),uint8_t(i>>4)};
      uint16_t raw=0;
      receive(BUS_PARTY,0x257,data);
      const bool valid=nagDecodePartySpeedRawPure(data.data(),data.size(),raw);
      assert(gState.speedValid==valid);
      if (valid) assert(std::abs(gState.speedKph-nagPartySpeedKphX100Pure(raw)*0.01f)<0.001f);
    }
  }
  puts("PASS  P4Can reference: 64 AP/ordinary autosteer/NOA classifications and 16,384 speed cases");
}
#endif

int main() {
#ifdef P4_REFERENCE_CHECK
  compareReference();
#endif
  testParkAndSpeed();
  testDriverStatus();
  testBrakesAndTurns();
  testTemperatures();
  testHeatAndSession();
  testBounds();
  std::puts("Signal replay passed: 4 profiles, 49,152 short-frame/ID/bus cases and bit-field boundaries.");
}
