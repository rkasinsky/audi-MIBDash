#!/usr/bin/env bash
set -euo pipefail

DIR="$(cd "$(dirname "$0")" && pwd)"
FQBN="esp32:esp32:nologo_esp32c3_super_mini:PartitionScheme=huge_app,CDCOnBoot=cdc"
BUILD_DIR="$DIR/build"

TEST_DIR="$(mktemp -d)"
trap 'rm -rf "$TEST_DIR"' EXIT

echo "[1/2] Running host protocol unit tests..."
c++ -std=c++17 -Wall -Wextra -Werror -I"$DIR" "$DIR/../tests/test_crec_protocol.cpp" -o "$TEST_DIR/test_crec_protocol"
"$TEST_DIR/test_crec_protocol"

echo "[2/2] Compiling ESP32-C3 Super Mini firmware ($FQBN)..."
arduino-cli compile --fqbn "$FQBN" --output-dir "$BUILD_DIR" "$DIR"
echo "Build OK -> $BUILD_DIR"
