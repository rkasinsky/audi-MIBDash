#include <initializer_list>
#include "crec_protocol.h"
#include "crec_fast.h"
#include "portal_password.h"
#include "portal_status.h"

#include <cassert>
#include <cstdio>
#include <cstring>

using namespace crec;

static void testAtReplyValidation() {
  assert(isAtOkReply("OK\r\n"));
  assert(isAtOkReply("ATE0\rOK\r\n"));
  assert(!isAtOkReply("?\r\n"));
  assert(!isAtOkReply("OK\r?\r\n"));
  assert(!isAtOkReply("ERROR\r\n"));
  assert(!isAtOkReply(""));

  assert(isAtzReply("\rELM327 v2.3\r\n"));
  assert(isAtzReply("vLinker MC-IOS\r\n"));
  assert(!isAtzReply("?\r\n"));
  assert(!isAtzReply(""));
  std::printf("testAtReplyValidation: OK\n");
}

static void testIsoTpHexParser() {
  uint8_t out[64];

  // Single-frame Mode 01 RPM (800 rpm = 0x0C80)
  size_t n = parseHexBytes("41 0C 0C 80\r\n", "410C", out, sizeof(out));
  assert(n == 4);
  int32_t rpm = 0;
  assert(decodeMode01Rpm("410C0C80", rpm) && rpm == 800);

  // Audit #21 P1: truncated single-frame line followed by another valid line MUST be rejected
  // (never concatenate independent lines into 410C1F410C0C80 -> 2000 rpm!)
  assert(!decodeMode01Rpm("410C1F\r410C0C80\r", rpm));

  // Prefix not at start of response MUST be rejected
  assert(!decodeMode01Rpm("AA410C0C80\r", rpm));

  // Odd hex nibble count MUST be rejected
  assert(!decodeMode01Rpm("410C0C8\r", rpm));

  // Overlong line (>127 chars) MUST be rejected rather than truncated
  char huge[200];
  std::memset(huge, '0', sizeof(huge) - 1);
  huge[0] = '4';
  huge[1] = '1';
  huge[2] = '0';
  huge[3] = 'C';
  huge[sizeof(huge) - 1] = '\0';
  assert(!decodeMode01Rpm(huge, rpm));

  // Calibrated CREC oil temp: 96.0 C -> (96 + 273.15) * 10 = 3691.5 -> 3692 = 0x0E6C
  float oilC = 0.0f;
  assert(decodeUdsOilTempC("62202F0E6C", oilC));
  assert(static_cast<int>(std::floor(oilC)) == 96);

  // Truncated multi-frame oil temp (declared 008 bytes, only 5 received) MUST be rejected
  assert(!decodeUdsOilTempC("008\r0:62202F0E6C\r", oilC));

  // Valid multi-frame 6-cylinder knock (019 = 25 bytes, cyl 3 = -3.38 deg = -338 = 0xFEAE)
  const char* knockRaw =
      "019\r"
      "0:62200A000020\r"
      "1:0B0000200CFEAE\r"
      "2:200D0000200E00\r"
      "3:00200F0000\r";
  int32_t knk = 0;
  assert(decodeUdsKnockWorstDeciDeg(knockRaw, knk));
  assert(knk == -34);

  // Out-of-order multi-frame sequence (0: then 2:) MUST be rejected
  const char* badSeq =
      "019\r"
      "0:62200A000020\r"
      "2:200D0000200E00\r";
  assert(!decodeUdsKnockWorstDeciDeg(badSeq, knk));

  // Audit #22 P2: odd-nibble ISO-TP fragments MUST be rejected before joining
  assert(!decodeMode01Rpm("004\r0:410C0\r1:C80\r", rpm));

  // Calibrated fuel rate 204C: 0x0065 = 101 -> 1.01 l/h (1:1 with OBDeleven)
  int32_t clph = 0;
  assert(decodeFuelClph("62204C0065", clph));
  assert(clph == 101);

  // Block 02 transmission fluid temperature: 0x84 - 40 = 92 C.
  int32_t gbx = 0;
  assert(decodeUdsTcuOilTempC("62210484", gbx) && gbx == 92);

  // Calibrated Sportdiff 2B03/2B04: 0x42 = 66 -> 26 C, 0x43 = 67 -> 27 C
  int32_t d1 = 0, d2 = 0;
  assert(decodeUdsSportdiffSensor("622B0342", "622B03", d1) && d1 == 26);
  assert(decodeUdsSportdiffSensor("622B0443", "622B04", d2) && d2 == 27);

  // Calibrated Air comp temp 2B84: 0x48 = 72 -> 22 C; acc pressure 2BAE: 0xB2 = 178 -> 14.24 bar -> 142
  int32_t airp = 0, airt = 0;
  assert(decodeUdsAirAccDeciBar("622BAEB2", airp) && airp == 142);
  assert(decodeUdsAirCompTempC("622B8448", airt) && airt == 22);

  // Voltage 0142: 14530 mV = 0x38C2 -> 1453 centivolts
  int32_t cv = 0;
  assert(decodeMode01VoltageCentiV("414238C2", cv) && cv == 1453);

  std::printf("testIsoTpHexParser: OK\n");
}

static void testBridgeTtlAndDisconnect() {
  MibBridge b;
  b.begin(WIRE_SID_BASE + 1000LL, TRIP_ID_BASE + 1, "1.3-esp32c3");

  char pkt[384];
  b.setSample(SIG_OIL, 96, 1000);
  b.setSample(SIG_RPM, 800, 1000);
  size_t len = b.buildCmd1(1000, pkt, sizeof(pkt));
  assert(len > 0);
  assert(std::strstr(pkt, "CMD1 sid=2000000001000 n=1 src=esp32c3 full=1 fw=1.3-esp32c3 menu=on") != nullptr);
  assert(std::strstr(pkt, " oil=96") != nullptr);
  assert(std::strstr(pkt, " rpm=800") != nullptr);

  // 2.5s later: keyframe emits @2500 without rejuvenating TTL
  len = b.buildCmd1(3500, pkt, sizeof(pkt));
  assert(len > 0);
  assert(std::strstr(pkt, "full=1") != nullptr);
  assert(std::strstr(pkt, " oil=96@2500") != nullptr);
  assert(std::strstr(pkt, " rpm=800@2500") != nullptr);

  // 3.5s after sample (at 4500ms): RPM (3s TTL) expires -> rpm=-, oil stays @3500
  len = b.buildCmd1(4500, pkt, sizeof(pkt));
  assert(len > 0);
  assert(std::strstr(pkt, " rpm=-") != nullptr);
  assert(std::strstr(pkt, " oil=96@3500") != nullptr);

  // Disconnect emits disc=1 and increments seq
  char disc[128];
  len = b.formatDisconnectPacket(disc, sizeof(disc));
  assert(len > 0);
  assert(std::strcmp(disc, "CMD1 sid=2000000001000 n=4 src=esp32c3 full=1 disc=1") == 0);

  // New session increments sid and resets seq
  b.startNewSession();
  b.setSample(SIG_RPM, 750, 9000);
  len = b.buildCmd1(9000, pkt, sizeof(pkt));
  assert(len > 0);
  assert(std::strstr(pkt, "CMD1 sid=2000000001001 n=1 src=esp32c3 full=1") != nullptr);
  assert(std::strstr(pkt, " rpm=750") != nullptr);

  std::printf("testBridgeTtlAndDisconnect: OK\n");
}

