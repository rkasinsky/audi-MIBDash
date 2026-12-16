#!/bin/sh
# Use only the four rendering assets from a local MIBDash simulator build.
set -eu
root=$(CDPATH= cd "$(dirname "$0")/../.." && pwd)
sim="$root/upstream/MIBDash/mmi/sim/out/MIBDash_Symulator"
jar="$sim/MIBDash_Symulator.jar"
data=mnt/persist/mibdash
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
mkdir -p "$tmp/$data" "$tmp/tmp" "$root/docs/screens"
for asset in font.bin skin0.yuv.gz skin1.yuv.gz skin2.yuv.gz; do
    cp "$sim/dane/$data/$asset" "$tmp/$data/"
done
javac -cp "$jar" -d "$tmp" "$root/tools/preview/Render.java"
java -Djava.awt.headless=true -Dmibdash.root="$tmp" -cp "$tmp:$jar" local.mibdash.Render "$root/docs/screens"
