#pragma once

#include "crec_protocol.h"

namespace crec {

// A profile pairs one engine reader with a separately verified set of ECUs.
// Only immutable firmware definitions enter the poller. NVS holds a short ID.
struct EngineHeaders {
  const char* tx;
  const char* rx;
};
static constexpr EngineHeaders ENGINE_7E0{"ATSH 7E0", "ATCRA 7E8"};

// Optimized Simos 16 layouts are decoded together in crec_fast.h. Never
// substitute an identifier in a grouped request without changing its parser.
static constexpr const char* FAST_QUERY = "22F40C202AF423F40D204C";
static constexpr const char* HIGHWAY_QUERY = "22F40C202AF423F40D204C2097";
static constexpr const char* CLUTCH_QUERY = "22F40C202AF423F40D204C46E3";
static constexpr const char* TEMP_QUERY = "22202FF405F477F442";
static constexpr const char* KNOCK_QUERY = "22200A200B200C200D200E200F";

// Single-value channels for independent engine profiles. Use wire units
// except for fuel (hundredths of L/h, to preserve trip integration precision).
enum class Service : uint8_t { Obd=0x01, Uds=0x22 };
struct EngineRead {
  SignalIdx signal;
  Service service;
  uint16_t id;
  uint16_t periodMs;
  uint8_t bytes;  // big endian
  uint16_t multiplier;
  int32_t offset;
  uint16_t divisor;
  bool signed16=false;
  // SIG_COUNT is outside the signal array and must never be published.
  constexpr bool traceOnly() const { return signal==SIG_COUNT; }
};

static constexpr EngineRead BASIC_READS[] = {
  // signal     service        id    ms  len   (raw * mul + offset) / div
  {SIG_RPM,  Service::Obd, 0x0C,  600,  2,      1,      0,   4},
  {SIG_SPD,  Service::Obd, 0x0D,  500,  1,      1,      0,   1},
  {SIG_FUEL, Service::Obd, 0x5E,  900,  2,      5,      0,   1},
  {SIG_COOL, Service::Obd, 0x05, 3000,  1,      1,    -40,   1},
  {SIG_OIL,  Service::Obd, 0x5C, 4000,  1,      1,    -40,   1},
  {SIG_VOLT, Service::Obd, 0x42, 5000,  2,      1,      0,  10},
};

// Experimental CDUD map. Reads are independent, without CREC group
// negotiation. One shared intake temperature occupies only the first slot.
static constexpr EngineRead CDUD_READS[] = {
  BASIC_READS[0], BASIC_READS[1],  // standard RPM and speed
  {SIG_FUEL, Service::Uds, 0x111A,  900, 2, 1,      0,   1, true}, // 0.01 L/h
  BASIC_READS[3],  // coolant
  {SIG_OIL,  Service::Uds, 0x11BE, 4000, 2, 10,-27314, 100, true}, // °C
  BASIC_READS[5],  // voltage
  {SIG_IAT,  Service::Obd, 0x0F,   3000, 1, 1,    -40,   1},
  // Extra measurements only during USB TRACE. Do not send them to an
  // MMI which applies petrol rail, boost and mixture limits.
  {SIG_COUNT, Service::Uds, 0x1169, 5000, 2, 1, 0, 1, true}, // 0.1 bar
  {SIG_COUNT, Service::Obd, 0x0B,   5000, 1, 1, 0, 1},       // MAP kPa
  {SIG_COUNT, Service::Obd, 0x33,  10000, 1, 1, 0, 1},       // BARO kPa
  {SIG_COUNT, Service::Uds, 0x113D, 6000, 2, 1, 0, 1, true}, // 0.001 lambda
};

static constexpr size_t MAX_READS = 12;
constexpr bool validRead(const EngineRead& r) {
  // No CREC-specific alerts such as RAIL or KNOCK on an unmapped ECU.
  const bool known = r.signal==SIG_SPD || r.signal==SIG_RPM || r.signal==SIG_FUEL ||
      r.signal==SIG_COOL || r.signal==SIG_OIL || r.signal==SIG_VOLT ||
      r.signal==SIG_IAT || r.signal==SIG_IAT2 || r.traceOnly();
  return known && (!r.signed16 || r.bytes==2) && (r.service==Service::Uds || (r.service==Service::Obd && r.id<=255)) &&
      (r.bytes==1 || r.bytes==2) && r.multiplier && r.divisor && r.periodMs>=200;
}
template<size_t N>
constexpr bool validReads(const EngineRead (&reads)[N]) {
  if (N<2 || N>MAX_READS || reads[0].signal!=SIG_RPM || reads[1].signal!=SIG_SPD)
    return false;
  for (size_t i=0;i<N;++i) {
    if (!validRead(reads[i])) return false;
    for (size_t j=0;j<i;++j)
      if ((!reads[i].traceOnly() && reads[i].signal==reads[j].signal) ||
          (reads[i].service==reads[j].service && reads[i].id==reads[j].id)) return false;
  }
  return true;
}

enum class Reader : uint8_t { Simos16, Individual };
struct EngineMap {
  Reader reader;
  EngineHeaders headers;
  const EngineRead* reads;
  size_t count;
};

template<const auto& reads>
constexpr EngineMap individualEngine(EngineHeaders headers) {
  static_assert(validReads(reads), "Invalid or duplicate engine channel");
  return {Reader::Individual, headers, reads, sizeof(reads)/sizeof(reads[0])};
}
static constexpr EngineMap BASIC_ENGINE = individualEngine<BASIC_READS>(ENGINE_7E0);
static constexpr EngineMap CDUD_ENGINE = individualEngine<CDUD_READS>(ENGINE_7E0);
// The portal reads standard RPM even on the grouped engine.
static constexpr EngineMap CREC_ENGINE{Reader::Simos16, ENGINE_7E0, BASIC_READS, 1};

struct VehicleProfile {
  const char* id;
  const char* label;
  const EngineMap& engine;
  bool dl501, sportDiff, airSuspension;
};
static constexpr VehicleProfile VEHICLES[] = {
  {"crec", "3.0 TFSI CREC · allroad 4G", CREC_ENGINE, true, true, true},
  {"obd", "OBD-II · только двигатель", BASIC_ENGINE, false, false, false},
  {"cdud", "3.0 TDI CDUD · только двигатель", CDUD_ENGINE, false, false, false},
  {"cdud4g", "3.0 TDI CDUD · allroad 4G", CDUD_ENGINE, true, true, true},
  {"obd4g", "OBD-II · allroad 4G", BASIC_ENGINE, true, true, true},
};
static inline const VehicleProfile* vehicleById(const char* id) {
  if (id) for (const auto& vehicle : VEHICLES)
    if (std::strcmp(id,vehicle.id)==0) return &vehicle;
  return nullptr;
}
// Existing installations have no profile key. Never reinterpret an unknown
// stored ID as approval to probe manufacturer-specific controllers.
static inline const VehicleProfile& storedVehicle(const char* id) {
  if (!id) return VEHICLES[0];
  const VehicleProfile* found=vehicleById(id);
  return found ? *found : VEHICLES[1];
}

template<class Preferences>
static const VehicleProfile& loadVehicle(Preferences& prefs) {
  if (!prefs.isKey("vehicle")) return storedVehicle(nullptr);
  const auto id=prefs.getString("vehicle","");
  return storedVehicle(id.c_str());
}

template<class Preferences>
static bool saveVehicle(Preferences& prefs, const VehicleProfile& p) {
  return vehicleById(p.id) && prefs.putString("vehicle",p.id)==std::strlen(p.id);
}

static inline bool engineCommand(const EngineRead& r, char (&cmd)[7]) {
  if (!validRead(r)) return false;
  std::snprintf(cmd,sizeof(cmd),r.service==Service::Obd ? "01%02X" : "22%04X",unsigned(r.id));
  return true;
}

static inline bool decodeEngineRead(const EngineRead& r, const char* reply, int32_t& result,
                                    uint16_t* rawBits=nullptr) {
  char prefix[7];
  if (!engineCommand(r,prefix)) return false;
  prefix[0]=r.service==Service::Obd ? '4' : '6';
  const size_t header=r.service==Service::Obd ? 2 : 3;
  uint8_t data[5];
  if (parseHexBytes(reply,prefix,data,sizeof(data))!=header+r.bytes) return false;
  const uint16_t bits=r.bytes==1 ? data[header] : readU16(data,header);
  if (rawBits) *rawBits=bits;
  const int64_t raw=r.signed16 ? int64_t(readI16(data,header)) : int64_t(bits);
  const int64_t scaled=raw*r.multiplier+r.offset;
  const int64_t v=(scaled+(scaled<0 ? -1 : 1)*(r.divisor/2))/r.divisor;
  if (v<=INT32_MIN || v>INT32_MAX) return false;
  result=int32_t(v);
  return true;
}

static inline bool publishEngineRead(MibBridge& bridge, SignalIdx signal, int32_t value, uint32_t t) {
  switch (signal) {
    case SIG_SPD: return bridge.updateSpeed(value,t);
    case SIG_RPM: bridge.noteRpmMax(value); break;
    case SIG_OIL: bridge.noteOilMax(value); break;
    case SIG_FUEL:
      if (value<0 || value>INT32_MAX-5) return false;
      bridge.updateFuelRate(value/100.0,t);
      bridge.setSample(SIG_FUEL,(value+5)/10,t);
      return true;
    case SIG_VOLT: case SIG_COOL: case SIG_IAT: case SIG_IAT2: break;
    default: return false;
  }
  bridge.setSample(signal,value,t);
  return true;
}

// Screen-independent plausibility checks for the test profile. Treat
// negative fuel, signed endpoints and out-of-range oil as unavailable.
static inline bool cdudAccepts(const EngineRead& r, int32_t v, uint16_t bits) {
  if (r.signed16 && (bits==0x7FFF || bits==0x8000 || bits==0xFFFF)) return false;
  if (r.signal==SIG_FUEL) return v>=0;
  if (r.signal==SIG_OIL) return v>=-40 && v<=215;
  if (r.traceOnly() && r.signed16) return v>=0;
  return true;
}

// One read per tick. Overdue primary channels alternate with optional work,
// so a slow or unsupported PID cannot monopolize the engine connection.
struct IndividualPoll {
  uint32_t last[MAX_READS]={};
  uint16_t delayMs[MAX_READS]={};
  uint8_t nextPrimary=1, nextOptional=2;
  bool optionalTurn=false;

  bool due(size_t i,uint32_t now) const { return now-last[i]>=delayMs[i]; }

  int next(const EngineMap& map,uint32_t now,bool trace=false) const {
    if (map.reader!=Reader::Individual || map.count<2 || map.count>MAX_READS) return -1;
    const int first=nextPrimary;
    const int primary=due(first,now) ? first : due(1-first,now) ? 1-first : -1;
    if (primary>=0 && (!optionalTurn || (due(0,now) && due(1,now) &&
        now-last[first]>=1200U))) return primary;
    for (size_t n=0;n<map.count-2;++n) {
      size_t i=2+(nextOptional-2+n)%(map.count-2);
      if (due(i,now) && (trace || !map.reads[i].traceOnly())) return int(i);
    }
    return primary;
  }
  void finish(const EngineMap& map,size_t i,uint32_t now,bool ok) {
    last[i]=now;
    delayMs[i]=ok ? map.reads[i].periodMs : (i<2 ? 1500U : 30000U);
    optionalTurn=i<2;
    if (i<2) nextPrimary=1-i;
    else nextOptional=i+1<map.count ? uint8_t(i+1) : 2;
  }
};

}  // namespace crec
