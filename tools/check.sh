#!/usr/bin/env bash
# Desktop checks only. No serial ports or vehicle connections.
set -euo pipefail
cd "$(dirname "$0")/.."
temp=$(mktemp -d)
trap 'rm -rf "$temp"' EXIT
c++ -std=c++17 -Wall -Wextra -Werror -Ifirmware/audi_crec_esp32c3 \
  firmware/tests/test_crec_protocol.cpp -o "$temp/protocol"
"$temp/protocol"
c++ -std=c++17 -Wall -Wextra -Werror -Ifirmware/audi_crec_esp32c3 \
  firmware/tests/test_engine_profiles.cpp -o "$temp/profiles"
"$temp/profiles"
c++ -std=c++17 -Wall -Wextra -Werror -Ifirmware/audi_crec_esp32c3 \
  firmware/tests/test_history.cpp -o "$temp/history"
"$temp/history"
node firmware/tests/test_portal.mjs
python3 -B -m unittest discover -s tools/tests
for script in firmware/audi_crec_esp32c3/*.sh tools/*.sh tools/preview/*.sh; do
  bash -n "$script"
done
