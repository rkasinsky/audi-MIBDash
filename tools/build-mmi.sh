#!/usr/bin/env bash
# A separate checkout keeps any existing upstream working copy intact.
set -euo pipefail
cd "$(dirname "$0")/.."
base=ae48d86153704f53910bdff5484cee1267a16699
src=upstream/MIBDash
if [[ -e "$src" || -L "$src" ]]; then
  echo "Existing $src left intact. Run this script in a fresh project checkout." >&2
  exit 1
fi
git init -q "$src"
git -C "$src" fetch -q --depth=1 https://github.com/L0r3kp/MIBDash.git "$base"
git -C "$src" checkout -q --detach "$base"
git -C "$src" apply --check ../../patches/crec-allroad.patch
git -C "$src" apply ../../patches/crec-allroad.patch
sh "$src/mmi/build.sh"