static void testTripDropoutsAndMissingFuel() {
  // Case 1: Speed dropout WITH intermediate expireStale (Audit #21 P2)
  {
    MibBridge b;
    b.begin(WIRE_SID_BASE + 2000LL, TRIP_ID_BASE + 5, "1.3-esp32c3");
    b.updateSpeed(90, 0);
    b.expireStale(6000);
    b.updateSpeed(90, 7000);
    char tp[256];
    // No distance/time should have been integrated across the 7s outage -> tripTime < 1s -> no TRIP1
    assert(b.buildTrip1(tp, sizeof(tp)) == 0);
  }

  // Case 2: Speed dropout WITHOUT intermediate expireStale (direct 0 -> 7000ms)
  {
    MibBridge b;
    b.begin(WIRE_SID_BASE + 2000LL, TRIP_ID_BASE + 6, "1.3-esp32c3");
    b.updateSpeed(90, 0);
    b.updateSpeed(90, 7000);
    char tp[256];
    assert(b.buildTrip1(tp, sizeof(tp)) == 0);
  }

  // Case 3: Valid speed without any fuel sample -> TRIP1 MUST omit `fuel=` (not emit fuel=0)
  {
    MibBridge b;
    b.begin(WIRE_SID_BASE + 2000LL, TRIP_ID_BASE + 7, "1.3-esp32c3");
    b.updateSpeed(36, 1000);
    b.updateSpeed(36, 2000);  // 10 m, 1 s
    char tp[256];
    size_t len = b.buildTrip1(tp, sizeof(tp));
    assert(len > 0);
    assert(std::strstr(tp, "TRIP1 id=300000007 src=esp32c3 sid=2000000002000 dist=10 time=1") != nullptr);
    assert(std::strstr(tp, "fuel=") == nullptr);
  }

  // Case 4: Valid speed + fuel + 6s BLE gap -> no phantom distance/fuel
  {
    MibBridge b;
    b.begin(WIRE_SID_BASE + 2000LL, TRIP_ID_BASE + 8, "1.3-esp32c3");
    b.updateSpeed(60, 1000);
    b.updateFuelRate(7.2f, 1000);
    b.updateSpeed(60, 2000);
    b.updateFuelRate(7.2f, 2000);

    b.startNewSession();
    b.updateSpeed(60, 8000);
    b.updateFuelRate(7.2f, 8000);

    char tp[256];
    size_t len = b.buildTrip1(tp, sizeof(tp));
    assert(len > 0);
    assert(std::strstr(tp, "TRIP1 id=300000008 src=esp32c3 sid=2000000002001 dist=17 time=1 fuel=2 vmax=60") != nullptr);
  }

  // Case 5 (Audit #22 P2): Late fuel appearing at t=60s after 1000m MUST NOT emit fuel=0 or fuel=2
  {
    MibBridge b;
    b.begin(WIRE_SID_BASE + 2000LL, TRIP_ID_BASE + 9, "1.3-esp32c3");
    for (uint32_t s = 0; s <= 60; ++s) {
      b.updateSpeed(60, s * 1000U);
    }
    b.updateFuelRate(6.0f, 60000U);
    char tp[256];
    size_t len = b.buildTrip1(tp, sizeof(tp));
    assert(len > 0);
    assert(std::strstr(tp, "dist=1000 time=60") != nullptr);
    assert(std::strstr(tp, "fuel=") == nullptr);

    b.updateSpeed(60, 61000U);
    b.updateFuelRate(6.0f, 61000U);
    len = b.buildTrip1(tp, sizeof(tp));
    assert(len > 0);
    assert(std::strstr(tp, "fuel=") == nullptr);
  }

  // Case 6 (Audit #22 P2): Fuel lost mid-trip (stops at t=10s in a 40s trip -> <50% covered) -> fuel= omitted
  {
    MibBridge b;
    b.begin(WIRE_SID_BASE + 2000LL, TRIP_ID_BASE + 10, "1.3-esp32c3");
    for (uint32_t s = 0; s <= 40; ++s) {
      b.updateSpeed(60, s * 1000U);
      if (s <= 10) b.updateFuelRate(6.0f, s * 1000U);
    }
    char tp[256];
    size_t len = b.buildTrip1(tp, sizeof(tp));
    assert(len > 0);
    assert(std::strstr(tp, "fuel=") == nullptr);
  }

  // Case 7: Valid 0.0 l/h coasting with full coverage -> fuel=0 MUST be emitted
  {
    MibBridge b;
    b.begin(WIRE_SID_BASE + 2000LL, TRIP_ID_BASE + 11, "1.3-esp32c3");
    for (uint32_t s = 0; s <= 10; ++s) {
      b.updateSpeed(60, s * 1000U);
      b.updateFuelRate(0.0f, s * 1000U);
    }
    char tp[256];
    size_t len = b.buildTrip1(tp, sizeof(tp));
    assert(len > 0);
    assert(std::strstr(tp, "fuel=0") != nullptr);
  }

  std::printf("testTripDropoutsAndMissingFuel: OK\n");
}

static void testPortalTimeoutUnderflowSafety() {
  // Audit #22 P1: nowMs captured 1 ms before portalStartedMs must NOT trigger timeout
  assert(!isElapsedAtLeast(10000U, 10001U, 300000U));
  assert(!isElapsedAtLeast(10000U, 10000U, 300000U));
  assert(!isElapsedAtLeast(309999U, 10000U, 300000U));
  assert(isElapsedAtLeast(310000U, 10000U, 300000U));
  // Wrap-around across uint32_t boundary
  assert(!isElapsedAtLeast(100U, 0xFFFFFF00U, 300000U));
  assert(isElapsedAtLeast(300000U, 0xFFFFFF00U, 300000U));
  // Hard deadline budget helper
  assert(remainingBudgetMs(1000U, 3400U, 450U, 1200U) == 1200U);
  assert(remainingBudgetMs(2500U, 3400U, 450U, 1200U) == 450U);
  assert(remainingBudgetMs(2950U, 3400U, 450U, 1200U) == 0U);
  assert(remainingBudgetMs(3500U, 3400U, 0U, 1200U) == 0U);
  std::printf("testPortalTimeoutUnderflowSafety: OK\n");
}

static void testEngineMode01Replies() {
  // 7DF historically returned two independent responses on this CREC.
  // Keep rejecting ambiguous packets, even if the temperatures match.
  int32_t value = 0;
  assert(!decodeMode01Coolant("41057D\r41057D", value));
  assert(!decodeMode01Coolant("410576\r410575", value));
  assert(!decodeMode01Rpm("410C124B\r410C1248", value));
  assert(!decodeMode01Speed("410D18\r410D19", value));
  assert(!decodeMode01VoltageCentiV("414238AF\r414238A4", value));
  // The same PIDs with only the engine reply, headers disabled.
  assert(decodeMode01Coolant("41057D", value) && value == 85);
  assert(decodeMode01Rpm("410C124B", value) && value == 1171);
  assert(decodeMode01Speed("410D18", value) && value == 24);
  assert(decodeMode01VoltageCentiV("414238AF", value) && value == 1451);
  std::printf("testEngineMode01Replies: OK\n");
}

static void testPortalLiveRpm() {
  PortalStatus status;
  char body[96];
  auto check = [&](bool ready, uint32_t gen, uint32_t now, const char* expected) {
    status.json(body, sizeof(body), ready, gen, now);
    assert(std::strcmp(body, expected) == 0);
  };
  status.transition("init");
  check(true, 1, 700, R"({"state":"init","rpm":null})");
  int32_t rpm = -1;
  assert(decodeMode01Rpm("41 0C 0C 80", rpm));
  status.record(1, rpm, 1000);
  check(true, 1, 1000, R"({"state":"connected","rpm":800})");
  check(true, 1, 3000, R"({"state":"connected","rpm":null})");
  check(false, 1, 1500, R"({"state":"lost","rpm":null})");
  check(true, 2, 1500, R"({"state":"lost","rpm":null})");
  assert(decodeMode01Rpm("410C0000", rpm));
  status.record(2, rpm, 0xfffffff0u);
  check(true, 2, 50, R"({"state":"connected","rpm":0})");
  status.record(2, -1, 100);
  check(true, 2, 101, R"({"state":"connected","rpm":null})");
  status.transition("scanning");
  check(false, 3, 102, R"({"state":"scanning","rpm":null})");
  std::printf("testPortalLiveRpm: OK\n");
}

