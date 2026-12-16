#pragma once

#include <cstdint>
#include <cstdio>
#include <cstring>

namespace crec {

// Keep the setup AP independent of the MMI credentials. No writes on normal
// re-entry. Never start an open AP or advertise a password we failed to save.
template <class Store, class FillRandom>
bool loadPortalPassword(Store& store, FillRandom randomBytes, bool rotate, char (&out)[22]) {
  constexpr char key[] = "portal_key";
  uint8_t saved[8] = {};
  out[0] = '\0';
  if (rotate || !store.isKey(key)) {
    uint8_t fresh[sizeof(saved)];
    randomBytes(fresh, sizeof(fresh));
    if (store.putBytes(key, fresh, sizeof(fresh)) != sizeof(fresh) ||
        store.getBytes(key, saved, sizeof(saved)) != sizeof(saved) ||
        std::memcmp(saved, fresh, sizeof(saved)) != 0) return false;
  } else if (store.getBytes(key, saved, sizeof(saved)) != sizeof(saved)) {
    return false;
  }
  std::memcpy(out, "crec-", 5);
  for (size_t i = 0; i < sizeof(saved); ++i)
    std::snprintf(out + 5 + i * 2, 3, "%02X", static_cast<unsigned>(saved[i]));
  return true;
}

}  // namespace crec
