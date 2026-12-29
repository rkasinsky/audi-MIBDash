#pragma once

#include "crec_protocol.h"

namespace crec {

// A strict allow-list: no transport identifiers, credentials or raw adapter traffic.
static constexpr SignalIdx LOG_FIELDS[] = {
    SIG_SPD, SIG_RPM, SIG_GBX, SIG_TCU_TEMP, SIG_OIL,
    SIG_COOL, SIG_FUEL, SIG_KNK, SIG_BSTC, SIG_RAIL
};
static constexpr size_t LOG_COLUMNS = sizeof(LOG_FIELDS) / sizeof(LOG_FIELDS[0]);
static constexpr uint32_t LOG_WINDOW_MS = 420000U;
static constexpr uint32_t LOG_SEND_MS = 4000U;
static constexpr size_t LOG_ROWS = LOG_WINDOW_MS / 1000U;

// Already on 7E1/7E9 for the independent ATF reading. History only.
static constexpr const char* DRIVE_QUERY = "22210E1035103B";

// One measurement per transmission visit. Keep selector / profile / program
// as three separate nibbles for offline analysis, never in the display packet.
struct DriveObservation {
  uint16_t word = 0;
  uint32_t generation = 0;
  uint32_t at = 0;

  void clear() { word = 0; }
  bool accept(uint8_t selector, uint8_t profile, uint8_t program,
              uint32_t gen, uint32_t start, uint32_t end) {
    clear();
    if (end-start>1000U || selector>6 || (selector&1) || profile>2 || program>2)
      return false;
    word=0x1000U | (selector<<8) | (profile<<4) | program;
    generation=gen;
    at=start;
    return true;
  }
  bool captureGroup(const char* raw, uint32_t gen, uint32_t start, uint32_t end) {
    clear();
    uint8_t b[10];
    if (parseHexBytes(raw,"62210E",b,sizeof(b))!=sizeof(b) ||
        readU16(b,4)!=0x1035 || readU16(b,7)!=0x103B) return false;
    return accept(b[3],b[6],b[9],gen,start,end);
  }
  bool capture(const char* selector, const char* profile, const char* program,
               uint32_t gen, uint32_t start, uint32_t end) {
    clear();
    uint8_t a[4], b[4], c[4];
    if (end-start > 1000U ||
        parseHexBytes(selector,"62210E",a,sizeof(a)) != 4 ||
        parseHexBytes(profile,"621035",b,sizeof(b)) != 4 ||
        parseHexBytes(program,"62103B",c,sizeof(c))!=4) return false;
    return accept(a[3],b[3],c[3],gen,start,end);
  }
  uint16_t take(uint32_t now, uint32_t gen, bool ble) {
    const uint16_t result = ble && gen==generation && now-at<=2500U ? word : 0;
    clear();
    return result;
  }
};

struct LogSample {
  uint32_t ms;
  uint8_t page;
  uint8_t flags;
  DriverInputs inputs;
  uint16_t inputAgePlusOne;  // zero means unavailable, including after disconnect
  uint16_t drive;  // bit 12 distinguishes a valid 000 from missing
  int16_t values[LOG_COLUMNS];
  uint16_t ages[LOG_COLUMNS];  // UINT16_MAX means unavailable, including stale data
};

inline LogSample logSample(const MibBridge& bridge, uint32_t now, uint8_t page,
                           bool ble, bool wifi, bool confirmed) {
  LogSample s{};
  s.ms = now;
  s.page = page;
  s.flags = (ble ? 1 : 0) | (wifi ? 2 : 0) | (wifi && confirmed ? 4 : 0);
  for (size_t i = 0; i < LOG_COLUMNS; ++i) {
    s.ages[i] = UINT16_MAX;
    uint32_t age;
    int32_t value;
    if (ble && bridge.readSample(LOG_FIELDS[i], now, value, age) &&
        value >= INT16_MIN && value <= INT16_MAX && age < UINT16_MAX) {
      s.values[i] = static_cast<int16_t>(value);
      s.ages[i] = static_cast<uint16_t>(age);
    }
  }
  return s;
}

// One sample per time bucket, skipping missed buckets instead of inventing data.
struct LogClock {
  uint32_t next = 0;
  bool started = false;
  bool due(uint32_t now) {
    if (!started) {
      started = true;
      next = now;
    }
    if (static_cast<int32_t>(now - next) < 0) return false;
    next += ((now - next) / 1000U + 1U) * 1000U;
    return true;
  }
};

// Only the log task owns the ring and its reader. Extra slots keep the oldest
// sample intact during a transfer, without allocating a second copy of the log.
class History {
 public:
  static constexpr size_t Capacity = LOG_ROWS + LOG_SEND_MS / 1000U + 3;
  static constexpr size_t LineBytes = 156;
  // 17 prefix, ten signed values with four- or five-digit ages, drive and pair.
  static_assert(17 + 12 * LOG_COLUMNS + 4 + 4 + 10 < LineBytes, "log record must fit");
  static_assert(LOG_ROWS * (LineBytes - 1) + 2 * LineBytes <= 65536, "EspLog.java limit");

