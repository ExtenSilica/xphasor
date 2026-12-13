/* Host tests of the C side of Xphasor (build with -DXPHS_SOFT):
 *   1. every golden vector through the software model (bit-exact against tests/xphasor_ref.py)
 *   2. CORDIC vectoring against libm
 *   3. the sample schedule: window A / B cover exactly NS samples ending at e and e - NS/4
 *   4. report chain on clean tones: magnitude, angle, frequency and ROCOF errors
 * Copyright 2026 ExtenSilica. SPDX-License-Identifier: Apache-2.0 */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "xphasor.h"
#include "xphasor_vectors.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)
static const double PI = 3.14159265358979323846;

static uint32_t lcg = 12345u;
static uint32_t rnd32(void) { lcg = lcg * 1664525u + 1013904223u; return lcg; }

int main(void) {
  /* 1 ------------------------------------------------------------------ vectors */
  xphs_model_init();
  for (int i = 0; i < XPHS_VEC_COUNT; i++) {
    const xphs_vec_t *v = &XPHS_VECTORS[i];
    uint32_t r = v->f3 == 0 ? (uint32_t)xphs_push((int32_t)v->rs1, v->rs2) : v->f3 == 1 ? xphs_tick(v->rs1)
               : v->f3 == 2 ? xphs_rd(v->rs1, v->rs2) : xphs_sync(v->rs1);
    CHECK(r == v->rd, "vector %d: f3=%u got %08X expected %08X", i, v->f3, r, v->rd);
    if (fails > 5) return 1;
  }
  printf("vectors: %d checked\n", XPHS_VEC_COUNT);

  /* 2 ------------------------------------------------------------------ CORDIC */
  double worst_a = 0, worst_m = 0;
  for (int i = 0; i < 20000; i++) {
    /* inputs as xphs_report produces them: max(|x|, |y|) normalized to 29 bits */
    int32_t x = (int32_t)(rnd32() >> 3) - (1 << 28), y = (int32_t)(rnd32() >> 3) - (1 << 28);
    if (abs(x) < (1 << 28) && abs(y) < (1 << 28)) { if (rnd32() & 1) x = x < 0 ? -(1 << 28) - (x & 0xFFFF) : (1 << 28) + (x & 0xFFFF); else y = y < 0 ? -(1 << 28) - (y & 0xFFFF) : (1 << 28) + (y & 0xFFFF); }
    if (i < 4) { x = i & 1 ? -(1 << 28) : (1 << 28) - 1; y = i & 2 ? 5 : -5; }
    uint32_t mag, ang;
    xphs_cordic_vec(x, y, &mag, &ang);
    double ea = atan2((double)y, (double)x) / (2 * PI) - (double)(int32_t)ang / 4294967296.0;
    ea -= floor(ea + 0.5);
    double em = fabs(mag / XPHS_CORDIC_K - hypot(x, y)) / hypot(x, y);
    if (fabs(ea) > worst_a) worst_a = fabs(ea);
    if (em > worst_m) worst_m = em;
  }
  CHECK(worst_a < 1e-8, "CORDIC angle error %.3g turns", worst_a);
  CHECK(worst_m < 1e-7, "CORDIC magnitude error %.3g", worst_m);
  printf("CORDIC: angle %.2g turns, magnitude %.2g (worst)\n", worst_a, worst_m);

  /* 3 ------------------------------------------------------------------ schedule */
  const uint32_t steps[3] = {XPHS_NS, 2 * XPHS_NS, 6 * XPHS_NS};   /* 60, 30, 10 fps */
  for (int s = 0; s < 3; s++) {
    uint32_t step = steps[s];
    static uint8_t ga[4000], gb[4000];
    uint32_t ctrl = 0; int na = 0, nb = 0, ok = 1;
    int alen = 0, blen = 0;                          /* samples gated since the last clear */
    for (uint32_t n = 0; n < 3000; n++) {
      ga[n] = ctrl & XPHS_GATE_A; gb[n] = (ctrl >> 1) & 1;
      if (ga[n]) alen++;
      if (gb[n]) blen++;
      int ad, bd;
      ctrl = xphs_schedule(n, step, &ad, &bd);
      if (ad) {
        na++;
        if ((n + step - XPHS_LAG % step) % step != 0) ok = 0;
        if (n >= XPHS_FIRST_VALID) for (uint32_t j = n - XPHS_NS + 1; j <= n; j++) if (!ga[j]) ok = 0;
        if (n >= XPHS_FIRST_VALID && alen != XPHS_NS) ok = 0;
      }
      if (bd) { nb++; if (n + XPHS_QTR >= XPHS_FIRST_VALID && blen != XPHS_NS) ok = 0; }
      if (ctrl & XPHS_CLR_A) alen = 0;
      if (ctrl & XPHS_CLR_B) blen = 0;
    }
    CHECK(ok && na >= (int)(2900 / step) && nb >= (int)(2900 / step), "schedule step %u", step);
  }
  printf("schedule: windows of exactly NS samples at 60, 30 and 10 fps\n");

  /* 4 ------------------------------------------------------------------ report chain */
  const double f0 = XPHS_F0, fs = f0 * XPHS_NS;
  /* ROCOF is checked at >= 50 % FS only: at 10 % (low current) the 16-bit quantization alone
   * gives about 0.02 Hz/s (see docs/quality.md); the standard's magnitude test checks TVE. */
  const double fr[6] = {60.0, 61.95, 58.05, 60.5, 60.0, 60.5};
  const double am[6] = {0.5, 0.8, 0.8, 0.1, 1.0, 1.0};
  for (int k = 0; k < 6; k++) {
    xphs_sync(0);
    xphs_track_t tr = {0, 0, 0};
    double phi = 0.3 + k, wtve = 0, wfe = 0, wrf = 0;
    uint32_t step = XPHS_NS;
    for (uint32_t n = 0; n < 40 * XPHS_NS; n++) {
      double x = am[k] * 32767.0 * cos(2 * PI * fr[k] * n / fs + phi);
      xphs_push((int32_t)lround(x), 0);
      int ad, bd;
      uint32_t ctrl = xphs_schedule(n, step, &ad, &bd);
      static int64_t br, bi;
      if (bd) { br = xphs_read(XPHS_B, 0); bi = xphs_read(XPHS_B | XPHS_IM, 0); }
      if (ad && n >= XPHS_FIRST_VALID) {
        int64_t pr = xphs_read(XPHS_A, 0) + br, pi = xphs_read(XPHS_A | XPHS_IM, 0) + bi;
        xphs_out_t o;
        
        xphs_report(&tr, pr, pi, (uint32_t)(f0 * XPHS_NS / step), &o);
        double t = (double)(n - XPHS_LAG) / fs;
        double ph = phi + 2 * PI * (fr[k] - f0) * t;
        double mr = o.mag_ppm * 1e-6 / am[k] * sqrt(2.0);
        double ea = o.ang_udeg * 1e-6 * PI / 180.0 - ph;
        ea -= 2 * PI * floor(ea / (2 * PI) + 0.5);
        double tve = sqrt((mr * cos(ea) - 1) * (mr * cos(ea) - 1) + (mr * sin(ea)) * (mr * sin(ea)));
        if ((o.flags & 1u) && tve > wtve) wtve = tve;      /* first report: no frequency yet, uncompensated */
        if (o.flags & 1u) {
          double fe = fabs(o.df_uhz * 1e-6 - (fr[k] - f0));
          if (fe > wfe) wfe = fe;
          if ((o.flags & 2u) && fabs(o.rocof_uhz_s * 1e-6) > wrf) wrf = fabs(o.rocof_uhz_s * 1e-6);
        }
      }
      xphs_tick(ctrl);
    }
    printf("tone %.2f Hz %.0f%% FS: TVE %.4f %%, FE %.6f Hz, RFE %.5f Hz/s\n", fr[k], am[k] * 100, wtve * 100, wfe, wrf);
    CHECK(wtve < 0.0005, "TVE %.5f at %.2f Hz", wtve, fr[k]);
    CHECK(wfe < 0.0005, "FE %.6f at %.2f Hz", wfe, fr[k]);
    CHECK(am[k] < 0.5 || wrf < 0.005, "RFE %.5f at %.2f Hz", wrf, fr[k]);
  }

  printf("XPHASOR HOST TEST: %s (%d failures)\n", fails ? "FAIL" : "PASS", fails);
  return fails ? 1 : 0;
}
