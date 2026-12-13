#!/bin/sh
# Synthesize rtl/xphasor_core.vhd out of context for a Lattice ECP5 (LFE5U-45F, CABGA381, speed 6)
# and place-and-route it with three seeds at a 100 MHz target. No board needed.
# Usage: sh fpga/core_alone.sh [outdir]     (GHDL, Yosys and nextpnr-ecp5, or their yowasp builds)
set -eu
PKG="$(cd "$(dirname "$0")/.." && pwd)"
OUT="$(mkdir -p "${1:-$PWD/core-alone}" && cd "${1:-$PWD/core-alone}" && pwd)"
YOSYS="${YOSYS:-$(command -v yosys || command -v yowasp-yosys)}"
NEXTPNR="${NEXTPNR:-$(command -v nextpnr-ecp5 || command -v yowasp-nextpnr-ecp5)}"
cd "$OUT"
ghdl -a --std=08 "$PKG/rtl/xphasor_core.vhd"
ghdl --synth --std=08 --out=verilog xphasor_core > core.v
"$YOSYS" -q -l yosys.log -p "read_verilog core.v; synth_ecp5 -top xphasor_core -json core.json; tee -o stat.txt stat" > /dev/null
for s in 1 2 3; do
  "$NEXTPNR" --45k --package CABGA381 --speed 6 --json core.json --freq 100 --timing-allow-fail --seed "$s" > "pnr-s$s.log" 2>&1
  grep "Max frequency for clock" "pnr-s$s.log" | tail -n 1
done