  void append(const LogSample& s) {
    rows_[next_] = s;
    next_ = (next_ + 1) % Capacity;
    if (used_ < LOG_ROWS) ++used_;
  }

  void expire(uint32_t now) {
    while (used_ && now - rows_[oldest()].ms >= LOG_WINDOW_MS) --used_;
  }

  struct Reader {
    size_t index, remaining, total;
    bool header, finished;
  };

  Reader snapshot(uint32_t now) {
    expire(now);
    return {oldest(), used_, used_, true, false};
  }

  // Every row starts with '[' so the GEM script retains the second line.
  size_t line(Reader& r, char* out, size_t cap) const {
    if (r.finished || cap < LineBytes) return 0;
    int n;
    if (r.header) {
      r.header = false;
      n = std::snprintf(out, cap,
          "[CREC4] rows=%u [ms,page,flags] value@age_ms spd,rpm,gbx,tcu,oil,cool,fuel,knk,bstc,rail,drive,inputs\n",
          unsigned(r.total));
    } else if (r.remaining) {
      const auto& s = rows_[r.index];
      if (s.page>5 || s.flags>7) return 0;
      n = std::snprintf(out, cap, "[%lu,%u,%u] ", static_cast<unsigned long>(s.ms),
                        unsigned(s.page), unsigned(s.flags));
      if (n <= 0 || size_t(n) >= cap) return 0;
      for (size_t i = 0; i < LOG_COLUMNS; ++i) {
        const char sep = ',';
        int len = s.ages[i] > SIGNAL_SPECS[LOG_FIELDS[i]].stale_ms
            ? std::snprintf(out+n, cap-n, "-%c", sep)
            : std::snprintf(out+n, cap-n, "%d@%u%c", int(s.values[i]), unsigned(s.ages[i]), sep);
        if (len <= 0 || size_t(len) >= cap-n) return 0;
        n += len;
      }
      const int suffix = (s.drive & 0x1000U)
          ? std::snprintf(out+n,cap-n,"%03X,",unsigned(s.drive & 0xFFFU))
          : std::snprintf(out+n,cap-n,"-,");
      if (suffix <= 0 || size_t(suffix) >= cap-n) return 0;
      n += suffix;
      const int pair = s.inputAgePlusOne && s.inputAgePlusOne<=DriverInputs::TTL_MS+1U
          ? std::snprintf(out+n,cap-n,"%02X%02X@%u\n",unsigned(s.inputs.pedal),
                          unsigned(s.inputs.throttle),unsigned(s.inputAgePlusOne-1))
          : std::snprintf(out+n,cap-n,"-\n");
      if (pair<=0 || size_t(pair)>=cap-n) return 0;
      n+=pair;
      r.index = (r.index + 1) % Capacity;
      --r.remaining;
    } else {
      r.finished = true;
      n = std::snprintf(out, cap, "[END] rows=%u\n", unsigned(r.total));
    }
    return n > 0 && size_t(n) < cap ? size_t(n) : 0;
  }

 private:
  size_t oldest() const { return (next_ + Capacity - used_) % Capacity; }
  LogSample rows_[Capacity];
  size_t next_ = 0;
  size_t used_ = 0;
};
static_assert(sizeof(History) <= 22 * 1024, "keep ring memory bounded");
}  // namespace crec