static void testPortalPassword() {
  struct FakePrefs {
    int writes = 0;
    bool readError = false, writeError = false;
    unsigned char bytes[8] = {};
    bool isKey(const char* key) {
      assert(std::strcmp(key, "portal_key") == 0);
      return writes > 0;
    }
    size_t putBytes(const char* key, const void* p, size_t n) {
      assert(std::strcmp(key, "portal_key") == 0 && n == sizeof(bytes));
      if (writeError) return 0;
      std::memcpy(bytes, p, n);
      ++writes;
      return n;
    }
    size_t getBytes(const char* key, void* p, size_t n) {
      assert(isKey(key) && n == sizeof(bytes));
      if (readError) return 0;
      std::memcpy(p, bytes, n);
      return n;
    }
  } prefs;
  int calls = 0;
  auto fill = [&](void* p, size_t n) { std::memset(p, ++calls, n); };
  char first[22], next[22];
  assert(loadPortalPassword(prefs, fill, false, first));
  assert(std::strcmp(first, "crec-0101010101010101") == 0);
  assert(loadPortalPassword(prefs, fill, false, next));
  assert(std::strcmp(first, next) == 0 && calls == 1 && prefs.writes == 1);
  assert(loadPortalPassword(prefs, fill, true, next));
  assert(std::strcmp(first, next) != 0 && prefs.writes == 2);
  prefs.writeError = true;
  assert(!loadPortalPassword(prefs, fill, true, next) && !next[0]);
  assert(loadPortalPassword(prefs, fill, false, next) && prefs.writes == 2);
  prefs.readError = true;
  assert(!loadPortalPassword(prefs, fill, false, next) && !next[0]);
  std::printf("testPortalPassword: OK\n");
}

static void testTcuModuleTemperature() {
  int32_t v=0;
  assert(!std::strcmp(ATF_QUERY,"222104") && !std::strcmp(TCU_TEMP_QUERY,"220301"));
  assert(decodeUdsTcuOilTempC("6221047D",v) && v==85);
  assert(decodeUdsTcuModuleTempC("6203017D",v) && v==85);
  assert(decodeUdsTcuOilTempC("62 21 04 7F",v) && v==87);
  assert(decodeUdsTcuModuleTempC("62 03 01 81",v) && v==89);
  assert(decodeUdsTcuOilTempC("6221041E",v) && v==-10);
  assert(decodeUdsTcuModuleTempC("62030128",v) && v==0);
  assert(!decodeUdsTcuOilTempC("6203017D",v));
  assert(!decodeUdsTcuModuleTempC("6221047D",v));
  for (auto raw: {"621021005B","622104","6221047D00","620301","6203017D00","7F2231","NO DATA"}) {
    assert(!decodeUdsTcuOilTempC(raw,v));
    assert(!decodeUdsTcuModuleTempC(raw,v));
  }
  MibBridge b;
  char pkt[512];
  b.begin(WIRE_SID_BASE+1, TRIP_ID_BASE+1, "1.3.8-esp32c3");
  b.setSample(SIG_GBX,92,1000);
  b.setSample(SIG_TCU_TEMP,90,1000);
  assert(b.buildCmd1(1000,pkt,sizeof(pkt)) && std::strstr(pkt," gbx=92") && std::strstr(pkt," tcu=90"));
  b.invalidateTcuTemp();
  b.setSample(SIG_GBX,93,2100);
  assert(b.buildCmd1(2100,pkt,sizeof(pkt)) && std::strstr(pkt," tcu=-") && std::strstr(pkt," gbx=93"));
  b.setSample(SIG_TCU_TEMP,89,3000);
  assert(b.buildCmd1(3000,pkt,sizeof(pkt)) && std::strstr(pkt," tcu=89"));
  assert(b.buildCmd1(25001,pkt,sizeof(pkt)) && std::strstr(pkt," tcu=-"));
  assert(PROFILES[HIGHWAY].air < PROFILES[ENGINE].air);
  std::puts("testTcuModuleTemperature: OK");
}

static void testCylinderFrames() {
  MibBridge bridge;
  bridge.begin(WIRE_SID_BASE + 1, TRIP_ID_BASE + 1, "1.3.8-esp32c3","esp32c3-demo");
  const char* raw="62200A0000200B0026200CFEAE200DFFB5200E0000200F0071";
  assert(bridge.updateKnock(raw, 1000));
  char pkt[512];
  assert(bridge.buildCmd1(1000,pkt,sizeof(pkt)));
  assert(std::strstr(pkt," knk=-34") && std::strstr(pkt," k1=0 k2=-4 k3=-34 k4=-8 k5=0 k6=-11"));
  assert(!bridge.updateKnock("62200A0000200B0026200CFEAE200DFFB5200E0000200E0071",2000));
  assert(bridge.buildCmd1(3100,pkt,sizeof(pkt)) && std::strstr(pkt," k6=-11@2100"));
  assert(bridge.buildCmd1(5001,pkt,sizeof(pkt)) && std::strstr(pkt," knk=-") &&
         std::strstr(pkt," k1=- k2=- k3=- k4=- k5=- k6=-"));
  for(int i=0;i<SIG_COUNT;i++) bridge.setSample(static_cast<SignalIdx>(i),-3277,6000);
  assert(bridge.buildCmd1(8100,pkt,sizeof(pkt))<sizeof(pkt)-1 && std::strstr(pkt," tcu=-3277@2100"));
  assert(PROFILES[HIGHWAY].air < PROFILES[AIR].air && PROFILES[ENGINE].air < PROFILES[AIR].air);
  assert(PROFILES[AIR].knock < PROFILES[HIGHWAY].knock);
  std::puts("testCylinderFrames: OK");
}

static void testLambda() {
  int32_t v=0;
  assert(decodeLambdaMilli("413480008000",v) && v==1000);
  assert(decodeLambdaMilli("41 34 60 00 77 55",v) && v==750);
  assert(decodeLambdaMilli("4134FFFF8000",v) && v==2000);
  assert(!decodeLambdaMilli("413400008000",v));
  assert(!decodeLambdaMilli("41348000",v));
  assert(!decodeLambdaMilli("414480008000",v));
  assert(!decodeLambdaMilli("413480008000AB",v));
  assert(!decodeLambdaMilli("413480008000\r413460008000",v));
  MibBridge b;
  b.begin(WIRE_SID_BASE+1,TRIP_ID_BASE+1,"1.3.8-esp32c3");
  char pkt[384];
  b.setSample(SIG_LAMBDA,874,1000);
  assert(b.buildCmd1(1000,pkt,sizeof(pkt)) && std::strstr(pkt," lam=874"));
  assert(b.buildCmd1(3100,pkt,sizeof(pkt)) && std::strstr(pkt," lam=874@2100"));
  assert(b.buildCmd1(4001,pkt,sizeof(pkt)) && std::strstr(pkt," lam=-"));
  b.setSample(SIG_LAMBDA,985,5000);
  b.invalidateLambda();
  assert(b.buildCmd1(5001,pkt,sizeof(pkt)) && std::strstr(pkt," lam=-"));
  std::puts("testLambda: OK");
}

