#pragma once

#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace crec {

// Must stay strictly above Samsung web_ble.js tripId (~219_450_000 in Dec 2026)
// and within signed 32-bit int (Trip.java uses Integer.parseInt).
static constexpr int32_t TRIP_ID_BASE = 300000000;

// Must stay strictly above Samsung Date.now() (~1.797e12 in Dec 2026) so ESP32
// can take over a live MMI session even without rebooting MMI.
static constexpr int64_t WIRE_SID_BASE = 2000000000000LL;

// Maximum time gap across which speed/fuel integration is allowed (matches speed stale limit).
static constexpr uint32_t SPEED_INTEGR_MAX_GAP_MS = 5000U;
static constexpr uint32_t FUEL_STALE_MS = 8000U;

// History and USB diagnostics only. Both sensors share one ECU response.
struct DriverInputs {
  uint8_t pedal, throttle;
  static constexpr uint32_t TTL_MS = 3000U;
  static unsigned tenthsPct(uint8_t raw) { return (unsigned(raw)*1000U+127U)/255U; }
};

enum SignalIdx : uint8_t {
  SIG_OIL = 0,
  SIG_COOL,
  SIG_GBX,
  SIG_BST,
  SIG_BSTC,
  SIG_RPM,
  SIG_SPD,
  SIG_IAT,
  SIG_IAT2,
  SIG_VOLT,
  SIG_FUEL,
  SIG_DIFF,
  SIG_KNK,
  SIG_AIRP,
  SIG_AIRT,
  SIG_RAIL,
  SIG_LAMBDA,
  SIG_K1, SIG_K2, SIG_K3, SIG_K4, SIG_K5, SIG_K6,
  SIG_TCU_TEMP,
  SIG_LAMBDA2, SIG_LAMBDA_REQ, SIG_BOOST_REQ,
  SIG_LEVEL, SIG_LEVEL_MAX, SIG_CLUTCH, SIG_AIR_LOW,
  SIG_COUNT
};

struct SignalSpec {
  const char* key;
  uint32_t stale_ms;
};

static constexpr SignalSpec SIGNAL_SPECS[SIG_COUNT] = {
    {"oil", 15000},   // degC (floor)
    {"cool", 15000},  // degC (floor)
    {"gbx", 22000},   // degC (floor)
    {"bst", 3000},    // tenths of bar (round)
    {"bstc", 3000},   // hundredths of bar (round)
    {"rpm", 3000},    // rpm (round)
    {"spd", 3000},    // km/h (round)
    {"iat", 8000},    // degC (floor)
    {"iat2", 8000},   // degC (floor)
    {"volt", 25000},  // hundredths of volt (round)
    {"fuel", 8000},   // tenths of l/h (round)
    {"diff", 40000},  // degC (floor)
    {"knk", 4000},    // tenths of deg, negative (round)
    {"airp", 40000},  // tenths of bar (round)
    {"airt", 50000},  // degC (floor)
    {"rail", 4000},   // bar (round)
    {"lam", 3000},    // wideband sensor 1, lambda x 1000
    // Current cylinder retard in tenths of a degree from the same request as knk.
    {"k1", 4000}, {"k2", 4000}, {"k3", 4000},
    {"k4", 4000}, {"k5", 4000}, {"k6", 4000},
    {"tcu", 22000},   // gearbox electronics, independent of fluid temperature
    {"lam2", 3000}, {"lreq", 3000}, {"breq", 3000},
    {"lvl", 15000}, {"lvlmax", 15000}, {"clutch", 3000}, {"airlow", 45000},
};

static inline void appendFmt(char* buf, size_t cap, size_t& pos, const char* fmt, ...) {
  if (pos >= cap) return;
  va_list args;
  va_start(args, fmt);
  int w = std::vsnprintf(buf + pos, cap - pos, fmt, args);
  va_end(args);
  if (w > 0) {
    size_t uw = static_cast<size_t>(w);
    pos += (uw < cap - pos) ? uw : (cap - pos - 1);
  }
}

