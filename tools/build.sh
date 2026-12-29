#!/bin/bash
# Builds the gauge's firmware with the Arduino IDE's compiler and keeps it as build/<version>/CURRENT-GAUGE_<version>.bin
# (and .elf, to read a crash with; neither goes into Git). Unlike a build in the Arduino IDE itself, the image doesn't
# hold this computer's folder names.   tools/build.sh
FQBN=esp32:esp32:esp32s3:UploadSpeed=921600,USBMode=hwcdc,CDCOnBoot=cdc,MSCOnBoot=default,DFUOnBoot=default,UploadMode=default,CPUFreq=240,FlashMode=qio,FlashSize=8M,PartitionScheme=default_8MB,DebugLevel=none,PSRAM=opi,LoopCore=1,EventsCore=1,EraseFlash=none,JTAGAdapter=default,ZigbeeMode=default     # as GAUGE_FQBN in the AstoCAN Config app's editor.py
set -eu
P=$(cd "$(dirname "$0")/.." && pwd); B=$P/build/cli; I=$P/Ultimate_Gauge_Board_AST_Animated_V2.ino
CLI=$(command -v arduino-cli || echo "/Applications/Arduino IDE.app/Contents/Resources/app/lib/backend/resources/arduino-cli")
MAP="-fmacro-prefix-map=$HOME=~"
ver=$(sed -n 's/^#define FW_VERSION_STR  *"\([^"]*\)".*/\1/p' "$I")
mkdir -p "$B"
"$CLI" compile --fqbn "$FQBN" --build-path "$B/build" --output-dir "$B/out" --warnings default \
  --build-property "compiler.c.extra_flags=$MAP" --build-property "compiler.cpp.extra_flags=$MAP" \
  --build-property "compiler.S.extra_flags=$MAP" "$P" > "$B/log.txt" 2>&1 || { grep -m20 error "$B/log.txt"; echo "Didn't compile: $B/log.txt"; exit 1; }
grep "^Sketch uses\|^Global" "$B/log.txt"
bin=$B/out/$(basename "$I").bin
grep -aq "ASTONGAUGE-FW:AstonGauge:$ver:" "$bin" || { echo "No firmware tag for \"$ver\" in the image"; exit 1; }
if grep -aqF "$HOME" "$bin"; then echo "WARNING: the image names $HOME"; fi
D=$P/build/$ver; mkdir -p "$D"
cp "$bin" "$D/CURRENT-GAUGE_$ver.bin"; cp "$B/out/$(basename "$I").elf" "$D/CURRENT-GAUGE_$ver.elf"
echo "Built $D/CURRENT-GAUGE_$ver.bin"