static void testBellowsMonitor() {
  BellowsMonitor monitor;
  const uint8_t spread[]={45,89,70,42}, low[]={30,70,50,20}, mid[]={34,69,60,31}, clear[]={35,69,65,35};
  const uint8_t other[]={68,24,28,60}, empty[]={0,0,0,0};
  assert(monitor.update(spread,100)==INT32_MIN);
  assert(monitor.update(spread,20100)==INT32_MIN);
  assert(monitor.update(low,40100)==INT32_MIN);
  assert(monitor.update(low,60099)==INT32_MIN);
  assert(monitor.update(low,60100)==9);
  assert(monitor.update(mid,80100)==9);
  assert(monitor.update(clear,100100)==INT32_MIN);
  assert(monitor.update(low,120100)==INT32_MIN);
  assert(monitor.update(other,140100)==INT32_MIN);
  assert(monitor.update(other,160100)==6);
  assert(monitor.update(nullptr,180100)==INT32_MIN);
  assert(monitor.update(other,200100)==INT32_MIN);
  assert(monitor.update(other,245101)==INT32_MIN);
  assert(monitor.update(empty,265101)==INT32_MIN);
  assert(monitor.update(low,UINT32_MAX-9000)==INT32_MIN);
  assert(monitor.update(low,11000)==9);
  MibBridge bridge;
  bridge.begin(WIRE_SID_BASE,TRIP_ID_BASE,"1.3.20-esp32c3");
  char buf[512];
  for (int i=0;i<SIG_COUNT;i++) bridge.setSample(static_cast<SignalIdx>(i),-3277,1000);
  bridge.setSample(SIG_CLUTCH,1,1000);
  bridge.setSample(SIG_LEVEL,4,1000);
  bridge.setSample(SIG_LEVEL_MAX,5,1000);
  bridge.setSample(SIG_AIR_LOW,15,1000);
  assert(bridge.buildCmd1(3100,buf,sizeof(buf))<sizeof(buf)-1);
  if (!std::strstr(buf," airlow=15@2100")) {
    assert(bridge.buildCmd1(3101,buf,sizeof(buf)) && std::strstr(buf," airlow=15@2101"));
  }
  assert(bridge.buildCmd1(46001,buf,sizeof(buf)) && std::strstr(buf," airlow=-"));
  std::puts("testBellowsMonitor: OK");
}

static void testClutchGroup() {
  assert(!std::strcmp(motionQuery(MotionGroup::Clutch),"22F40C202AF423F40D204C46E3"));
  MotionSample m={};
  const char* group="017\r0:62F40C0AF220\r1:2A0147F4230276\r2:F40D00204C0071\r3:46E301AAAAAAAA";
  assert(parseMotion(group,m,MotionGroup::Clutch) && m.clutch==1 && m.injectionRaw==-1);
  assert(m.rpm==701 && m.speed==0 && m.fuelClph==113);
  assert(!parseMotion(group,m,MotionGroup::Highway));
  assert(!parseMotion(group,m));
  assert(!parseMotion("62F40C0AF2202A0147F4230276F40D00204C007146E30100",m,MotionGroup::Clutch));
  assert(!parseMotion("62F40C0AF2202A0147F4230276F40D00204C007146E201",m,MotionGroup::Clutch));
  MibBridge bridge;
  bridge.begin(100,101,"test");
  char buf[512];
  for (int i : {0,2,1,3,0,255}) {
    char sample[80];
    std::snprintf(sample,sizeof(sample),"62F40C0AF2202A0147F4230276F40D00204C007146E3%02X",i);
    assert(parseMotion(sample,m,MotionGroup::Clutch));
    assert(m.clutch==(i<=1?i:INT32_MIN));
    bridge.setOptional(SIG_CLUTCH,m.clutch,1000);
    assert(bridge.buildCmd1(1000,buf,sizeof(buf)));
    assert(std::strstr(buf,i==0?" clutch=0":i==1?" clutch=1":" clutch=-"));
  }
  bridge.setOptional(SIG_CLUTCH,1,2000);
  assert(bridge.buildCmd1(5001,buf,sizeof(buf)) && std::strstr(buf," clutch=-"));
  std::puts("testClutchGroup: OK");
}

static void testDifferentialGroup() {
  int32_t t=123;
  assert(decodeDiffGroup("622B03412B0442",t) && t==26);
  assert(decodeDiffGroup("62 2B 03 4A 2B 04 36",t) && t==34);
  assert(decodeDiffGroup("622B03002B0405",t) && t==-35);
  for (const char* frame: {"622B0301", "622B03412B044", "622B03412B0342",
       "622B04422B0341","622B03FF2B0442","622B03412B04FF","622B03412B044200",
       "NO DATA","7F2231","622B03412B0442\r622B03412B0442"}) {
    t=123;
    assert(!decodeDiffGroup(frame,t) && t==123);
  }
  std::puts("testDifferentialGroup: OK");
}

static void testLevelGroup() {
  MibBridge b;
  b.begin(101,1,"test");
  char packet[512];
  assert(publishAirGroup(b,"010\r0:622BAE562B84\r1:4B2B94042B8ECD\r2:2B90CD00000000",100));
  assert(b.buildCmd1(100,packet,sizeof(packet)));
  assert(std::strstr(packet," lvl=5") && std::strstr(packet," lvlmax=5"));
  assert(std::strstr(packet," airp=69") && std::strstr(packet," airt=25"));
  RideSample r{};
  assert(publishAirGroup(b,"622BAE822B844E2B94042B8EBA2B90BA",150,&r));
  assert(r.selection==4 && r.front==186 && r.rear==186 && r.level==INT32_MIN);
  assert(!publishAirGroup(b,"622BAE822B844E2B94042B8EBA2B91BA",160,&r));
  assert(rideLevel(1,179,178)==1 && rideLevel(2,182,186)==2);
  assert(rideLevel(3,200,200)==4 && rideLevel(4,205,205)==5);
  assert(rideLevel(3,179,178)==INT32_MIN && rideLevel(4,186,186)==INT32_MIN);
  assert(rideLevel(2,186,200)==INT32_MIN && rideLevel(0,0,0)==INT32_MIN);
  assert(!publishAirGroup(b,"622BAE562B844B2B94042B8ECD2B91CD",101));
  assert(publishAirGroup(b,"622BAE822B844E2B94022B8EB62B90BA",200));
  assert(b.buildCmd1(200,packet,sizeof(packet)) && std::strstr(packet," lvl=2"));
  assert(publishAirGroup(b,"622BAE822B844E2B94042B8EB62B90BA",300));
  assert(b.buildCmd1(300,packet,sizeof(packet)) && std::strstr(packet," lvl=-"));
  uint8_t values[4]={};
  assert(parseBellows("00D\r0:622BB0452BB1\r1:452BB23E2BB33E",values));
  assert(values[0]==69 && values[1]==69 && values[2]==62 && values[3]==62);
  assert(!parseBellows("622BB0452BB1452BB23E2BB3FF",values));
  assert(!parseBellows("622BB0452BB1452BB23E",values));
  uint8_t flag89=0, flagAF=0;
  assert(parseAirFlags("62 2B 89 01 2B AF 00",flag89,flagAF));
  assert(flag89==1 && flagAF==0);
  assert(parseAirFlags("622B89002BAF01",flag89,flagAF));
  assert(flag89==0 && flagAF==1);
  assert(!parseAirFlags("622B89012BAE00",flag89,flagAF));
  assert(!parseAirFlags("622B89012BAF",flag89,flagAF));
  assert(!parseAirFlags("622B89012BAF0001",flag89,flagAF));
  assert(!parseAirFlags("7F2231",flag89,flagAF));
  assert(flag89==0 && flagAF==1);
  RideFilter filter{};
  // Road trace: two clear Normal pairs before pulling away.
  assert(filter.observe(2,183,185,0,55868)==2);
  assert(filter.observe(2,183,185,0,75618)==2);
  assert(filter.observe(2,192,183,2,94719)==2);
  assert(filter.observe(2,180,182,12,114568)==2);
  assert(filter.observe(2,186,184,27,126768)==2);
  assert(filter.observe(2,185,186,27,138000)==2);
  assert(filter.observe(2,183,177,17,150000)==2);
  assert(filter.observe(2,181,182,56,162000)==2);
  assert(filter.observe(2,180,181,53,183000)==2);
  assert(filter.observe(2,180,181,53,183001)==INT32_MIN);
  auto clearsNormal = [](uint8_t selection, uint8_t front, uint8_t rear, int speed, uint32_t ms) {
    RideFilter f{};
    assert(f.observe(2,183,185,0,100)==2);
    assert(f.observe(2,184,184,9,12000)==2);
    assert(f.observe(selection,front,rear,speed,ms)==INT32_MIN);
    assert(f.observe(2,180,181,12,ms+1000)==INT32_MIN);
  };
  clearsNormal(2,180,181,-1,24000);
  clearsNormal(2,179,180,55,24000);
  clearsNormal(1,183,185,9,24000);
  clearsNormal(2,186,177,9,24000);
  clearsNormal(2,180,181,9,42001);
  clearsNormal(2,255,183,9,24000);
  filter={};
  assert(filter.observe(2,187,192,0,100)==INT32_MIN);
  assert(filter.observe(2,187,192,0,12100)==2);
  assert(filter.observe(2,184,181,33,24100)==2);
  assert(filter.observe(2,186,179,28,36100)==2);
  assert(filter.observe(2,190,170,25,48100)==INT32_MIN);
  assert(filter.observe(2,186,200,25,60100)==INT32_MIN);
  assert(filter.observe(2,186,179,-1,72100)==INT32_MIN);
  assert(filter.observe(2,255,179,33,84100)==INT32_MIN);
  assert(filter.observe(3,186,186,10,96100)==INT32_MIN);
  assert(filter.observe(2,184,181,10,108100)==INT32_MIN);
  assert(filter.observe(2,184,181,10,140100)==INT32_MIN);
  filter={};
  // 15:34, stopped and stable with a slight front/rear offset.
  assert(filter.observe(2,179,186,0,100)==INT32_MIN);
  assert(filter.observe(2,179,186,0,13100)==2);
  assert(filter.observe(2,181,181,0,26100)==2);
  assert(filter.observe(2,181,181,0,39100)==INT32_MIN);
  assert(filter.observe(2,183,184,8,52100)==2);
  assert(filter.observe(2,180,182,8,65100)==2);
  assert(filter.observe(2,181,182,8,78100)==INT32_MIN);
  assert(filter.observe(2,185,184,8,91100)==2);
  assert(filter.observe(2,193,178,8,104100)==INT32_MIN);
  assert(filter.observe(2,171,181,21,117100)==INT32_MIN);
  assert(filter.observe(2,185,184,8,130100)==2);
  assert(filter.observe(2,181,181,-1,143100)==INT32_MIN);
  assert(filter.observe(2,185,184,8,156100)==2);
  assert(filter.observe(2,181,181,0,190100)==INT32_MIN);
  assert(filter.observe(1,179,178,10,200100)==1);
  assert(filter.observe(2,181,182,10,213100)==INT32_MIN);
  filter={};
  // Evening USB replay. Unconfirmed, stationary or diverging signals
  // must not become a level just because the selection is known.
  assert(filter.observe(1,172,179,78,1000)==INT32_MIN);
  assert(filter.observe(1,172,179,78,13000)==1);
  assert(filter.observe(1,171,175,45,25000)==1);
  assert(filter.observe(1,185,168,109,37000)==INT32_MIN);
  assert(filter.observe(1,172,175,111,50000)==1);
  assert(filter.observe(1,170,177,46,63000)==1);
  assert(filter.observe(1,173,174,0,75000)==INT32_MIN);
  assert(filter.observe(1,173,174,-1,87000)==INT32_MIN);
  assert(filter.observe(1,169,177,35,98000)==INT32_MIN);
  assert(filter.observe(1,170,179,35,110000)==INT32_MIN);
  assert(filter.observe(1,172,179,35,150000)==INT32_MIN);
  assert(filter.observe(2,185,177,43,161000)==INT32_MIN);
  assert(filter.observe(2,182,183,48,173000)==2);
  assert(filter.observe(2,185,177,43,185000)==2);
  assert(filter.observe(2,185,177,43,197000)==INT32_MIN);
  assert(filter.observe(2,182,183,48,209000)==2);
  assert(filter.observe(2,185,177,0,221000)==INT32_MIN);
  assert(filter.observe(3,182,181,45,233000)==INT32_MIN);
  filter={};
  b.updateSpeed(0,150000);
  assert(publishAirGroup(b,"622BAE822B844E2B94022B8EBB2B90C0",150100,&r,&filter));
  assert(r.level==INT32_MIN);
  b.updateSpeed(0,162000);
  assert(publishAirGroup(b,"622BAE822B844E2B94022B8EBB2B90C0",162100,&r,&filter));
  assert(r.level==2 && b.buildCmd1(162100,packet,sizeof(packet)));
  assert(std::strstr(packet," lvl=2") && std::strstr(packet," lvlmax=5"));
  std::puts("testLevelGroup: OK");
}

