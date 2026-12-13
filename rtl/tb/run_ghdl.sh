#!/bin/sh
# Unit tests of the RTL against the golden vectors (needs GHDL):
#   1. NEORV32 drop-in (adapter + core, NS = 80, NCH = 8) + reserved encodings
#   2. xphasor_core with NS = 15, NCH = 4
# Usage: sh rtl/tb/run_ghdl.sh
set -eu
HERE="$(cd "$(dirname "$0")" && pwd)"
W="$(mktemp -d)"
trap 'rm -rf "$W"' EXIT
cd "$W"
ghdl -a --std=08 "$HERE/../neorv32/neorv32_cpu_alu_cfu.vhd"
ghdl -a --std=08 "$HERE/xphasor_vectors_pkg.vhd"
ghdl -a --std=08 "$HERE/xphasor_cfu_tb.vhd"
ghdl -e --std=08 xphasor_cfu_tb
rc=0
for small in false true; do
  out="$(ghdl -r --std=08 xphasor_cfu_tb -gSMALL=$small --assert-level=error 2>&1)" || rc=1
  printf "%s\n" "$out" | grep -E "XPHASOR TB|error|failure" | head -20 || true
done
exit $rc
