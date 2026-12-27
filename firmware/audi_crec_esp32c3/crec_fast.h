#pragma once

#include "crec_protocol.h"
#include "crec_sport.h"

namespace crec {
// Tested on CREC Simos 16 with physical addressing 7E0/7E8.
// No partial publication: all DIDs and the response length must match.
static constexpr const char* FAST_QUERY = "22F40C202AF423F40D204C";
// HIGHWAY trial: append a single field without an extra ELM transaction.
static constexpr const char* HIGHWAY_QUERY = "22F40C202AF423F40D204C2097";
// Optional sixth DID on SPORT and STAGE 2. Never combine it with HIGHWAY's 2097.
static constexpr const char* CLUTCH_QUERY = "22F40C202AF423F40D204C46E3";
static constexpr const char* TEMP_QUERY = "22202FF405F477F442";
static constexpr const char* ENGINE_TX = "ATSH 7E0";
static constexpr const char* ENGINE_RX = "ATCRA 7E8";
enum Page : uint8_t { BACKGROUND, SPORT, HIGHWAY, ENGINE, AIR, START, PAGE_COUNT };

// The caller blocks all ECU polls until the entire restore succeeds. Only a
// time-budget stop *before* a command may reuse earlier OKs on the next tick.
// A rejected command, a pause or a different BLE session requires a full restore.
class HeaderRestore {
 public:
  template<class Clock, class Send>
  bool run(bool usedFc, uint32_t gen, uint32_t deadline, Clock clock, Send send) {
    const char* commands[] = {"ATFCSM 0", ENGINE_TX, ENGINE_RX};
    unsigned step = usedFc ? 0 : 1;
    if (pending_ && gen == generation_ && clock() - pausedAt_ < 1000U)
      step = pending_;
    pending_ = 0;
    for (; step < 3; ++step) {
      const uint32_t now = clock();
      const uint32_t wait = remainingBudgetMs(now, deadline, 0U, 500U);
      if (wait < 250U) {
        pending_ = step;
        generation_ = gen;
        pausedAt_ = now;
        return false;
      }
      if (!send(commands[step], wait)) return false;
    }
    return true;
  }