static void testDriverInputs() {
  InputGroup query;
  assert(!query.available() && !query.disabled());
  query.baseAccepted();
  assert(query.available());
  query.accepted();
  query.rejected();
  assert(!query.available() && !query.disabled());
  query.baseAccepted();
  assert(query.available());
  query.accepted();
  query.rejected();
  query.baseAccepted();
  query.rejected();
  assert(query.disabled());
  query.baseAccepted();
  assert(!query.available());
  query={};
  query.baseAccepted();
  query.rejected();
  assert(query.disabled());
  const char* base="62F40C2000202A0384F4230384F40D64204C0320";
  MotionSample m{};
  DriverInputs inputs{};
  assert(!parseMotion(base,m,MotionGroup::Base,&inputs));
  assert(parseMotion("62F40C2000202A0384F4230384F40D64204C0320F44926F41120",m,MotionGroup::Base,&inputs));
  assert(m.speed==100 && inputs.pedal==38 && inputs.throttle==32);
  assert(DriverInputs::tenthsPct(inputs.pedal)==149 && DriverInputs::tenthsPct(inputs.throttle)==125);
  assert(DriverInputs::tenthsPct(0)==0 && DriverInputs::tenthsPct(255)==1000);
  assert(parseMotion("62F40C2000202A0384F4230384F40D64204C032046E301F44900F411FF",m,MotionGroup::Clutch,&inputs));
  assert(inputs.pedal==0 && inputs.throttle==255 && m.clutch==1);
  assert(parseMotion("01E\r0:62F40C200020\r1:2A0384F4230384\r2:F40D64204C0320\r3:20970012F44937\r4:F41127",m,MotionGroup::Highway,&inputs));
  assert(m.injectionRaw==18 && inputs.pedal==55 && inputs.throttle==39);
  assert(!parseMotion("62F40C2000202A0384F4230384F40D64204C0320F41126F44920",m,MotionGroup::Base,&inputs));
  assert(!parseMotion("62F40C2000202A0384F4230384F40D64204C0320F44926F411",m,MotionGroup::Base,&inputs));
  assert(!parseMotion("7F2231",m,MotionGroup::Clutch,&inputs));
  TemperatureSample t{};
  assert(parseTemperatures("62202F0E4DF40582F4770547004800F44236B0F44926F41120",t,&inputs));
  assert(inputs.pedal==38 && inputs.throttle==32 && t.coolant==90);
  assert(!parseTemperatures("62202F0E4DF40582F4770547004800F44236B0F44926F41220",t,&inputs));
}

static void testHighwayFuelEstimate() {
  MotionSample m = {};
  const char* group="018\r0:62F40C25D820\r1:2A0147F4230276\r2:F40D33204C01EC\r3:2097003EAAAAAA";
  assert(parseMotion(group,m,MotionGroup::Highway));
  assert(m.rpm==2422 && m.speed==51 && m.injectionRaw==62 && m.fuelClph==492);
  assert(highwayEstimate(m)==330);
  assert(!parseMotion(group,m,MotionGroup::Base));
  assert(!parseMotion("62F40C25D8202A0147F4230276F40D33204C01EC2032003E",m,MotionGroup::Highway));
  assert(!parseMotion("62F40C25D8202A0147F4230276F40D33204C01EC209700",m,MotionGroup::Highway));
  for (int bad: {-1,0,151,65535}) {
    m.injectionRaw=bad;
    assert(highwayEstimate(m)==-1);
  }
  m.injectionRaw=62;
  m.speed=5;
  assert(highwayEstimate(m)==-1);
  m.speed=6;
  assert(highwayEstimate(m)==330);
  MibBridge b;
  b.begin(100,101,"test");
  char packet[512];
  b.setMotionFuel(49,330,1000);
  assert(b.buildCmd1(1000,packet,sizeof(packet),true) && std::strstr(packet," fuel=330"));
  int32_t val;
  uint32_t age;
  assert(b.readSample(SIG_FUEL,1000,val,age) && val==49);
  assert(b.buildCmd1(3000,packet,sizeof(packet),true) && std::strstr(packet," fuel=330@2000"));
  assert(b.buildCmd1(5000,packet,sizeof(packet)) && std::strstr(packet," fuel=49@4000"));
  b.setSample(SIG_FUEL,20,5200);
  assert(b.buildCmd1(5200,packet,sizeof(packet),true) && std::strstr(packet," fuel=20"));
  b.setMotionFuel(17,-1,5400);
  assert(b.buildCmd1(5400,packet,sizeof(packet),true) && std::strstr(packet," fuel=17"));
  std::puts("testHighwayFuelEstimate: OK");
}

