#!/bin/sh
# Rebuild schematic + board from the scripts and the saved routing (gauge.ses), then check it. OVERWRITES ../GaugeS31.kicad_pcb and .kicad_sch
# (the old board is kept as a .bak). Close KiCad first.
#   ./run.sh            saved routing        ./run.sh --reroute   autoroute again (Freerouting 1.9.0, result differs every time)
set -eu
cd "$(dirname "$0")"
C=${KICAD:-/Applications/KiCad/KiCad.app/Contents}; PY=$C/Frameworks/Python.framework/Versions/Current/bin/python3; PCB=../GaugeS31.kicad_pcb
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
[ -f $PCB ] && cp -p $PCB "$PCB.$(date +%Y%m%d-%H%M%S).bak"
python3 gen_lib.py; python3 gen_sch.py; python3 gen_pins.py
$PY gen_pcb.py dsn "$T/b.dsn" 2>&1 | grep -E "placed|overlap|edge|DSN"
SES=gauge.ses
if [ "${1:-}" = --reroute ]; then
  (cd "$T" && java -jar "${FR:-$HOME/.kicad-mcp/freerouting.jar}" -de b.dsn -do b.ses -mp "${MP:-20}" -inc Planes -da >fr.log 2>&1)
  cp "$T/b.ses" gauge_new.ses; SES=gauge_new.ses
fi
$PY finish_pcb.py $SES 2>&1 | grep -v -E "Debug|assert"
$C/MacOS/kicad-cli pcb drc --schematic-parity --format json -o "$T/drc.json" $PCB >/dev/null 2>&1
python3 - "$T/drc.json" <<'P'
import json, sys
d = json.load(open(sys.argv[1])); err = [v for v in d['violations'] if v['severity'] == 'error']; bad = err + d['unconnected_items'] + d['schematic_parity']
print('DRC: %d errors, %d unconnected, %d schematic mismatches' % (len(err), len(d['unconnected_items']), len(d['schematic_parity'])))
for v in bad: print('  ', v['description'], [i['description'] for i in v['items']])
sys.exit(1 if bad else 0)
P
