#!/usr/bin/env bash
# Generate both README animations with the simulator built by tools/test-mmi.sh.
set -euo pipefail
cd "$(dirname "$0")/../.."
sim=upstream/MIBDash/mmi/sim/out/MIBDash_Symulator
jar="$sim/MIBDash_Symulator.jar"
data=mnt/persist/mibdash
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
mkdir -p "$tmp"/{classes,screen,full,root/tmp} "$tmp/root/$data" docs/screens
for asset in font.bin skin{0,1,2}.yuv.gz; do
    cp "$sim/dane/$data/$asset" "$tmp/root/$data/"
done
javac -encoding UTF-8 -cp "$jar" -d "$tmp/classes" tools/preview/{Cluster,Tour}.java
java -Djava.awt.headless=true -Dmibdash.root="$tmp/root" -cp "$tmp/classes:$jar" local.mibdash.Tour "$tmp"
# A single palette keeps the dark dial faces and small type stable throughout.
encode() {
    local input="$tmp/$1/%04d.png" output="$tmp/$2"
    ffmpeg -v error -framerate 20 -i "$input" -vf 'palettegen=reserve_transparent=1' \
        -frames:v 1 -update 1 "$output-palette.png"
    ffmpeg -v error -framerate 20 -i "$input" -i "$output-palette.png" \
        -filter_complex 'paletteuse=dither=none:diff_mode=rectangle' \
        -map_metadata -1 -loop 0 "$output.gif"
}
encode full cluster
encode screen tour
ffmpeg -v error -i "$tmp/cluster.gif" -frames:v 1 -update 1 "$tmp/cluster.png"
cp "$tmp/cluster.gif" "$tmp/cluster.png" "$tmp/tour.gif" docs/screens/
