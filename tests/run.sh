#!/bin/bash
# The gauge's tests, on the computer: no gauge needed. Everything they make goes to build/tests/ (not in Git).
#   tests/run.sh                        all of them, side by side
#   tests/run.sh screens|bridge|wifi    one group
#
#   screens  the sketch itself (sim/build.py) in node: buttons, boxes, warnings, graphs, restart log. Needs emcc, node
#   bridge   Bridge.h against the AstoCAN Config app's own code, with stand-in devices on the bus. Needs that project
#            (~/Documents/AstoCANConfig, or set ASTOCAN)
#   wifi     GaugeWifi.h and WifiHome.h against a simulated router, 100 times as fast
# Needs a Mac (the bridge's stand-in devices use its SHA-256). The radio, the display's timing and the car aren't tested.
P=$(cd "$(dirname "$0")/.." && pwd); T=$P/tests; O=$P/build/tests; want=${1:-all}
export ASTOCAN=${ASTOCAN:-$HOME/Documents/AstoCANConfig} PYTHONDONTWRITEBYTECODE=1
mkdir -p "$O"; failed="$O/failed"; : > "$failed"
CXX="clang++ -std=c++17 -g -fsanitize=undefined -w"
fail() { echo "FAILED  $1: $2"; echo "$1" >> "$failed"; }

# run <name> <folder> <command...>: in that folder, its output in <name>.out
run() {
  local n=$1 d=$2 rc bad; shift 2
  (cd "$d" && perl -e 'alarm 170; exec @ARGV' "$@" > "$n.out" 2>&1); rc=$?
  bad=$(grep -E '^FAIL|Traceback|Error:' "$d/$n.out" | grep -v '^PASS')
  if [ $rc -ne 0 ] || [ -n "$bad" ] || ! grep -q PASS "$d/$n.out"; then fail "$n" "$d/$n.out"; printf '%s\n' "$bad" | head -5
  else echo "ok      $n ($(grep -c '^PASS' "$d/$n.out"))"; fi
}

screens() {
  local d=$O/screens t; mkdir -p "$d"; export SIM=$O/sim
  python3 "$P/sim/build.py" --out "$SIM" > "$d/build.log" 2>&1 || { fail preview-build "$d/build.log"; grep -m5 error "$d/build.log"; return; }
  for t in wifi-button status update-box switching warnings graph home-wifi battery bars logging; do run $t "$d" node "$T/screens/$t.js" & done; wait
}

host() {     # <name> <port>: build/tests/<name>/host
  local d=$O/$1; mkdir -p "$d"; cp "$T/bridge/host.cpp" "$d/"
  python3 -I "$T/bridge/prepare.py" "$P" "$d" $2 && (cd "$d" && $CXX -I. -I"$T/bridge/inc" -o host host.cpp -lz) > "$d/host.log" 2>&1 || fail "$1" "host didn't build, $d/host.log"
}
bridge() {
  [ -f "$ASTOCAN/app/astocan/gaugenet.py" ] || { fail bridge "no AstoCAN Config project at $ASTOCAN"; return; }
  # "find" and "web" need the gauge's real port, so they go one after the other
  host frames 20301 & host devices 20302 & host updates 20303 & host find 20300 & wait
  [ -s "$failed" ] && return
  PORT=20301 run frames "$O/frames" python3 "$T/bridge/frames.py" &
  PORT=20302 run devices "$O/devices" python3 "$T/bridge/devices.py" &
  PORT=20303 run updates "$O/updates" python3 "$T/bridge/updates.py" &
  { run find "$O/find" python3 "$T/bridge/find.py"; run web "$O/find" python3 "$T/bridge/web.py"; } &
  wait
}

wifi() {
  local d=$O/wifi; mkdir -p "$d"
  $CXX -I"$T/wifi/inc" -I"$P" -o "$d/wifi" "$T/wifi/wifi.cpp" > "$d/build.log" 2>&1 || { fail wifi "didn't compile, $d/build.log"; return; }
  run wifi "$d" ./wifi
}

case $want in all) screens & bridge & wifi & wait ;; screens|bridge|wifi) $want ;; *) echo "tests/run.sh [screens|bridge|wifi]"; exit 2 ;; esac
if [ -s "$failed" ]; then echo "FAILED: $(sort -u "$failed" | tr '\n' ' ')"; exit 1; fi
echo "ALL PASS"
