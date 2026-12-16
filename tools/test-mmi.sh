#!/usr/bin/env bash
# P6 points to font.bin and the three licensed/generated skin files.
set -euo pipefail
: "${P6:?Set P6 to the folder containing the simulator assets}"
P6=$(cd "$P6" && pwd)
export P6
cd "$(dirname "$0")/.."
mmi=upstream/MIBDash/mmi
test -s "$mmi/build/ClusterMapProbe.jar"
for asset in font.bin skin0.yuv.gz skin1.yuv.gz skin2.yuv.gz; do
  test -s "$P6/$asset" || { echo "Missing $asset" >&2; exit 1; }
done
sh "$mmi/sim/build_sim.sh"
temp=$(mktemp -d)
trap 'rm -rf "$temp"' EXIT
sim="$mmi/sim/out/MIBDash_Symulator"
cp="$mmi/build/ClusterMapProbe.jar:$sim/MIBDash_Symulator.jar:$temp"
javac -encoding UTF-8 -cp "$cp" -d "$temp" "$mmi"/sim/tests/*.java
for test in "$mmi"/sim/tests/*Test.java; do
  suite=$(basename "$test" .java)
  cp -R "$sim/dane" "$temp/$suite"
  java -ea -Xverify:all -Dmibdash.root="$temp/$suite" -cp "$cp" "local.mibdash.$suite"
done
