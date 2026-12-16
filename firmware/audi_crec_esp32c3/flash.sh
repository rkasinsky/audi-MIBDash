#!/usr/bin/env bash
set -euo pipefail

DIR="$(cd "$(dirname "$0")" && pwd)"
FQBN="esp32:esp32:nologo_esp32c3_super_mini:PartitionScheme=huge_app,CDCOnBoot=cdc"
BUILD_DIR="$DIR/build"

PORT="${1:-}"
if [ -z "$PORT" ]; then
  PORTS=(/dev/cu.usbmodem*)
  if [ "${#PORTS[@]}" -eq 0 ] || [ ! -e "${PORTS[0]}" ]; then
    echo "ESP32-C3 USB-C port not found (/dev/cu.usbmodem*). Plug in the board or pass port as arg 1." >&2
    exit 1
  fi
  if [ "${#PORTS[@]}" -gt 1 ]; then
    echo "Multiple USB modem ports detected; pass the exact port explicitly:" >&2
    printf '  %s\n' "${PORTS[@]}" >&2
    exit 1
  fi
  PORT="${PORTS[0]}"
fi

if [ ! -e "$PORT" ]; then
  echo "Serial port not found: $PORT" >&2
  exit 1
fi

# A reused binary can still contain Wi-Fi credentials after secrets.h is removed.
"$DIR/build.sh"

echo "Flashing $PORT ($FQBN)..."
arduino-cli upload -p "$PORT" --fqbn "$FQBN" --input-dir "$BUILD_DIR" "$DIR"
echo "Done! Monitor logs with: arduino-cli monitor -p $PORT -c baudrate=115200"