static void testSportUpdates() {
  MotionSample m = {};
  const char* raw="014\r0:62F40C0AF220\r1:2A0147F4230276\r2:F40D00204C0071";
  assert(parseMotion(raw,m) && m.rpm==701 && m.mapDeciKpa==327 &&
      m.railBar==63 && m.speed==0 && m.fuelClph==113);
  assert(!parseMotion("014\r0:62F40C0AF220\r1:2A0147F4240276\r2:F40D00204C0071",m));
  assert(!parseMotion("014\r0:62F40C0AF220\r2:2A0147F4230276\r1:F40D00204C0071",m));
  assert(!parseMotion("7F2231",m));
  assert(!parseMotion("014\r0:62F40C0AF220\r1:2A0147F4230276\r2:F40D00204C00",m));
  TemperatureSample t = {};
  assert(parseTemperatures("013\r0:62202F0E4DF4\r1:0585F477056100\r2:6100F44238AFAA",t));
  assert(t.oil==92 && t.coolant==93 && t.intake1==57 && t.intake2==57 && t.centivolts==1451);
  assert(parseTemperatures("013\r0:62202F0E4DF4\r1:0585F477016100\r2:6100F44238AFAA",t));
  assert(t.intake1 == 57 && t.intake2 == INT32_MIN && t.oil == 92);
  assert(!parseTemperatures("013\r0:62202F0E4DF4\r1:0585F477056100\r2:6100F44338AFAA",t));
  PageLease lease;
  assert(!lease.active(0));
  assert(!lease.receive("PAGE 41 1",9,42,1));
  assert(!lease.receive("PAGE 42 10",10,42,2));
  assert(lease.receive("PAGE 42 1",9,42,0xFFFFFFF0U));
  assert(lease.active(400));
  assert(lease.receive("PAGE 42 1",9,42,500));
  assert(lease.active(3999) && !lease.active(4000));
  assert(lease.receive("PAGE 42 1",9,42,4100));
  assert(lease.receive("PAGE 42 0",9,42,4150) && !lease.active(4150));
  assert(!lease.receive("PAGE 42 6",9,42,4150));
  for (unsigned k=0;k<PAGE_COUNT;k++) {
    char label[20];
    int len=std::snprintf(label,sizeof(label),"PAGE 42 %u",k);
    assert(lease.receive(label,len,42,6000));
    assert(lease.active(6001)==k);
    assert(lease.active(9500)==BACKGROUND);
    assert((PROFILES[k].fast==333)==(k==SPORT));
    assert(PROFILES[k].temperatures<=3000 || k==BACKGROUND);
    assert(PROFILES[k].knock<2000);
  }
  OptionalGroup extension;
  assert(extension.available(0));
  extension.rejected(0);
  assert(!extension.available(60000));
  extension={};
  extension.accepted();
  extension.rejected(UINT32_MAX-99);
  assert(!extension.available(4899) && extension.available(4900));
  extension.accepted();
  assert(extension.available(4901));
  extension.rejected(4901);
  assert(extension.available(9901));
  extension.rejected(9902);
  assert(!extension.available(99999));
  PollClock poll;
  assert(poll.due(10));
  poll.start(10,333);
  assert(poll.remaining(110)==233 && poll.due(343));
  poll.start(350,333);
  assert(poll.next==676);
  poll.start(2000,333);
  assert(poll.next==2333);
  poll.start(0xFFFFFFF0U,333);
  assert(!poll.due(315) && poll.due(317));
  std::printf("testSportUpdates: OK\n");
}

static void testAuditReadings() {
  int32_t x = 0, y = 0;
  assert(decodeUdsSportdiffSensor("7F2278\r7F2278\r622B0342", "622B03", x) && x == 26);
  for (auto bad : {"7F2278", "7F2231\r622B0342", "7F2278\r622B0442",
                   "622B0342\r7F2278", "7F2278\r622B0342\r622B0343", "622B0342AA"})
    assert(!decodeUdsSportdiffSensor(bad, "622B03", x));
  assert(!decodeUdsTcuOilTempC("621021005CFF", x));
  assert(!decodeUdsIatBanks("62F477004A004A00", x, y));
  assert(!decodeUdsIatBanks("62F477054A004A", x, y));
  assert(decodeUdsIatBanks("62F477044A004B00", x, y) && x == INT32_MIN && y == 35);
  MibBridge b;
  b.begin(1,1,"test");
  b.updateIntake(30,34,10);
  char packet[512];
  b.buildCmd1(10,packet,sizeof(packet));
  b.updateIntake(x,y,20);
  assert(b.buildCmd1(20,packet,sizeof(packet)) && std::strstr(packet," iat=-") &&
         std::strstr(packet," iat2=35"));
  for (int n=0; n<=65535; ++n) {
    char raw[32];
    std::snprintf(raw,sizeof(raw),"62204C%04X",n);
    assert(decodeFuelClph(raw,x) && x==n);
    std::snprintf(raw,sizeof(raw),"4134%04X8000",n);
    if (decodeLambdaMilli(raw,x)) assert((x+5)/10 == (n*100+16384)/32768);
    else assert(n < 17);
  }
  std::puts("testAuditReadings: OK");
}

static void testPairedTrip() {
  MibBridge b;
  char packet[256];
  for (unsigned delay : {0U, 17U, 18U, 19U}) {
    b.begin(1,2,"test");
    for (unsigned t=0;t<=120;++t) {
      if (t<delay) b.updateSpeed(60,t*1000);
      else b.updateMotion(60,6,t*1000);
    }
    assert(b.buildTrip1(packet,sizeof(packet)) && std::strstr(packet,"dist=2000 time=120"));
    if (!delay) assert(std::strstr(packet," fuel=200"));
    else assert(!std::strstr(packet," fuel="));
    if (delay==17) assert(std::strstr(packet," pml=172 pdist=1717"));
    if (delay==18) assert(std::strstr(packet," pml=170 pdist=1700"));
    if (delay==19) assert(!std::strstr(packet," pml="));
  }
  b.begin(1,3,"test");
  for (unsigned t=0;t<=120;++t) {
    b.updateSpeed(60,t*1000);
    if (t>=10) b.updateFuelRate(0,t*1000+100);
  }
  assert(b.buildTrip1(packet,sizeof(packet)) && !std::strstr(packet," pml=") &&
         !std::strstr(packet," fuel="));
  b.begin(1,4,"test");
  uint32_t now=0xfffff000U;
  for (int i=0;i<101;++i) {
    b.updateMotion(i%2 ? 72 : 0,i%2 ? 7.2 : 0,now);
    now+=i%2 ? 1500U : 500U;
  }
  assert(b.buildTrip1(packet,sizeof(packet)) && std::strstr(packet,"dist=1000 time=100 fuel=100"));
  std::puts("testPairedTrip: OK");
}

