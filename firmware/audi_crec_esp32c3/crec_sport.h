#pragma once

#include "crec_protocol.h"

namespace crec {

// All four requests use the same physical Mode 01 engine header. PID 13
// and 1D use different oxygen sensor numbering. Never infer B2 from B1.
struct SportQuery {
  uint8_t pid[4] = {};
  uint8_t count = 0;
  bool uds = false;
  void add(uint8_t p) { if (p && count < 4) pid[count++] = p; }

  void command(char (&out)[19]) const {
    static const char digits[] = "0123456789ABCDEF";
    out[0]=uds ? '2' : '0';
    out[1]=uds ? '2' : '1';
    unsigned at=2;
    for (unsigned i=0; i<count; ++i) {
      if (uds) { out[at++]='F'; out[at++]='4'; }
      out[at++]=digits[pid[i] >> 4];
      out[at++]=digits[pid[i] & 15];
    }
    out[at]='\0';
  }
};

struct SportValues {
  int32_t bank1 = INT32_MIN;
  int32_t bank2 = INT32_MIN;
  int32_t lambdaTarget = INT32_MIN;
  int32_t boostTarget = INT32_MIN;
};

// PID 70 reports commanded absolute pressure A in 1/32 kPa. Subtract
// the same barometer used for measured BOOST before rounding to 0.01 bar.
static inline int32_t commandedBoost(const uint8_t* data, int32_t baroKpa) {
  if (!(data[0] & 1) || baroKpa <= 0 || baroKpa >= 255) return INT32_MIN;
  if ((data[0] & 4) && (data[9] & 3) == 3) return INT32_MIN;
  int32_t raw = readU16(data,1);
  if (!raw) return INT32_MIN;
  int32_t delta = raw - baroKpa * 32;
  return (delta + (delta < 0 ? -16 : 16)) / 32;
}

// Require all requested PIDs in order before publishing any field.
// Each optional field can still be unavailable in a well-formed response.
static inline bool decodeSport(const char* raw, const SportQuery& q, int32_t baroKpa,
                               SportValues& out) {
  uint8_t b[29];
  const size_t n = parseHexBytes(raw,q.uds ? "62F434" : "41",b,sizeof(b));
  if (!n || !q.count || q.count>4) return false;
  size_t at=1;
  SportValues v;
  for (unsigned i=0; i<q.count; ++i) {
    const uint8_t pid=q.pid[i];
    if (q.uds && (at>=n || b[at++]!=0xF4)) return false;
    if (at>=n || b[at++]!=pid) return false;
    const size_t size=pid==0x70 ? 10 : pid==0x44 ? 2 : 4;
    if (at+size>n) return false;
    if (pid==0x70) {
      v.boostTarget=commandedBoost(b+at,baroKpa);
    } else {
      int32_t ratio=lambdaMilli(readU16(b,at));
      if (ratio<=0) ratio=INT32_MIN;
      if (pid==0x34) v.bank1=ratio;
      else if (pid==0x36 || pid==0x38) v.bank2=ratio;
      else if (pid==0x44) v.lambdaTarget=ratio;
      else return false;
    }
    at+=size;
  }
  if (at!=n) return false;
  out=v;
  return true;
}

// Discover one channel per spare turn. Combine working PIDs with B1 in
// steady state. Adapters rejecting multi-PID requests retain single reads.
struct SportPoll {
  uint8_t bankPid = 0;
  bool mapped = false;
  bool initialBanks = false;
  bool noBoostTarget = false;
  bool try1D = false;
  bool grouped = true;
  bool useUds = false;

  // Do not permanently downgrade a proven working group after a transient
  // error. Try the other format after two consecutive failures and put a
  // bound on how long an individual-only session can stay in fallback.
  bool proven = false;
  bool retry = false;
  uint32_t rejectedAt = 0;

  void acceptGroup() {
    proven = true;
    retry = false;
  }

  void rejectGroup(uint32_t now) {
    if (proven && !retry) {
      retry = true;
      return;
    }
    retry = proven = false;
    if (useUds) {
      grouped = false;
      rejectedAt = now;
    } else {
      useUds = true;
    }
  }

  void checkRecovery(uint32_t now) {
    if (!grouped && now - rejectedAt >= 60000U) {
      grouped = true;
      useUds = false;
    }
  }

  bool available[3] = {};
  uint32_t next[3] = {};
  uint8_t cursor = 0;

  uint8_t optionalPid(unsigned i) const {
    if (i==0) return mapped ? bankPid : try1D ? 0x1D : 0x13;
    return i==1 ? 0x44 : 0x70;
  }

  // Probe the sensor map first, then try both measured banks and PID 44
  // together. A rejected probe falls back to normal per-channel discovery.
  SportQuery bankProbe() {
    initialBanks=false;
    SportQuery q;
    q.add(0x34);
    q.add(bankPid);
    q.add(0x44);
    return q;
  }

  SportQuery primary() const {
    SportQuery q;
    q.add(0x34);
    if (grouped) {
      for (unsigned i=0;i<3;i++) if (available[i]) q.add(optionalPid(i));
    }
    q.uds=useUds && q.count>1;
    return q;
  }

  uint8_t spare(uint32_t now, bool baroReady = true) const {
    for (unsigned offset=0;offset<3;offset++) {
      const unsigned i=(cursor+offset)%3;
      if (grouped && available[i]) continue;
      // Waiting for BARO is not evidence that PID 70 is unsupported.
      if (i==2 && (noBoostTarget || !baroReady)) continue;
      if (next[i] && static_cast<int32_t>(now-next[i])<0) continue;
      if (optionalPid(i)) return optionalPid(i);
    }
    return 0;
  }

  void record(uint8_t pid, const char* reply, bool valid, uint32_t now) {
    unsigned i=pid==0x70 ? 2 : pid==0x44 ? 1 : 0;
    cursor=(i+1)%3;
    if (pid==0x13 || pid==0x1D) {
      uint8_t b[3];
      const char* prefix=pid==0x13 ? "4113" : "411D";
      if (parseHexBytes(reply,prefix,b,sizeof(b))==3 && (b[2]&1)) {
        mapped=true;
        const uint8_t mask=pid==0x13 ? 0x10 : 0x04;
        bankPid=(b[2]&mask) ? (pid==0x13 ? 0x38 : 0x36) : 0;
        initialBanks=bankPid && !next[1] && grouped;
      } else {
        try1D=pid==0x13;
        if (!try1D) next[0]=now+60000U;
      }
      return;
    }
    // The presence of PID 70 alone does not imply a commanded pressure.
    // Cache only a complete, explicit negative support mask for this session.
    if (pid==0x70 && !valid && reply) {
      uint8_t b[12];
      if (parseHexBytes(reply,"4170",b,sizeof(b))==sizeof(b) && !(b[2]&1))
        noBoostTarget=true;
    }
    available[i]=valid;
    next[i]=now+(valid ? 1400U : 60000U);
  }
};

}  // namespace crec
