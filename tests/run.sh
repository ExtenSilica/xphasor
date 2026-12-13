#!/bin/sh
# tests/run.sh - entry point for `xsil test`.
#
# Stages:
#   1. golden model self-checks                          (python3)
#   2. vectors and drop-ins reproducible from sources    (python3)
#   3. C model test suite                                (host C compiler)
#   4. demo output vs tests/expected.txt                 (host C compiler)
#   5. Python reporting chain reproduces the demo        (python3)
#   6. RTL unit testbenches (drop-in and NS=15 core)     (ghdl)
#   7. mutation check: a planted RTL bug must fail 6     (ghdl)
#
# Each stage reports PASS, FAIL or SKIPPED (tool missing). Final result:
#   RESULT: PASS          every stage ran and passed               -> exit 0
#   RESULT: PARTIAL PASS  nothing failed, but some stage skipped   -> exit 0
#                         (exit 2 instead if XPHS_STRICT=1)
#   RESULT: FAIL          at least one stage failed                -> exit 1
# A PARTIAL PASS is not a full validation: the skipped stages did not run.
set -u
cd "$(dirname "$0")/.."
CC="${CC:-cc}"
STRICT="${XPHS_STRICT:-0}"
mkdir -p sim/bin
passed=""; failed=""; skipped=""
result() {
  case "$1" in PASS) passed="$passed|$2" ;; FAIL) failed="$failed|$2" ;; SKIPPED) skipped="$skipped|$2" ;; esac
  if [ $# -ge 3 ]; then printf -- "-- %s: %s (%s)\n\n" "$2" "$1" "$3"; else printf -- "-- %s: %s\n\n" "$2" "$1"; fi
}
have() { command -v "$1" >/dev/null 2>&1; }

printf "== [1/7] golden model (tests/xphasor_ref.py)\n"
if have python3; then
  if python3 tests/xphasor_ref.py; then result PASS "golden model"; else result FAIL "golden model"; fi
else result SKIPPED "golden model" "python3 not found"; fi

printf "== [2/7] generated files match their sources\n"
if have python3; then
  tmp="$(mktemp -d)"; cp -r tests rtl sw examples "$tmp/"
  ok=1
  (cd "$tmp/tests" && python3 gen_vectors.py > /dev/null) || ok=0
  for f in tests/vectors.json rtl/tb/xphasor_vectors_pkg.vhd sw/xphasor_vectors.h examples/pmu_sine_lut.h; do
    cmp -s "$f" "$tmp/$f" || { printf "OUT OF DATE: %s (run python3 tests/gen_vectors.py)\n" "$f"; ok=0; }
  done
  python3 rtl/gen_dropin.py --check || ok=0
  rm -rf "$tmp"
  if [ $ok = 1 ]; then result PASS "generated files"; else result FAIL "generated files"; fi
else result SKIPPED "generated files" "python3 not found"; fi

printf "== [3/7] C model (sw/test_host.c)\n"
if have "$CC"; then
  if "$CC" -O2 -Wall -Wextra -DXPHS_SOFT -o sim/bin/test_host sw/test_host.c -lm && sim/bin/test_host; then
    result PASS "C model"; else result FAIL "C model"; fi
  printf "== [4/7] demo output (sim/run.sh vs tests/expected.txt)\n"
  actual="$(sh sim/run.sh 2>/dev/null || true)"; expected="$(cat tests/expected.txt)"
  [ "$(sim/bin/demo --fw 2>/dev/null)" = "$(cat tests/expected_fw.txt)" ] || actual="$actual (and the 0.2 s run differs from tests/expected_fw.txt)"
  if [ "$actual" = "$expected" ]; then printf "demo output matches tests/expected.txt and tests/expected_fw.txt\n"; result PASS "demo output"
  else printf -- "--- expected ---\n%s\n--- actual ---\n%s\n" "$expected" "$actual"; result FAIL "demo output"; fi
else
  result SKIPPED "C model" "C compiler '$CC' not found"
  printf "== [4/7] demo output\n"; result SKIPPED "demo output" "C compiler '$CC' not found"
fi

printf "== [5/7] Python reporting chain (tests/pmu_chain.py) vs tests/expected*.txt\n"
if have python3; then
  if [ "$(cd tests && python3 pmu_chain.py)" = "$(cat tests/expected.txt)" ] && \
     [ "$(cd tests && python3 pmu_chain.py --fw)" = "$(cat tests/expected_fw.txt)" ]; then
    printf "the study's Python chain reproduces the C demo bit for bit\n"; result PASS "Python chain"
  else result FAIL "Python chain"; fi
else result SKIPPED "Python chain" "python3 not found"; fi

printf "== [6/7] RTL unit testbenches (rtl/tb, GHDL)\n"
if have "${GHDL:-ghdl}"; then
  out="$(sh rtl/tb/run_ghdl.sh 2>&1)"; rc=$?
  printf "%s\n" "$out" | grep -E "XPHASOR TB|error" || true
  if [ $rc = 0 ] && [ "$(printf "%s\n" "$out" | grep -c "XPHASOR TB PASS")" = 2 ]; then result PASS "RTL testbench"; else result FAIL "RTL testbench"; fi
  printf "== [7/7] mutation check (planted bug: window B clear never released)\n"
  mut="$(mktemp -d)"; cp -r rtl "$mut/"
  sed -i "s/zs1(ch_r) <= '0'; za(ch_r) <= '0'; zb(ch_r) <= '0';/zs1(ch_r) <= '0'; za(ch_r) <= '0';/" "$mut/rtl/xphasor_core.vhd"
  if ! cmp -s rtl/xphasor_core.vhd "$mut/rtl/xphasor_core.vhd" && python3 "$mut/rtl/gen_dropin.py" > /dev/null 2>&1 \
     && ! sh "$mut/rtl/tb/run_ghdl.sh" > /dev/null 2>&1; then
    printf "planted bug detected by the testbench\n"; result PASS "mutation check"
  else result FAIL "mutation check" "the testbench did not catch a planted bug"; fi
  rm -rf "$mut"
else
  result SKIPPED "RTL testbench" "ghdl not found; the VHDL implementation was NOT tested"
  printf "== [7/7] mutation check\n"; result SKIPPED "mutation check" "ghdl not found"
fi

list() { printf "%s" "$1" | sed 's/^|//; s/|/, /g'; }
printf "== Summary\nPASS:    %s\nFAIL:    %s\nSKIPPED: %s\n" "$(list "$passed")" "$(list "$failed")" "$(list "$skipped")"
if [ -n "$failed" ]; then printf "RESULT: FAIL\n"; exit 1; fi
if [ -n "$skipped" ]; then
  printf "RESULT: PARTIAL PASS (skipped stages did not run; install the missing tools for a full validation)\n"
  [ "$STRICT" = "1" ] && exit 2; exit 0
fi
printf "RESULT: PASS\n"; exit 0