static void testSportTargets() {
  SportPoll poll;
  char cmd[19];
  poll.primary().command(cmd);
  assert(!std::strcmp(cmd,"0134"));
  assert(poll.spare(1)==0x13);
  poll.record(0x13,"411333",false,10);
  assert(poll.bankPid==0x38 && poll.spare(10)==0x44);
  poll.record(0x44,nullptr,true,20);
  poll.record(0x70,nullptr,true,30);
  assert(poll.spare(31)==0x38);
  poll.record(0x38,nullptr,true,40);
  assert(!poll.spare(60000));
  SportQuery q=poll.primary();
  q.command(cmd);
  assert(!std::strcmp(cmd,"0134384470"));
  SportValues v;
  const char* response="41346CCD8000386E148000446CCD700717C017800000000002";
  assert(decodeSport(response,q,100,v));
  assert(v.bank1==850 && v.bank2==860 && v.lambdaTarget==850 && v.boostTarget==90);
  assert(decodeSport("019\r0:41346CCD8000\r1:386E148000446C\r2:CD700717C01780\r3:0000000002AAAA",q,100,v));
  assert(v.boostTarget==90);
  assert(!decodeSport("41346CCD8000366E148000446CCD700717C017800000000002",q,100,v));
  assert(!decodeSport("41346CCD8000386E148000446CCD700717C0178000000000",q,100,v));
  assert(!decodeSport("41346CCD8000386E148000446CCD700717C017800000000002FF",q,100,v));
  assert(!decodeSport("41346CCD8000\r41386E148000",q,100,v));
  assert(decodeSport(response,q,0,v) && v.boostTarget==INT32_MIN && v.lambdaTarget==850);
  assert(decodeSport("41346CCD80003800008000446CCD700617C017800000000002",q,100,v));
  assert(v.bank2==INT32_MIN && v.boostTarget==INT32_MIN && v.bank1==850);
  assert(decodeSport("41346CCD8000386E148000440000700717C017800000000003",q,100,v));
  assert(v.lambdaTarget==INT32_MIN && v.boostTarget==INT32_MIN);
  poll.rejectGroup(50);
  q=poll.primary();
  q.command(cmd);
  assert(!std::strcmp(cmd,"22F434F438F444F470"));
  assert(!decodeSport(response,q,100,v));
  assert(decodeSport("62F4346CCD8000F4386E148000F4446CCDF4700717C017800000000002",q,100,v));
  assert(v.bank1==850 && v.bank2==860 && v.lambdaTarget==850 && v.boostTarget==90);
  assert(!decodeSport("62F4346CCD8000F4386E148000F4446CCD20700717C017800000000002",q,100,v));
  poll.rejectGroup(50);
  poll.primary().command(cmd);
  assert(!std::strcmp(cmd,"0134") && poll.spare(1500));
  poll.checkRecovery(60049);
  assert(!poll.grouped);
  poll.checkRecovery(60050);
  assert(poll.grouped && !poll.useUds);
  poll.acceptGroup();
  poll.rejectGroup(61000);
  assert(poll.grouped && !poll.useUds);
  poll.acceptGroup();
  poll.rejectGroup(62000);
  assert(poll.grouped && !poll.useUds);
  poll.rejectGroup(63000);
  assert(poll.grouped && poll.useUds);
  poll.rejectGroup(0xFFFFFF00U);
  poll.checkRecovery(59743U);
  assert(!poll.grouped);
  poll.checkRecovery(59744U);
  assert(poll.grouped && !poll.useUds);
  SportPoll alt;
  alt.record(0x13,"NO DATA",false,0);
  assert(alt.optionalPid(0)==0x1D);
  alt.record(0x1D,"411D0F",false,1);
  assert(alt.bankPid==0x36);
  SportQuery sensor;
  sensor.add(alt.bankPid);
  assert(!decodeSport("41386E148000",sensor,100,v));
  assert(decodeSport("41366E148000",sensor,100,v) && v.bank2==860);
  SportPoll oneBank;
  oneBank.record(0x13,"411303",false,10);
  assert(oneBank.mapped && !oneBank.bankPid);
  MibBridge b;
  b.begin(WIRE_SID_BASE,TRIP_ID_BASE,"demo");
  b.setSample(SIG_LAMBDA,850,1234);
  b.setSample(SIG_LAMBDA2,860,1234);
  b.setSample(SIG_BOOST_REQ,90,1234);
  b.setSample(SIG_LAMBDA_REQ,850,1234);
  char frame[512];
  assert(b.buildCmd1(1234,frame,sizeof(frame)) && std::strstr(frame," lam2=860 lreq=850 breq=90"));
  assert(b.buildCmd1(4235,frame,sizeof(frame)) && std::strstr(frame," lam2=- lreq=- breq=-"));
  b.setSample(SIG_LAMBDA2,860,4500);
  b.setSample(SIG_BOOST_REQ,90,4500);
  b.clearSport();
  assert(b.buildCmd1(4501,frame,sizeof(frame)) && std::strstr(frame," lam2=- breq=-"));
  std::puts("testSportTargets: OK");
}

static void testFallbackAndPressure() {
  float kpa = 0;
  assert(decodeUdsMapKpa("009\r0:62202A019920\r1:2903ECAAAAAAAA",kpa));
  assert(std::fabs(kpa-40.9f)<0.001f);
  assert(!decodeUdsMapKpa("62202A0199203003EC",kpa));
  assert(decodeMode01Baro("41 33 64",kpa) && kpa==100);
  assert(!decodeMode01Baro("413300",kpa));
  assert(!decodeMode01Baro("4133FF",kpa));
  assert(!decodeMode01Baro("41336400",kpa));
  assert(!decodeMode01Baro("413364\r413365",kpa));
  assert(!isAtOkReply("NO DATA\rOK"));
  assert(!isAtOkReply("OK\rSTOPPED"));
  assert(!isAtOkReply("OK\rOK"));
  assert(!isAtOkReply("410C0C80\rOK"));
  assert(isAtOkReply("ATSH 7E0\rOK\r>","ATSH 7E0"));
  assert(!isAtOkReply("ATSH 7E1\rOK","ATSH 7E0"));
  int32_t rpm;
  assert(!decodeMode01Rpm("410C0C8000",rpm));
  assert(!decodeMode01Rpm("004\r0:410C0C80\r1:410C0C80",rpm));

  MibBridge b;
  b.begin(1,2,"demo");
  b.updateMotion(72,7.2,0);
  b.updateMotion(72,7.2,2000);
  assert(b.tripReportDue(2000,0));
  b.updateSpeed(72,3600);
  assert(!b.tripReportDue(3600,2000));
  b.updateFuelRate(7.2,3860);
  assert(b.tripReportDue(3860,2000));
  b.updateSpeed(72,4600);
  assert(!b.tripReportDue(6000,3860));
  assert(b.tripReportDue(7860,3860));
  assert(b.tripReportDue(200U,200U-4000U));
  b.startNewSession();
  assert(b.tripReportDue(6000,3860));

  SportPoll p;
  p.record(0x13,"411333",false,100);
  p.record(0x38,nullptr,true,200);
  p.record(0x44,nullptr,true,300);
  assert(!p.spare(500,false)); // no BARO yet
  assert(p.spare(510,true)==0x70);
  std::puts("testFallbackAndPressure: OK");
}

static void testSportStartup() {
  SportPoll p;
  p.record(0x13,"411333",false,100);
  assert(p.initialBanks);
  SportQuery q=p.bankProbe();
  char cmd[19];q.command(cmd);
  assert(!p.initialBanks && !std::strcmp(cmd,"01343844"));
  SportValues v;
  assert(decodeSport("41347FE07FFE387F607FF9447ED8",q,99,v));
  assert(v.bank1==999 && v.bank2==995 && v.lambdaTarget==991);
  assert(!decodeSport("41347FE07FFE447ED8",q,99,v));
  p.primary().command(cmd);
  assert(!std::strcmp(cmd,"0134"));
  p.record(0x38,nullptr,true,200);
  p.record(0x44,nullptr,true,200);
  p.record(0x70,"NO DATA",false,300);
  assert(!p.noBoostTarget && p.spare(60300)==0x70);
  p.record(0x70,"41701200",false,61000);
  assert(!p.noBoostTarget);
  p.record(0x70,"00C\r0:417012000003\r1:560000035600AA",false,122000);
  assert(p.noBoostTarget && !p.spare(400000));
  p.primary().command(cmd);
  assert(!std::strcmp(cmd,"01343844"));
  p={};
  assert(!p.noBoostTarget);
  p.record(0x13,"411303",false,100);
  assert(!p.initialBanks);
  std::puts("testSportStartup: OK");
}