 private:
  unsigned pending_ = 0;
  uint32_t generation_ = 0;
  uint32_t pausedAt_ = 0;
};

struct Profile {
  uint16_t fast, temperatures, knock, gearbox, diff, air;
};
// Periods in ms, grouped by ECU response rather than by individual gauge.
// Slow sensors remain enabled for warnings. Fast includes speed and fuel.
static constexpr Profile PROFILES[PAGE_COUNT] = {
  {1000, 4000, 1800, 10000, 18000, 20000}, // hidden, MMI reboot, legacy MMI
  { 333, 2600, 1300, 11500, 21000, 22000}, // SPORT
  { 350, 2700, 1500,  8000, 18000, 10500}, // HIGHWAY
  { 500, 2300, 1400,  6500, 10500, 18000}, // TEMPS
  { 400, 2800,  900,  9000, 18000, 20000}, // STAGE 2
  { 900, 2300, 1700,  5500,  7500, 18000}  // START
};

// A secondary controller can occupy the adapter for almost two seconds.
// Refresh the longer-lived correction group first and motion last. SPORT
// also needs lambda; its early refresh rule must not leak to other pages.
enum class BeforeVisit { None, Knock, Motion, Lambda, Visit };
static inline BeforeVisit beforeVisit(Page page, bool visit, bool knockDue,
                                     uint32_t motionAge, uint32_t knockAge,
                                     uint32_t lambdaAge, uint32_t oilAge) {
  if (page == SPORT) {
    if (motionAge >= 1400U || knockAge >= 3000U || lambdaAge >= 2400U || oilAge >= 4000U)
      return BeforeVisit::None;
    if (knockAge >= 950U && (knockDue || knockAge < PROFILES[SPORT].knock))
      return BeforeVisit::Knock;
    if (motionAge >= 400U) return BeforeVisit::Motion;
    return lambdaAge >= 400U ? BeforeVisit::Lambda : BeforeVisit::Visit;
  }
  if (!visit || oilAge >= 5100U) return BeforeVisit::None;
  if (knockDue) return BeforeVisit::Knock;
  // Leave enough headroom before the 3 s expiry on the two fast pages.
  const uint32_t limit = (page == HIGHWAY || page == AIR) ? 300U : 400U;
  return motionAge >= limit ? BeforeVisit::Motion : BeforeVisit::Visit;
}

// Do not pay for another controller switch just because the user scrolled.
// Pull the existing deadline forward only if the new page needs data sooner.
static inline uint32_t visibleDeadline(uint32_t now, uint32_t deadline,
                                       uint32_t age, uint32_t period) {
  // An absent channel with a future deadline may be in retry backoff.
  if (!deadline || age == UINT32_MAX || static_cast<int32_t>(deadline - now) <= 0)
    return deadline;
  if (age >= period) return 0;
  const uint32_t remaining = period - age;
  return deadline - now > remaining ? now + remaining : deadline;
}

// Block 34. Selection moves before the body. Validate against both height
// signals. The windows are empirical for this suspension, not millimetres.
// No verified selection for 3/5. Suppress unknown and transitional states.
static inline int32_t rideLevel(uint8_t selection, uint8_t front, uint8_t rear) {
  int lo, hi, level;
  switch (selection) {
    case 1: lo=175; hi=182; level=1; break;
    case 2: lo=182; hi=191; level=2; break;
    case 3: lo=197; hi=203; level=4; break;
    case 4: lo=203; hi=209; level=5; break;
    default: return INT32_MIN;
  }
  return front>=lo && front<=hi && rear>=lo && rear<=hi ? level : INT32_MIN;
}

// Both axle readings can move in opposite directions on the road.
// Require repeated Normal selection. At rest, check both axles for stability.
// Never carry a level forward or manufacture the unverified third position.
struct RideFilter {
  uint8_t previous = 0, lastFront = 0, lastRear = 0;
  uint32_t lastMs = 0;
  int32_t observe(uint8_t selection, uint8_t front, uint8_t rear,
                  int32_t speed, uint32_t now) {
    const bool steady = previous == selection && now-lastMs <= 30000U;
    const bool settled = speed>=0 && speed<6 && now-lastMs>=3000U &&
        front>=180 && front<=193 && rear>=180 && rear<=193 &&
        front+2>=lastFront && front<=lastFront+2 &&
        rear+2>=lastRear && rear<=lastRear+2;
    lastFront=front;
    lastRear=rear;
    previous = selection;
    lastMs = now;
    const int32_t strict = rideLevel(selection,front,rear);
    if (strict != INT32_MIN || selection != 2 || !steady || (speed<6 && !settled)) return strict;
    const int sum = int(front)+rear;
    const int delta = int(front)-rear;
    if (front >= 176 && front <= 196 && rear >= 176 && rear <= 196 &&
        delta >= -12 && delta <= 12 && sum >= 2*182 && sum <= 2*191) return 2;
    return INT32_MIN;
  }
};

// The two one-byte differential readings fit a single normal-addressed
// ISO-TP frame (positive SID + two DID/value pairs = 7 bytes).
static constexpr const char* DIFF_QUERY = "222B032B04";
static inline bool decodeDiffGroup(const char* reply, int32_t& hotter) {
  uint8_t b[7];
  if (parseHexBytes(reply,"622B03",b,sizeof(b))!=sizeof(b) ||
      readU16(b,4)!=0x2B04 || b[3]==255 || b[6]==255) return false;
  hotter=static_cast<int32_t>(b[3]>b[6] ? b[3] : b[6])-40;
  return true;
}

static constexpr const char* AIR_QUERY = "222BAE2B842B942B8E2B90";
static constexpr const char* BELLOWS_QUERY = "222BB02BB12BB22BB3";
struct RideSample {
  uint8_t selection, front, rear;
  int32_t level;
};

static inline bool publishAirGroup(MibBridge& bridge, const char* raw, uint32_t now,
                                   RideSample* sample=nullptr, RideFilter* filter=nullptr) {
  uint8_t b[16];
  if (parseHexBytes(raw,"622BAE",b,sizeof(b))!=sizeof(b) ||
      readU16(b,4)!=0x2B84 || readU16(b,7)!=0x2B94 ||
      readU16(b,10)!=0x2B8E || readU16(b,13)!=0x2B90 ||
      b[3]==255 || b[6]==255) return false;
  bridge.setSample(SIG_AIRP,(int32_t(b[3])*4+2)/5,now);
  bridge.setSample(SIG_AIRT,int32_t(b[6])-50,now);
  int32_t speed=0;
  uint32_t age=0;
  if (!bridge.readSample(SIG_SPD,now,speed,age)) speed=-1;
  const int32_t level=filter ? filter->observe(b[9],b[12],b[15],speed,now)
                             : rideLevel(b[9],b[12],b[15]);
  bridge.setOptional(SIG_LEVEL,level,now);
  if (sample) *sample = {b[9],b[12],b[15],level};
  bridge.setSample(SIG_LEVEL_MAX,5,now);
  return true;
}

// Last reported pressures, FL / FR / RL / RR in decibar. Not fault codes.
static inline bool parseBellows(const char* raw, uint8_t* pressures) {
  uint8_t b[13];
  if (parseHexBytes(raw,"622BB0",b,sizeof(b))!=sizeof(b)) return false;
  for (int i=0;i<4;i++)
    if (readU16(b,1+i*3)!=0x2BB0+i || b[3+i*3]==255) return false;
  for (int i=0;i<4;i++) pressures[i]=b[3+i*3];
  return true;
}

// The controller reports the last measured pressures, not a leak diagnosis.
// Project thresholds in decibar, not manufacturer specifications.
struct BellowsMonitor {
  static constexpr uint32_t PERIOD = 20000U;
  static constexpr uint32_t EXPIRY = 45000U;
  static constexpr uint8_t LOW_DBAR = 30;
  static constexpr uint8_t CLEAR_DBAR = 35;
  uint32_t last = 0;
  uint8_t pending = 0;
  uint8_t active = 0;
  bool sampled = false;

