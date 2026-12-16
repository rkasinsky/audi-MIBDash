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

  // Calibrated TCU 1021: 0x005C = 92 C
  int32_t gbx = 0;
  assert(decodeUdsTcuOilTempC("621021005C", gbx) && gbx == 92);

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
  assert(decodeUdsTcuModuleTempC("62210478",v) && v==80);
  assert(decodeUdsTcuModuleTempC("62 21 04 81",v) && v==89);
  assert(decodeUdsTcuModuleTempC("62210482",v) && v==90);
  assert(!decodeUdsTcuModuleTempC("621021005C",v));
  assert(!decodeUdsTcuModuleTempC("622104",v));
  assert(!decodeUdsTcuModuleTempC("6221048200",v));
  assert(!decodeUdsTcuModuleTempC("7F2231",v));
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

int main() {
  testAuditReadings();
  testPairedTrip();
  testTcuModuleTemperature();
  testCylinderFrames();
  testLambda();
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
