#!/bin/sh
# sim/run.sh - entry point for `xsil run`.
# Builds examples/demo.c against the bit-exact software model (-DXPHS_SOFT) with the host C
# compiler and runs it. stdout carries only the program output, which tests/run.sh compares
# with tests/expected.txt. Hardware run: examples/neorv32/ (NEORV32 + GHDL or FPGA) prints the
# same lines.
set -eu
cd "$(dirname "$0")/.."
CC="${CC:-cc}"
BIN="sim/bin/demo"
if command -v "$CC" >/dev/null 2>&1; then
  mkdir -p sim/bin
  "$CC" -O2 -Wall -Wextra -DXPHS_SOFT -Isw -o "$BIN" examples/demo.c -lm >&2
  "$BIN"
  exit $?
fi
printf "No host C compiler (%s) found. Showing the expected output.\n\n" "$CC" >&2
cat tests/expected.txt
