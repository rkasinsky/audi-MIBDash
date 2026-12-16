#pragma once

#include <cstdint>
#include <cstdio>

namespace crec {

// A copyable snapshot. Only fixed firmware labels may be used for phase.
struct PortalStatus {
  const char* phase = "idle";
  bool initialized = false;
  uint32_t generation = 0;
  int32_t rpm = -1;
  uint32_t measuredMs = 0;

  void transition(const char* next) {
    phase = next;
    initialized = false;
    rpm = -1;
  }

  void record(uint32_t gen, int32_t value, uint32_t now) {
    phase = "connected";
    initialized = true;
    generation = gen;
    rpm = value;
    measuredMs = now;
  }

  void json(char* out, size_t cap, bool ready, uint32_t gen, uint32_t now) const {
    bool connected = initialized && ready && gen == generation;
    const char* label = initialized && !connected ? "lost" : phase;
    uint32_t age = now - measuredMs;
    char value[16] = "null";
    if (connected && rpm >= 0 && age < 2000U) {
      std::snprintf(value, sizeof(value), "%ld", static_cast<long>(rpm));
    }
    std::snprintf(out, cap, "{\"state\":\"%s\",\"rpm\":%s}", label, value);
  }
};

}  // namespace crec
