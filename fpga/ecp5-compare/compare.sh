#!/bin/sh
# Synthesize the same NEORV32 SoC for a Lattice ECP5 in three variants and compare:
#   base      RISCV_ISA_Xcfu = false (RV32IMC, fast multiplier: what the software baseline uses)
#   stock     RISCV_ISA_Xcfu = true with NEORV32's own example CFU (XTEA): control for the
#             cost of enabling a CFU at all
#   xphasor   RISCV_ISA_Xcfu = true with rtl/neorv32/neorv32_cpu_alu_cfu.vhd from this package
#             (NS = 80, NCH = 8)
# No FPGA board needed: GHDL (VHDL -> Verilog), Yosys (synth_ecp5), nextpnr-ecp5.
#
# Usage: sh fpga/ecp5-compare/compare.sh /path/to/neorv32 [outdir]      (NEORV32 >= v1.13.8.2)
#   DEVICE (default 45k), PACKAGE (CABGA381), SPEED (6), FREQ (100), SEEDS ("1 2 3"),
#   VARIANTS ("base stock xphasor")
set -eu
PKG="$(cd "$(dirname "$0")/../.." && pwd)"
NEORV32="$(cd "${1:?usage: compare.sh /path/to/neorv32 [outdir]}" && pwd)"
OUT="$(mkdir -p "${2:-$PWD/ecp5-compare-results}" && cd "${2:-$PWD/ecp5-compare-results}" && pwd)"
DEVICE="${DEVICE:-45k}"; PACKAGE="${PACKAGE:-CABGA381}"; SPEED="${SPEED:-6}"; FREQ="${FREQ:-100}"; SEEDS="${SEEDS:-1 2 3}"; VARIANTS="${VARIANTS:-base stock xphasor}"
YOSYS="${YOSYS:-$(command -v yosys || command -v yowasp-yosys)}"
NEXTPNR="${NEXTPNR:-$(command -v nextpnr-ecp5 || command -v yowasp-nextpnr-ecp5)}"
WORK="$OUT/work"

for v in $VARIANTS; do
  rm -rf "$WORK/$v"; mkdir -p "$WORK/$v"
  cp -a "$NEORV32/rtl" "$WORK/$v/"
  xcfu=false; zbb=false
  case "$v" in stock|xphasor) xcfu=true ;; esac
  sed "s/@XCFU@/$xcfu/; s/@ZBB@/$zbb/" "$PKG/fpga/ecp5-compare/soc_wrapper.vhd.in" > "$WORK/$v/rtl/verilog/soc_wrapper.vhd"
  [ "$v" = xphasor ] && cp "$PKG/rtl/neorv32/neorv32_cpu_alu_cfu.vhd" "$WORK/$v/rtl/core/neorv32_cpu_alu_cfu.vhd"
  rm -rf "$WORK/$v/rtl/verilog/build" "$WORK/$v/rtl/verilog/soc_wrapper.v"
  echo "== $v: VHDL -> Verilog"
  make -C "$WORK/$v/rtl/verilog" WRAPPER=soc_wrapper convert > "$OUT/$v-convert.log" 2>&1
  echo "== $v: synth_ecp5"
  (cd "$OUT" && "$YOSYS" -q -l "$v-yosys.log" -p "read_verilog work/$v/rtl/verilog/soc_wrapper.v; synth_ecp5 -top soc_wrapper -json $v.json; tee -o $v-stat.txt stat" > /dev/null)
  for s in $SEEDS; do
    echo "== $v: nextpnr seed $s"
    (cd "$OUT" && "$NEXTPNR" --"$DEVICE" --package "$PACKAGE" --speed "$SPEED" --json "$v.json" \
      --freq "$FREQ" --timing-allow-fail --seed "$s" > "$v-pnr-s$s.log" 2>&1)
  done
done

cell() { awk -v c="$2" '$2 == c { print $1; f=1 } END { if (!f) print 0 }' "$OUT/$1-stat.txt"; }
fmax() { for s in $SEEDS; do grep "Max frequency for clock" "$OUT/$1-pnr-s$s.log" | tail -n 1 | sed 's/.*: \([0-9.]*\) MHz.*/\1/'; done | tr '\n' ' '; }
printf "\n%-9s %7s %7s %7s %7s %7s  %s\n" variant LUT4 CCU2C FF DP16KD MULT18 "Fmax MHz per seed"
for v in $VARIANTS; do
  printf "%-9s %7s %7s %7s %7s %7s  %s\n" "$v" "$(cell $v LUT4)" "$(cell $v CCU2C)" "$(cell $v TRELLIS_FF)" "$(cell $v DP16KD)" "$(cell $v MULT18X18D)" "$(fmax $v)"
done