static inline int hexNibble(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

static inline uint16_t readU16(const uint8_t* b, size_t off) {
  return (static_cast<uint16_t>(b[off]) << 8) | static_cast<uint16_t>(b[off + 1]);
}

static inline int16_t readI16(const uint8_t* b, size_t off) {
  return static_cast<int16_t>(readU16(b, off));
}

// Safe elapsed check immune to 1-ms ordering races (e.g. nowMs captured before startedMs)
static inline bool isElapsedAtLeast(uint32_t nowMs, uint32_t startedMs, uint32_t durationMs) {
  int32_t diff = static_cast<int32_t>(nowMs - startedMs);
  return diff >= 0 && static_cast<uint32_t>(diff) >= durationMs;
}

// Compute remaining time in [0, maxWaitMs] before deadlineMs (minus reserveMs).
static inline uint32_t remainingBudgetMs(uint32_t nowMs, uint32_t deadlineMs,
                                         uint32_t reserveMs, uint32_t maxWaitMs) {
  int32_t rem = static_cast<int32_t>(deadlineMs - nowMs);
  if (rem <= static_cast<int32_t>(reserveMs)) return 0;
  uint32_t avail = static_cast<uint32_t>(rem - static_cast<int32_t>(reserveMs));
  return avail < maxWaitMs ? avail : maxWaitMs;
}

// A command can be echoed until ATE0 takes effect. Do not treat an OK
// mixed with a previous response as confirmation of an address change.
static inline bool isAtOkReply(const char* raw, const char* command = "ATE0") {
  if (!raw || !command) return false;
  bool echo = false, ok = false;
  while (*raw) {
    char line[64];
    size_t n = 0;
    while (*raw && *raw != '\r' && *raw != '\n') {
      char c = *raw++;
      if (c == ' ' || c == '\t' || c == '>') continue;
      if (n + 1 >= sizeof(line)) return false;
      line[n++] = (c >= 'a' && c <= 'z') ? c - 'a' + 'A' : c;
    }
    while (*raw == '\r' || *raw == '\n') ++raw;
    if (!n) continue;
    if (ok) return false;
    line[n] = '\0';
    if (std::strcmp(line, "OK") == 0) {
      ok = true;
      continue;
    }
    if (echo) return false;
    echo = true;
    size_t pos = 0;
    for (const char* q = command; *q; ++q) {
      if (*q == ' ' || *q == '\t') continue;
      if (pos >= n || line[pos++] != *q) return false;
    }
    if (pos != n) return false;
  }
  return ok;
}

// Validate ATZ reset reply: must contain ELM/VLINK/VGATE banner and no "?" / "ERROR".
static inline bool isAtzReply(const char* raw) {
  if (!raw) return false;
  char up[128];
  size_t len = 0;
  for (const char* p = raw; *p && len + 1 < sizeof(up); ++p) {
    char c = *p;
    if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    up[len++] = c;
  }
  up[len] = '\0';
  if (len == 0 || std::strstr(up, "?") != nullptr || std::strstr(up, "ERROR") != nullptr) {
    return false;
  }
  return std::strstr(up, "ELM") != nullptr || std::strstr(up, "VLINK") != nullptr ||
         std::strstr(up, "VGATE") != nullptr || std::strstr(up, "STN") != nullptr;
}

// Strict ISO-TP / ELM327 hex response parser (ATH0 mode).
// Rules:
//  - Independent single-frame hex lines are NEVER concatenated. If multiple
//    hex responses appear (ambiguous/corrupted), the measurement is rejected.
//  - Multi-frame ISO-TP lines (0:..., 1:...) are concatenated strictly in order
//    starting at 0:, validated against any 3-nibble length header, and never
//    mixed with bare single-frame lines.
//  - Response MUST start with expectedPrefix at index 0 (no arbitrary substring match).
//  - Odd nibbles, line/buffer truncation, or short payloads are rejected.
static inline size_t parseHexBytes(const char* raw, const char* expectedPrefix,
                                   uint8_t* out, size_t outCap) {
  if (!raw || !expectedPrefix || !out || outCap == 0) return 0;
  const size_t prefLen = std::strlen(expectedPrefix);
  if (prefLen == 0 || (prefLen % 2) != 0) return 0;

  char multiBuf[256];
  size_t multiLen = 0;
  int expectedLen = -1;
  int expectedSeq = -1;
  bool hasMulti = false;

  char singleBuf[128];
  size_t singleLen = 0;
  int singleCandidates = 0;

  const char* p = raw;
  while (*p) {
    char line[128];
    size_t lineLen = 0;
    bool lineOverflow = false;
    while (*p && *p != '\r' && *p != '\n') {
      char c = *p++;
      if (c != ' ' && c != '\t' && c != '>') {
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
        if (lineLen + 1 < sizeof(line)) {
          line[lineLen++] = c;
        } else {
          lineOverflow = true;
        }
      }
    }
    while (*p == '\r' || *p == '\n') p++;
    if (lineOverflow) return 0;
    if (lineLen == 0) continue;
    line[lineLen] = '\0';

    // UDS 0x22 may report pending before a positive 0x62 response in
    // the same ELM exchange. Only skip an exact, leading 0x7F 0x22 0x78.
    // With no final payload we still return zero at the end of the loop.
    if (expectedPrefix[0]=='6' && expectedPrefix[1]=='2' &&
        !hasMulti && expectedLen<0 && singleCandidates==0 &&
        std::strcmp(line,"7F2278")==0) continue;

    // Explicit ELM error / status tokens invalidate or are skipped cleanly
    if (std::strcmp(line, "SEARCHING...") == 0) continue;
    if (std::strcmp(line, "NODATA") == 0 || std::strcmp(line, "STOPPED") == 0 ||
        std::strcmp(line, "CANERROR") == 0 || std::strcmp(line, "BUSINIT:ERROR") == 0 ||
        std::strcmp(line, "?") == 0 || std::strstr(line, "ERROR") != nullptr) {
      return 0;
    }

    // Check multi-frame line: ^[0-9A-F]:[0-9A-F]+$
    if (lineLen >= 3 && line[1] == ':' && hexNibble(line[0]) >= 0) {
      for (size_t i = 2; i < lineLen; ++i) {
        if (hexNibble(line[i]) < 0) return 0;
      }
      if (singleCandidates > 0) return 0;  // cannot mix single-frame and multi-frame
      // Padding may finish the last frame, never begin another frame.
      if (expectedLen >= 0 && multiLen >= static_cast<size_t>(expectedLen) * 2) return 0;
      int seq = hexNibble(line[0]);
      if (expectedSeq < 0) {
        if (seq != 0) return 0;
        expectedSeq = 1;
      } else {
        if (seq != (expectedSeq & 0x0F)) return 0;
        expectedSeq = (expectedSeq + 1) & 0x0F;
      }
      size_t payloadLen = lineLen - 2;
      // Each ISO-TP CAN frame carries whole bytes (even hex nibble count).
      if (payloadLen == 0 || (payloadLen % 2) != 0) return 0;
      if (multiLen + payloadLen >= sizeof(multiBuf)) return 0;
      std::memcpy(multiBuf + multiLen, line + 2, payloadLen);
      multiLen += payloadLen;
      hasMulti = true;
      continue;
    }

    // Check pure hex line
    bool pureHex = true;
    for (size_t i = 0; i < lineLen; ++i) {
      if (hexNibble(line[i]) < 0) {
        pureHex = false;
        break;
      }
    }
    if (!pureHex) continue;

    // 3-nibble ISO-TP total byte length header (e.g. "019" = 25 bytes)
    if (lineLen == 3) {
      if (hasMulti || expectedLen >= 0 || singleCandidates > 0) return 0;
      expectedLen = (hexNibble(line[0]) << 8) | (hexNibble(line[1]) << 4) | hexNibble(line[2]);
      expectedSeq = -1;
      continue;
    }

    // Bare hex payload line (single-frame): cannot follow multi-frame or length header
    if (hasMulti || expectedLen >= 0) return 0;
    if ((lineLen % 2) != 0) return 0;
    singleCandidates++;
    if (singleCandidates > 1) return 0;  // ambiguous multiple independent responses!
    if (lineLen >= sizeof(singleBuf)) return 0;
    std::memcpy(singleBuf, line, lineLen);
    singleLen = lineLen;
    singleBuf[singleLen] = '\0';
  }

  const char* payload = nullptr;
  size_t hexLen = 0;
  if (hasMulti) {
    multiBuf[multiLen] = '\0';
    payload = multiBuf;
    hexLen = multiLen;
    if (expectedLen >= 0) {
      const size_t needHex = static_cast<size_t>(expectedLen) * 2;
      if (hexLen < needHex) return 0;  // truncated multi-frame response
      hexLen = needHex;
    }
  } else if (singleCandidates == 1) {
    payload = singleBuf;
    hexLen = singleLen;
  } else {
    return 0;
  }

  if (hexLen < prefLen || (hexLen % 2) != 0) return 0;
  if (std::strncmp(payload, expectedPrefix, prefLen) != 0) return 0;

  const size_t nBytes = hexLen / 2;
  if (nBytes > outCap) return 0;
  for (size_t i = 0; i < nBytes; ++i) {
    int hi = hexNibble(payload[i * 2]);
    int lo = hexNibble(payload[i * 2 + 1]);
    if (hi < 0 || lo < 0) return 0;
    out[i] = static_cast<uint8_t>((hi << 4) | lo);
  }
  return nBytes;
}

// Decoders for Audi A6 C7.5 3.0 TFSI CREC Stage 2 (calibrated 1:1 with OBDeleven)
static inline bool decodeMode01Rpm(const char* raw, int32_t& rpmOut) {
  uint8_t b[16];
  if (parseHexBytes(raw, "410C", b, sizeof(b)) != 4) return false;
  rpmOut = static_cast<int32_t>(std::lround(readU16(b, 2) / 4.0));
  return true;
}

static inline bool decodeMode01Speed(const char* raw, int32_t& kmhOut) {
  uint8_t b[16];
  if (parseHexBytes(raw, "410D", b, sizeof(b)) != 3) return false;
  kmhOut = b[2];
  return true;
}

static inline bool decodeMode01Coolant(const char* raw, int32_t& degCOut) {
  uint8_t b[16];
  if (parseHexBytes(raw, "4105", b, sizeof(b)) != 3) return false;
  degCOut = static_cast<int32_t>(b[2]) - 40;
  return true;
}

static inline bool decodeMode01Baro(const char* raw, float& kpaOut) {
  uint8_t b[16];
  if (parseHexBytes(raw, "4133", b, sizeof(b)) != 3) return false;
  // Neither endpoint is a usable ambient-pressure reference for this car.
  if (b[2] == 0 || b[2] == 0xFF) return false;
  kpaOut = static_cast<float>(b[2]);
  return true;
}

// SAE J1979 Mode 01 wideband lambda and commanded lambda.
static inline int32_t lambdaMilli(uint16_t raw) {
  // The cluster rounds thousandths to hundredths. Do not round a value
  // just below a half-cent up to a false tie in that second conversion.
  const int32_t scaled = static_cast<int32_t>(raw) * 1000;
  int32_t milli = (scaled + 16384) / 32768;
  if (milli % 10 == 5 && scaled < milli * 32768) --milli;
  return milli;
}

static inline bool decodeLambdaMilli(const char* raw, int32_t& milli) {
  uint8_t bytes[6];
  if (parseHexBytes(raw, "4134", bytes, sizeof(bytes)) != sizeof(bytes)) return false;
  milli = lambdaMilli(readU16(bytes, 2));
  return milli > 0 && milli <= 2000;
}

static inline bool decodeMode01VoltageCentiV(const char* raw, int32_t& centiVOut) {
  uint8_t b[16];
  if (parseHexBytes(raw, "4142", b, sizeof(b)) != 4) return false;
  // PID 0x42 returns millivolts (u16). MIBDash expects hundredths of a volt.
  centiVOut = static_cast<int32_t>(std::lround(readU16(b, 2) / 10.0));
  return true;
}

static inline bool decodeMode01FuelRailBar(const char* raw, int32_t& barOut) {
  uint8_t b[16];
  if (parseHexBytes(raw, "4123", b, sizeof(b)) != 4) return false;
  barOut = static_cast<int32_t>(std::lround(readU16(b, 2) * 0.1));
  return true;
}

static inline bool decodeUdsMapKpa(const char* raw, float& mapKpaOut) {
  uint8_t b[16];
  // Older recordings also read upstream pressure (2029) in the same
  // request. Only 202A is the measured MAP, never use 2029 as a target.
  const size_t n = parseHexBytes(raw, "62202A", b, sizeof(b));
  if (n != 5 && !(n == 9 && readU16(b,5) == 0x2029)) return false;
  mapKpaOut = readU16(b, 3) * 0.1f;
  return true;
}

static inline bool decodeUdsOilTempC(const char* raw, float& oilCOut) {
  uint8_t b[16];
  if (parseHexBytes(raw, "62202F", b, sizeof(b)) != 5) return false;
  oilCOut = readU16(b, 3) * 0.1f - 273.15f;
  return true;
}

// F477 has a presence mask followed by four sensor slots. A missing
// bank must not become a plausible temperature from an unused slot.
static inline void readIntake(const uint8_t* data, int32_t& b1, int32_t& b2) {
  b1 = (data[0] & 1) ? data[1] - 40 : INT32_MIN;
  b2 = (data[0] & 4) ? data[3] - 40 : INT32_MIN;
}

static inline bool decodeUdsIatBanks(const char* raw, int32_t& b1, int32_t& b2) {
  uint8_t b[8];
  if (parseHexBytes(raw, "62F477", b, sizeof(b)) != sizeof(b)) return false;
  readIntake(b+3, b1, b2);
  return b1 != INT32_MIN || b2 != INT32_MIN;
}

static inline bool decodeFuelClph(const char* raw, int32_t& clph) {
  uint8_t b[5];
  if (parseHexBytes(raw, "62204C", b, sizeof(b)) != sizeof(b)) return false;
  clph = readU16(b, 3);
  return true;
}

// Multi-DID knock retard 22 200A 200B 200C 200D 200E 200F -> worst tenths of deg (<= 0)
static inline bool decodeUdsKnockWorstDeciDeg(const char* raw, int32_t& worstDeciDegOut,
                                                int32_t* cylinders = nullptr) {
  uint8_t b[64];
  if (parseHexBytes(raw, "62200A", b, sizeof(b)) != 25) return false;
  // Validate every DID before publishing any of the six corrections.
  for (int c = 0; c < 6; ++c) {
    if (readU16(b, 1 + c * 4) != 0x200A + c) return false;
  }
  int32_t worst = 0;
  for (int c = 0; c < 6; ++c) {
    const int32_t rawValue = readI16(b, 3 + c * 4);
    const int32_t magnitude = rawValue < 0 ? -rawValue : rawValue;
    const int32_t retard = -((magnitude + 5) / 10);
    if (cylinders) cylinders[c] = retard;
    if (retard < worst) worst = retard;
  }
  worstDeciDegOut = worst;
  return true;
}

// Block 02 on the tested DL501. Identify the channel by DID even when
// the fluid and controller happen to report the same temperature.
static constexpr const char* ATF_QUERY = "222104";
static constexpr const char* TCU_TEMP_QUERY = "220301";

static inline bool decodeUdsTcuModuleTempC(const char* raw, int32_t& out) {
  uint8_t bytes[4];
  if (parseHexBytes(raw, "620301", bytes, sizeof(bytes)) != sizeof(bytes)) return false;
  out = static_cast<int32_t>(bytes[3]) - 40;
  return true;
}

static inline bool decodeUdsTcuOilTempC(const char* raw, int32_t& out) {
  uint8_t bytes[4];
  if (parseHexBytes(raw, "622104", bytes, sizeof(bytes)) != sizeof(bytes)) return false;
  out = static_cast<int32_t>(bytes[3]) - 40;
  return true;
}

static inline bool decodeUdsSportdiffSensor(const char* raw, const char* prefix, int32_t& tempCOut) {
  uint8_t b[16];
  if (parseHexBytes(raw, prefix, b, sizeof(b)) != 4) return false;
  tempCOut = static_cast<int32_t>(b[3]) - 40;
  return true;
}

static inline bool decodeUdsAirAccDeciBar(const char* raw, int32_t& deciBarOut) {
  uint8_t b[16];
  if (parseHexBytes(raw, "622BAE", b, sizeof(b)) != 4) return false;
  deciBarOut = static_cast<int32_t>(std::lround(b[3] * 0.08f * 10.0f));
  return true;
}

static inline bool decodeUdsAirCompTempC(const char* raw, int32_t& tempCOut) {
  uint8_t b[16];
  if (parseHexBytes(raw, "622B84", b, sizeof(b)) != 4) return false;
  tempCOut = static_cast<int32_t>(b[3]) - 50;
  return true;
}

// Tracks live channels, TTL expiration, monotonic wire sessions/seq, and trip stats.
// Produces exact CMD1 and TRIP1 ASCII packets for MIBDash 1.3-crec-stage2.
class MibBridge {
 public:
  void begin(int64_t initialWireSid, int32_t initialTripId, const char* fwVersion,
             const char* deviceId = "esp32c3") {
    wireSid_ = initialWireSid;
    tripId_ = initialTripId;
    fwVersion_ = fwVersion ? fwVersion : "1.3-esp32c3";
    deviceId_ = (deviceId && deviceId[0] != '\0') ? deviceId : "esp32c3";
    seq_ = 0;
    lastKeyframeMs_ = 0;
    menuAnnounced_ = false;
    resetLiveSignals();
    resetTripAccumulator();
  }

  void startNewSession() {
    wireSid_++;
    seq_ = 0;
    lastKeyframeMs_ = 0;
    menuAnnounced_ = false;
    resetLiveSignals();
    // Do NOT zero trip distance/fuel across a short BLE reconnect; only break
    // integration anchors so no phantom distance/fuel is added during the outage.
    breakIntegrationGaps();
  }

  void breakIntegrationGaps() {
    hasSpeedSample_ = false;
    hasFuelSample_ = false;
    paired_ = false;
  }

  void updateIntake(int32_t first, int32_t second, uint32_t now) {
    if (first == INT32_MIN) invalidateSignal(SIG_IAT);
    else setSample(SIG_IAT, first, now);
    if (second == INT32_MIN) invalidateSignal(SIG_IAT2);
    else setSample(SIG_IAT2, second, now);
  }

  void setSample(SignalIdx idx, int32_t val, uint32_t nowMs) {
    if (idx >= SIG_COUNT) return;
    if ((idx == SIG_LEVEL || idx == SIG_LEVEL_MAX) && (val < 1 || val > 5)) {
      invalidateSignal(idx);
      return;
    }
    if ((idx == SIG_CLUTCH && (val < 0 || val > 1)) ||
        (idx == SIG_AIR_LOW && (val < 1 || val > 15))) {
      invalidateSignal(idx);
      return;
    }
    if (idx == SIG_FUEL) highwayDlph_ = -1;
    ch_[idx].active = true;
    ch_[idx].fresh = true;
    ch_[idx].invalidated = false;
    ch_[idx].value = val;
    ch_[idx].seenMs = nowMs;
  }

  uint32_t ageMs(SignalIdx idx, uint32_t now) const {
    return ch_[idx].active ? now - ch_[idx].seenMs : UINT32_MAX;
  }

  // Read without consuming the UDP sender's fresh/invalidated flags.
  bool readSample(SignalIdx idx, uint32_t now, int32_t& value, uint32_t& age) const {
    if (idx >= SIG_COUNT) return false;
    age = ageMs(idx, now);
    if (age > SIGNAL_SPECS[idx].stale_ms) return false;
    value = ch_[idx].value;
    return true;
  }

  unsigned fuelCoveragePct() const {
    if (tripTimeS_ <= 0.0) return 0;
    double ratio = tripFuelCoveredTimeS_ / tripTimeS_;
    if (tripDistM_ >= 50.0 && tripFuelCoveredDistM_ / tripDistM_ < ratio)
      ratio = tripFuelCoveredDistM_ / tripDistM_;
    return static_cast<unsigned>(ratio * 100.0 + 1e-6);
  }

  bool updateKnock(const char* raw, uint32_t nowMs) {
    int32_t worst = 0, cylinders[6];
    if (!decodeUdsKnockWorstDeciDeg(raw, worst, cylinders)) return false;
    setSample(SIG_KNK, worst, nowMs);
    for (int c = 0; c < 6; ++c) {
      setSample(static_cast<SignalIdx>(SIG_K1 + c), cylinders[c], nowMs);
    }
    return true;
  }

  void setOptional(SignalIdx idx, int32_t value, uint32_t now) {
    if (value==INT32_MIN) invalidateSignal(idx);
    else setSample(idx,value,now);
  }

  void invalidateLambda() { invalidateSignal(SIG_LAMBDA); }
  void clearSport() {
    invalidateLambda();
    invalidateSignal(SIG_LAMBDA2);
    invalidateSignal(SIG_LAMBDA_REQ);
    invalidateSignal(SIG_BOOST_REQ);
  }
  void invalidateTcuTemp() { invalidateSignal(SIG_TCU_TEMP); }

  void noteRpmMax(int32_t rpm) {
    if (!hasMaxRpm_ || rpm > maxRpm_) {
      hasMaxRpm_ = true;
      maxRpm_ = rpm;
    }
  }

  void noteBoostMaxDeciKpa(int32_t bstDeciKpa) {
    if (!hasMaxBst_ || bstDeciKpa > maxBstDeciKpa_) {
      hasMaxBst_ = true;
      maxBstDeciKpa_ = bstDeciKpa;
    }
  }

  void noteOilMax(int32_t oilC) {
    if (!hasMaxOil_ || oilC > maxOil_) {
      hasMaxOil_ = true;
      maxOil_ = oilC;
    }
  }

  void noteGbxMax(int32_t gbxC) {
    if (!hasMaxGbx_ || gbxC > maxGbx_) {
      hasMaxGbx_ = true;
      maxGbx_ = gbxC;
    }
  }

  // Integrate speed once, even if fuel is unavailable. The portion
  // eligible for averaging advances only when two new pairs bracket it.
  bool updateSpeed(int32_t kmh, uint32_t nowMs) {
    // The one-byte PID can saturate for a single sample. Preserve a
    // plausible progression to 255, never seed a trip with that sentinel.
    // The loose 50 km/h per second + 5 km/h allowance applies only to FF.
    if (kmh < 0 || kmh > 255) return false;
    if (kmh == 255) {
      const uint32_t gap = nowMs - lastSpeedSampleMs_;
      if (!hasSpeedSample_ || gap > SPEED_INTEGR_MAX_GAP_MS ||
          kmh - lastSpeedKmh_ > 5 + static_cast<int32_t>(gap / 20U)) return false;
    }
    if (!hasMaxV_ || kmh > maxV_) maxV_ = kmh;
    hasMaxV_ = true;
    if (hasSpeedSample_) {
      const uint32_t dt = nowMs - lastSpeedSampleMs_;
      if (dt <= SPEED_INTEGR_MAX_GAP_MS) {
        tripTimeS_ += dt / 1000.0;
        tripDistM_ += (lastSpeedKmh_ + kmh) * (dt / 7200.0);
      } else {
        paired_ = false;
      }
    }
    lastSpeedKmh_ = kmh;
    lastSpeedSampleMs_ = nowMs;
    hasSpeedSample_ = true;
    // A rejected point must not refresh the display, peak or integrator.
    setSample(SIG_SPD, kmh, nowMs);
    return true;
  }

  void updateFuelRate(double lph, uint32_t nowMs) {
    if (!hasSpeedSample_ || nowMs - lastSpeedSampleMs_ > 2400U) return;
    if (paired_ && lastSpeedSampleMs_ == pairMs_) return;
    const uint32_t dt = lastSpeedSampleMs_ - pairMs_;
    if (paired_ && dt <= SPEED_INTEGR_MAX_GAP_MS &&
        nowMs - lastFuelSampleMs_ <= SPEED_INTEGR_MAX_GAP_MS) {
      tripFuelCoveredTimeS_ += dt / 1000.0;
      tripFuelCoveredDistM_ += tripDistM_ - pairDistM_;
      tripFuelMl_ += (lastFuelLph_ + lph) * (dt / 7200.0);
    }
    paired_ = true;
    pairMs_ = lastSpeedSampleMs_;
    pairDistM_ = tripDistM_;
    lastFuelSampleMs_ = nowMs;
    lastFuelLph_ = lph;
    hasFuelSample_ = true;
  }

  bool updateMotion(int32_t kmh, double lph, uint32_t nowMs) {
    if (!updateSpeed(kmh, nowMs)) return false;
    updateFuelRate(lph, nowMs);
    return true;
  }

  // Expire stale sensors without refreshing seenMs.
  // Also breaks speed & fuel integration anchors once speed/fuel expire so a missed
  // poll without a physical BLE drop never integrates an unknown time interval.
  void expireStale(uint32_t nowMs) {
    for (int i = 0; i < SIG_COUNT; ++i) {
      if (ch_[i].active) {
        uint32_t age = nowMs - ch_[i].seenMs;
        if (age > SIGNAL_SPECS[i].stale_ms) {
          ch_[i].active = false;
          ch_[i].fresh = false;
          ch_[i].invalidated = true;
        }
      }
    }
    if (hasSpeedSample_ && (nowMs - lastSpeedSampleMs_) > SPEED_INTEGR_MAX_GAP_MS) {
      paired_ = false;
      hasSpeedSample_ = false;
    }
    if (hasFuelSample_ && (nowMs - lastFuelSampleMs_) > FUEL_STALE_MS) {
      paired_ = false;
      hasFuelSample_ = false;
    }
  }

  // Build disconnect packet that closes this session on MIBDash.
  size_t formatDisconnectPacket(char* buf, size_t cap) {
    resetLiveSignals();
    breakIntegrationGaps();
    seq_++;
    int n = std::snprintf(buf, cap, "CMD1 sid=%lld n=%ld src=%s full=1 disc=1",
                          static_cast<long long>(wireSid_), static_cast<long>(seq_), deviceId_);
    return (n > 0 && static_cast<size_t>(n) < cap) ? static_cast<size_t>(n) : 0;
  }

  // Retain 204C for history, trip integration and all non-HIGHWAY pages.
  void setMotionFuel(int32_t rawDlph, int32_t estimateDlph, uint32_t nowMs) {
    setSample(SIG_FUEL, rawDlph, nowMs);
    highwayDlph_ = estimateDlph;
  }

  // Build CMD1 packet if there are fresh samples, invalidations, or a 2s keyframe is due.
  // Returns length written to buf, or 0 if nothing to send.
  size_t buildCmd1(uint32_t nowMs, char* buf, size_t cap, bool highway = false) {
    expireStale(nowMs);

    bool anyFresh = false;
    bool anyInvalid = false;
    bool anyActive = false;
    for (int i = 0; i < SIG_COUNT; ++i) {
      if (ch_[i].fresh) anyFresh = true;
      if (ch_[i].invalidated) anyInvalid = true;
      if (ch_[i].active) anyActive = true;
    }

    const bool needFull =
        anyInvalid || (anyActive && (lastKeyframeMs_ == 0 || (nowMs - lastKeyframeMs_) >= 2000U));
    if (!anyFresh && !anyInvalid && !needFull) {
      return 0;
    }

    seq_++;
    size_t pos = 0;

    appendFmt(buf, cap, pos, "CMD1 sid=%lld n=%ld src=%s",
              static_cast<long long>(wireSid_), static_cast<long>(seq_), deviceId_);
    if (needFull) {
      appendFmt(buf, cap, pos, " full=1");
      lastKeyframeMs_ = nowMs;
    }
    if (!menuAnnounced_ || needFull) {
      appendFmt(buf, cap, pos, " fw=%s menu=on", fwVersion_);
      menuAnnounced_ = true;
    }

    int fieldsAdded = 0;
    for (int i = 0; i < SIG_COUNT; ++i) {
      // Keep the two optional fields atomic. Defer them to the next packet
      // if this keyframe would exceed the receiver's 512-byte buffer.
      if (i==SIG_LEVEL && cap-pos<36) break;
      if (i>=SIG_CLUTCH && cap-pos<20) break;
      const int32_t wireValue = highway && i==SIG_FUEL && highwayDlph_>=0
          ? highwayDlph_ : ch_[i].value;
      if (ch_[i].fresh) {
        uint32_t ageMs = nowMs - ch_[i].seenMs;
        if (ageMs > 0) {
          appendFmt(buf, cap, pos, " %s=%ld@%lu", SIGNAL_SPECS[i].key,
                    static_cast<long>(wireValue), static_cast<unsigned long>(ageMs));
        } else {
          appendFmt(buf, cap, pos, " %s=%ld", SIGNAL_SPECS[i].key,
                    static_cast<long>(wireValue));
        }
        ch_[i].fresh = false;
        ch_[i].invalidated = false;
        fieldsAdded++;
      } else if (needFull && ch_[i].active) {
        uint32_t ageMs = nowMs - ch_[i].seenMs;
        appendFmt(buf, cap, pos, " %s=%ld@%lu", SIGNAL_SPECS[i].key,
                  static_cast<long>(wireValue), static_cast<unsigned long>(ageMs));
        fieldsAdded++;
      } else if (ch_[i].invalidated) {
        appendFmt(buf, cap, pos, " %s=-", SIGNAL_SPECS[i].key);
        ch_[i].invalidated = false;
        fieldsAdded++;
      }
    }

    if (fieldsAdded == 0) return 0;
    return pos;
  }

  // Single queries can produce a new speed before fuel for that interval.
  // Wait briefly for the pair, but keep reporting distance if fuel drops out.
  bool tripReportDue(uint32_t nowMs, uint32_t lastReportMs) const {
    const uint32_t elapsed = nowMs - lastReportMs;
    const bool waiting = paired_ && hasSpeedSample_ && lastSpeedSampleMs_ != pairMs_;
    return elapsed >= (waiting ? 4000U : 1500U);
  }

  // Build TRIP1 packet when tripTime >= 1s. Returns 0 if not ready yet.
  // Legacy receivers only see fuel for a fully measured trip.
  size_t buildTrip1(char* buf, size_t cap) {
    if (tripTimeS_ < 1.0) return 0;

    int32_t distM = static_cast<int32_t>(std::lround(tripDistM_));
    int32_t timeS = static_cast<int32_t>(std::lround(tripTimeS_));

    size_t pos = 0;
    appendFmt(buf, cap, pos, "TRIP1 id=%ld src=%s sid=%lld dist=%ld time=%ld",
              static_cast<long>(tripId_), deviceId_, static_cast<long long>(wireSid_),
              static_cast<long>(distM), static_cast<long>(timeS));
    if (hasSufficientFuelCoverage()) {
      const long ml = std::lround(tripFuelMl_);
      if (tripFuelCoveredTimeS_ + 1e-6 >= tripTimeS_) {
        appendFmt(buf, cap, pos, " fuel=%ld", ml);
      } else if (ml > 0) {
        // Keep total distance intact. Older receivers ignore these fields
        // instead of dividing partial fuel by all kilometres.
        appendFmt(buf, cap, pos, " pml=%ld pdist=%ld", ml, std::lround(tripFuelCoveredDistM_));
      }
    }
    if (hasMaxV_) appendFmt(buf, cap, pos, " vmax=%ld", static_cast<long>(maxV_));
    if (hasMaxBst_) appendFmt(buf, cap, pos, " bst=%ld", static_cast<long>(maxBstDeciKpa_));
    if (hasMaxRpm_) appendFmt(buf, cap, pos, " rpm=%ld", static_cast<long>(maxRpm_));
    if (hasMaxOil_) appendFmt(buf, cap, pos, " oil=%ld", static_cast<long>(maxOil_));
    if (hasMaxGbx_) appendFmt(buf, cap, pos, " gbx=%ld", static_cast<long>(maxGbx_));
    return pos;
  }

  int64_t wireSid() const { return wireSid_; }
  int32_t tripId() const { return tripId_; }
  int32_t seq() const { return seq_; }

 private:
  struct Channel {
    bool active = false;
    bool fresh = false;
    bool invalidated = false;
    int32_t value = 0;
    uint32_t seenMs = 0;
  };

  void invalidateSignal(SignalIdx idx) {
    if (ch_[idx].active) {
      ch_[idx].active = false;
      ch_[idx].fresh = false;
      ch_[idx].invalidated = true;
    }
  }

  void resetLiveSignals() {
    highwayDlph_ = -1;
    for (int i = 0; i < SIG_COUNT; ++i) {
      ch_[i] = Channel{};
    }
  }

  void resetTripAccumulator() {
    tripDistM_ = 0.0;
    tripTimeS_ = 0.0;
    tripFuelMl_ = 0.0;
    tripFuelCoveredDistM_ = 0.0;
    tripFuelCoveredTimeS_ = 0.0;
    hasMaxV_ = false;
    hasMaxBst_ = false;
    hasMaxRpm_ = false;
    hasMaxOil_ = false;
    hasMaxGbx_ = false;
    breakIntegrationGaps();
  }

  bool hasSufficientFuelCoverage() const {
    if (tripTimeS_ <= 0.0) return false;
    if (tripFuelCoveredTimeS_ + 1e-6 < tripTimeS_ * 0.85) return false;
    if (tripDistM_ >= 50.0 && tripFuelCoveredDistM_ + 1e-6 < tripDistM_ * 0.85) return false;
    return true;
  }

  int32_t highwayDlph_ = -1;
  Channel ch_[SIG_COUNT];
  int64_t wireSid_ = WIRE_SID_BASE;
  int32_t tripId_ = TRIP_ID_BASE;
  int32_t seq_ = 0;
  uint32_t lastKeyframeMs_ = 0;
  const char* fwVersion_ = "1.3-esp32c3";
  const char* deviceId_ = "esp32c3";
  bool menuAnnounced_ = false;

  double tripDistM_ = 0.0;
  double tripTimeS_ = 0.0;
  double tripFuelMl_ = 0.0;
  double tripFuelCoveredDistM_ = 0.0;
  double tripFuelCoveredTimeS_ = 0.0;
  bool paired_ = false;
  uint32_t pairMs_ = 0;
  double pairDistM_ = 0;

  bool hasSpeedSample_ = false;
  int32_t lastSpeedKmh_ = 0;
  uint32_t lastSpeedSampleMs_ = 0;

  bool hasFuelSample_ = false;
  double lastFuelLph_ = 0.0;
  uint32_t lastFuelSampleMs_ = 0;

  bool hasMaxV_ = false;
  int32_t maxV_ = 0;
  bool hasMaxBst_ = false;
  int32_t maxBstDeciKpa_ = 0;
  bool hasMaxRpm_ = false;
  int32_t maxRpm_ = 0;
  bool hasMaxOil_ = false;
  int32_t maxOil_ = 0;
  bool hasMaxGbx_ = false;
  int32_t maxGbx_ = 0;
};

}  // namespace crec
