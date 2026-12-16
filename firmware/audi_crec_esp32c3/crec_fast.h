#pragma once

#include "crec_protocol.h"

namespace crec {
// Tested on CREC Simos 16 with physical addressing 7E0/7E8.
// No partial publication: all DIDs and the response length must match.
static constexpr const char* FAST_QUERY = "22F40C202AF423F40D204C";
static constexpr const char* TEMP_QUERY = "22202FF405F477F442";
enum Page : uint8_t { BACKGROUND, SPORT, HIGHWAY, ENGINE, AIR, START, PAGE_COUNT };

struct Profile {
  uint16_t fast, temperatures, knock, gearbox, diff, air;
};
// Periods in ms, grouped by ECU response rather than by individual gauge.
// Slow sensors remain enabled for warnings. Fast includes speed and fuel.
static constexpr Profile PROFILES[PAGE_COUNT] = {
  {1000, 4000, 1800, 10000, 18000, 20000}, // hidden, MMI reboot, legacy MMI
  { 333, 2600, 1300, 11500, 21000, 22000}, // SPORT
  { 500, 2700, 1500,  8500, 18000, 12000}, // HIGHWAY
  { 500, 2300, 1400,  6500, 10500, 18000}, // TEMPS
  { 500, 2800,  900,  9000, 18000, 20000}, // STAGE 2
  { 900, 2300, 1700,  5500,  7500, 18000}  // START
};

struct MotionSample {
  int32_t rpm;
  int32_t mapDeciKpa;
  int32_t railBar;
  int32_t speed;
  int32_t fuelClph;
};

struct TemperatureSample {
  int32_t oil;
  int32_t coolant;
  int32_t intake1;
  int32_t intake2;
  int32_t centivolts;
};

static inline bool parseMotion(const char* raw, MotionSample& sample) {
  uint8_t b[20];
  if (parseHexBytes(raw, "62F40C", b, sizeof(b)) != sizeof(b) ||
      readU16(b,5)!=0x202A || readU16(b,9)!=0xF423 ||
      readU16(b,13)!=0xF40D || readU16(b,16)!=0x204C) return false;
  sample = MotionSample{(readU16(b,3)+2)/4, readU16(b,7),
                        (readU16(b,11)+5)/10, b[15], readU16(b,18)};
  return true;
}

static inline bool parseTemperatures(const char* raw, TemperatureSample& sample) {
  uint8_t b[19];
  if (parseHexBytes(raw, "62202F", b, sizeof(b)) != sizeof(b) ||
      readU16(b,5)!=0xF405 || readU16(b,8)!=0xF477 ||
      readU16(b,15)!=0xF442) return false;
  // floor(raw/10 - 273.15) matches the existing 202F decoder.
  sample = TemperatureSample{static_cast<int32_t>(std::floor(readU16(b,3)*0.1 - 273.15)),
                             b[7]-40,0,0,(readU16(b,17)+5)/10};
  readIntake(b+10, sample.intake1, sample.intake2);
  return true;
}

// Keep the period relative to request start, not the end of the BLE exchange.
// After a long wait skip lost slots instead of sending a burst of old polls.
struct PollClock {
  uint32_t next = 0;
  bool armed = false;
  bool due(uint32_t now) const {
    return !armed || static_cast<int32_t>(now-next)>=0;
  }
  uint32_t remaining(uint32_t now) const { return due(now) ? 0 : next-now; }
  void start(uint32_t now, uint32_t interval) {
    if (!armed || now-next > interval/3) next=now;
    next+=interval;
    armed=true;
  }
};
// An explicit, short-lived request from the current MMI. Drop the preference
// on disconnect, session change, missing renewals or leaving the Sport page.
struct PageLease {
  Page page = BACKGROUND;
  uint32_t lastMs = 0;
  static constexpr uint32_t TTL_MS = 3500;
  bool receive(const char* data, size_t length, int64_t sid, uint32_t now) {
    char command[48];
    int n = std::snprintf(command,sizeof(command),"PAGE %lld ",static_cast<long long>(sid));
    if (n<=0 || size_t(n)>=sizeof(command) || length!=size_t(n+1) ||
        std::memcmp(data,command,n) || data[n]<'0' || data[n]>='0'+PAGE_COUNT) return false;
    page = static_cast<Page>(data[n]-'0');
    lastMs=now;
    return true;
  }
  Page active(uint32_t now) {
    if (now-lastMs>=TTL_MS) page=BACKGROUND;
    return page;
  }
};
}  // namespace crec