static void testSpeedSaturation() {
  MibBridge b;
  char data[512];
  b.begin(7,8,"test");
  assert(!b.updateSpeed(255,0));
  assert(b.updateMotion(39,3.6,100));
  assert(b.buildCmd1(100,data,sizeof(data)) && std::strstr(data," spd=39"));
  assert(!b.updateMotion(255,3.6,550));
  assert(!b.buildCmd1(550,data,sizeof(data)));
  assert(b.ageMs(SIG_SPD,550)==450);
  assert(b.updateMotion(39,3.6,1000));
  assert(b.updateMotion(39,3.6,2100));
  assert(b.buildTrip1(data,sizeof(data)));
  assert(std::strstr(data," dist=22 time=2 fuel=2 vmax=39"));
  b.startNewSession();
  assert(!b.updateSpeed(255,2200));
  assert(b.updateSpeed(250,2300) && b.updateSpeed(255,2450));
  assert(b.buildCmd1(2450,data,sizeof(data)) && std::strstr(data," spd=255"));
  assert(b.buildTrip1(data,sizeof(data)) && std::strstr(data," vmax=255"));
  b.begin(8,9,"test");
  assert(b.updateSpeed(39,0xFFFFFF20U));
  assert(!b.updateSpeed(255,250));
  assert(!b.updateSpeed(-1,270));
  assert(!b.updateSpeed(256,290));
  std::puts("testSpeedSaturation: OK");
}

static void testBeforeVisit() {
  for (Page page : {BACKGROUND, HIGHWAY, ENGINE, AIR, START}) {
    // A due correction must not get stuck behind a succession of slow ECUs.
    assert(beforeVisit(page,true,true,450,1800,UINT32_MAX,500)==BeforeVisit::Knock);
    uint32_t limit=(page==HIGHWAY || page==AIR) ? 300U : 400U;
    assert(beforeVisit(page,true,false,limit,0,UINT32_MAX,800)==BeforeVisit::Motion);
    assert(beforeVisit(page,true,false,limit-1,420,UINT32_MAX,900)==BeforeVisit::Visit);
    // Missing correction with retry pending, stale engine data, or no visit.
    assert(beforeVisit(page,true,false,0,UINT32_MAX,0,300)==BeforeVisit::Visit);
    assert(beforeVisit(page,true,true,200,2600,0,5100)==BeforeVisit::None);
    assert(beforeVisit(page,false,true,300,2000,0,200)==BeforeVisit::None);
  }
  assert(beforeVisit(SPORT,false,true,600,1400,950,500)==BeforeVisit::Knock);
  assert(beforeVisit(SPORT,false,false,600,0,950,500)==BeforeVisit::Motion);
  assert(beforeVisit(SPORT,false,false,0,350,950,500)==BeforeVisit::Lambda);
  assert(beforeVisit(SPORT,false,false,330,680,0,500)==BeforeVisit::Visit);
  assert(beforeVisit(SPORT,false,false,330,680,UINT32_MAX,500)==BeforeVisit::None);
  std::puts("testBeforeVisit: OK");
}

static void testLinkRecovery() {
  PromptDrain drain;
  assert(drain.poll(3,10,false)==PromptDrain::Ready);
  drain.timeout(3,UINT32_MAX-199);
  assert(drain.poll(3,2049,false)==PromptDrain::Waiting);
  assert(drain.poll(3,2049,true)==PromptDrain::Drained && !drain.pending);
  drain.timeout(3,800);
  assert(drain.poll(3,3050,false)==PromptDrain::Restart && drain.pending);
  drain.timeout(3,900);
  assert(drain.poll(4,901,true)==PromptDrain::Restart);
  drain={};
  assert(drain.poll(4,912,false)==PromptDrain::Ready);
  BleRetry retry;
  uint32_t now=UINT32_MAX-500;
  for (uint32_t interval : {3500U,7500U,15000U,30000U,60000U,60000U}) {
    assert(retry.begin(now,false));
    assert(retry.interval(false)==interval);
    assert(!retry.begin(now+interval-1,false));
    now+=interval;
  }
  assert(retry.begin(now,false));
  assert(!retry.begin(now+3400,true));
  assert(retry.begin(now+3500,true));
  assert(retry.interval(false)==3500U);
  for(int n=0;n<6;n++) assert(retry.begin(now+=10000U,true));
  assert(retry.begin(now+3500,false) && retry.begin(now+7000,false));
  retry.engineReply();
  assert(retry.interval(false)==3500U);
  std::puts("Link recovery OK: late, missing and stale prompts, idle backoff, wake and rollover");
}

static void testHeaderRestore() {
  for (int scenario=0; scenario<5; ++scenario) {
    HeaderRestore restore;
    uint32_t now=UINT32_MAX-300;
    auto clock=[&]() { return now; };
    const char* commands[]={"ATFCSM 0", "ATSH 7E0", "ATCRA 7E8"};
    int step=0;
    auto ok=[&](const char* command, uint32_t budget) {
      assert(step<3 && !std::strcmp(command,commands[step]));
      assert(budget>=250 && budget<=500);
      ++step;
      now+=200;
      return true;
    };
    // At 600 ms the third command cannot start. A rejected second
    // command has no reusable state even though the first succeeded.
    bool result=restore.run(true,7,now+600,clock,[&](const char* cmd,uint32_t budget) {
      return ok(cmd,budget) && !(scenario==1 && step==2);
    });
    assert(!result && step==2);
    if (scenario==2) now+=1000;
    if (scenario==3) restore={};
    if (scenario!=0) step=0;
    assert(restore.run(true,scenario==4 ? 8 : 7,now+2400,clock,ok));
    assert(step==3);
    step=1;
    assert(restore.run(false,7,now+2400,clock,ok));
    assert(step==3);
  }
  std::puts("testHeaderRestore: OK");
}

static void testVisibleDeadlines() {
  assert(PROFILES[HIGHWAY].fast==350 && PROFILES[AIR].fast==400);
  assert(PROFILES[HIGHWAY].gearbox==8000 && PROFILES[HIGHWAY].air==10500);
  assert(PROFILES[ENGINE].gearbox==6500 && PROFILES[START].gearbox==5500);
  // A page change should retain an earlier poll and never cancel a missing sensor's retry.
  assert(visibleDeadline(10000,0,UINT32_MAX,6500)==0);
  assert(visibleDeadline(10000,9000,500,6500)==9000);
  assert(visibleDeadline(10000,13500,2000,6500)==13500);
  assert(visibleDeadline(10000,19500,2000,6500)==14500);
  assert(visibleDeadline(10000,19500,6500,6500)==0);
  assert(visibleDeadline(10000,13000,UINT32_MAX,6500)==13000);
  assert(visibleDeadline(UINT32_MAX-499,3000,5000,6500)==1000);
  assert(visibleDeadline(10,UINT32_MAX-9,500,6500)==UINT32_MAX-9);
  std::puts("testVisibleDeadlines: OK");
}

int main() {
  testLinkRecovery();
  testHeaderRestore();
  testVisibleDeadlines();
  testBeforeVisit();
  testSpeedSaturation();
  testSportStartup();
  testFallbackAndPressure();
  testSportTargets();
  testAuditReadings();
  testPairedTrip();
  testTcuModuleTemperature();
  testCylinderFrames();
  testLambda();
  testDriverInputs();
  testHighwayFuelEstimate();
  testLevelGroup();
  testDifferentialGroup();
  testBellowsMonitor();
  testClutchGroup();
  testSportUpdates();
  testAtReplyValidation();
  testIsoTpHexParser();
  testEngineMode01Replies();
  testBridgeTtlAndDisconnect();
  testTripDropoutsAndMissingFuel();
  testPortalTimeoutUnderflowSafety();
  testPortalLiveRpm();
  testPortalPassword();
  std::printf("ALL ESP32-C3 PROTOCOL TESTS PASSED!\n");
  return 0;
}