  // Bit order FL / FR / RL / RR. Never infer a fault from side-to-side spread.
  int32_t update(const uint8_t* p, uint32_t now) {
    if (!p || !(p[0]|p[1]|p[2]|p[3])) {
      *this = {};
      return INT32_MIN;
    }
    if (sampled && now-last > EXPIRY) *this = {};
    if (!sampled || now-last >= PERIOD) {
      uint8_t low=0, clear=0;
      for (unsigned i=0;i<4;i++) {
        if (p[i]<=LOW_DBAR) low |= 1U<<i;
        if (p[i]>=CLEAR_DBAR) clear |= 1U<<i;
      }
      active = (active & ~clear) | (low & pending);
      pending=low;
      sampled=true;
      last=now;
    }
    return active ? active : INT32_MIN;
  }
};

struct MotionSample {
  int32_t rpm;
  int32_t mapDeciKpa;
  int32_t railBar;
  int32_t speed;
  int32_t fuelClph;
  int32_t injectionRaw;
  int32_t clutch;
};

struct TemperatureSample {
  int32_t oil;
  int32_t coolant;
  int32_t intake1;
  int32_t intake2;
  int32_t centivolts;
};

// Probe an optional DID again only after it worked on this connection.
// A failed probe leaves ordinary motion polling alone until reconnect.
struct OptionalGroup {
  enum State { First, Working, Waiting, Disabled } state = First;
  uint32_t failedAt = 0;
  bool available(uint32_t now) const {
    return state == First || state == Working ||
           (state == Waiting && now - failedAt >= 5000U);
  }
  void accepted() { state = Working; }
  void rejected(uint32_t now) {
    failedAt = now;
    state = state == Working ? Waiting : Disabled;
  }
};

enum class MotionGroup { Base, Highway, Clutch };

static inline const char* motionQuery(MotionGroup group) {
  return group==MotionGroup::Highway ? HIGHWAY_QUERY :
         group==MotionGroup::Clutch ? CLUTCH_QUERY : FAST_QUERY;
}

static inline bool parseMotion(const char* raw, MotionSample& sample, MotionGroup group = MotionGroup::Base) {
  const bool highway=group==MotionGroup::Highway;
  const bool clutch=group==MotionGroup::Clutch;
  uint8_t b[24];
  if (parseHexBytes(raw, "62F40C", b, sizeof(b)) != (highway ? 24U : clutch ? 23U : 20U) ||
      (clutch && readU16(b,20)!=0x46E3) ||
      (highway && readU16(b,20)!=0x2097) ||
      readU16(b,5)!=0x202A || readU16(b,9)!=0xF423 ||
      readU16(b,13)!=0xF40D || readU16(b,16)!=0x204C) return false;
  sample = MotionSample{(readU16(b,3)+2)/4, readU16(b,7),
                        (readU16(b,11)+5)/10, b[15], readU16(b,18), highway ? int32_t(readU16(b,22)) : -1,
                        clutch && b[22]<=1 ? int32_t(b[22]) : INT32_MIN};
  return true;
}

// Local empirical estimate in 0.1 L/h, limited to moving HIGHWAY samples.
// This coefficient is a fit to this engine, not a documented DID scale.
// Return -1 for unverified states so the receiver gets 204C as before.
static inline int32_t highwayEstimate(const MotionSample& v) {
  if (v.speed <= 5 || v.speed > 250 || v.rpm < 500 || v.rpm > 7500 ||
      v.injectionRaw <= 0 || v.injectionRaw > 150) return -1;
  return (v.injectionRaw * v.rpm * 22 + 5000) / 10000;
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
