#!/bin/sh
# JLC outputs: 4-layer Gerber/drill zip, BOM and CPL for both module options, schematic PDF.
set -e
cd "$(dirname "$0")/.."
C=${KICAD:-/Applications/KiCad/KiCad.app/Contents}; K=$C/MacOS/kicad-cli; PY=$C/Frameworks/Python.framework/Versions/Current/bin/python3
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT; mkdir -p fab "$T/g"
$K pcb export gerbers --layers F.Cu,In1.Cu,In2.Cu,B.Cu,F.Mask,B.Mask,F.Paste,B.Paste,F.Silkscreen,B.Silkscreen,Edge.Cuts --subtract-soldermask --no-x2 -o "$T/g/" GaugeS31.kicad_pcb >/dev/null 2>&1
$K pcb export drill --format excellon --excellon-separate-th --excellon-units mm --drill-origin absolute -o "$T/g/" GaugeS31.kicad_pcb >/dev/null 2>&1
rm -f fab/GaugeS31_rA_gerbers.zip; (cd "$T/g" && zip -q "$OLDPWD/fab/GaugeS31_rA_gerbers.zip" *)
$K pcb export pos --side front --format csv --units mm -o "$T/pos.csv" GaugeS31.kicad_pcb >/dev/null 2>&1
$PY scripts/bom_cpl.py "$T/pos.csv" 2>&1 | grep -v assert
$K sch export pdf -o fab/GaugeS31_rA_schematic.pdf GaugeS31.kicad_sch >/dev/null 2>&1
unzip -l fab/GaugeS31_rA_gerbers.zip | tail -16; ls fab
