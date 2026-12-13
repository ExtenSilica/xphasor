/* xphasor.h - Xphasor synchrophasor (PMU) instructions: intrinsics, bit-exact software model
 * and the integer reporting chain (CORDIC, frequency, ROCOF, magnitude compensation).
 *
 *   phs.push rd, rs1, rs2   per channel and sample: one-cycle sliding DFT + window sums
 *   phs.tick rd, rs1        end of the sample period: phase index, window gates and clears
 *   phs.rd   rd, rs1, rs2   read S1 / window A / window B (48-bit, lo or hi word) or info
 *   phs.sync rd, rs1        align the phase index (PPS) and clear the state
 * Encoding: CUSTOM-0, R-type, funct7 = 0000010, funct3 = 0..3 (4..7 reserved).
 * Semantics: docs/spec.md; golden model: tests/xphasor_ref.py.
 *
 * Build with -DXPHS_SOFT for the host model (same results as the hardware, NS = XPHS_NS,
 * NCH = XPHS_NCH, defaults 80 and 8). The intrinsics use .insn, so stock GCC/Clang work.
 *
 * Copyright 2026 ExtenSilica. SPDX-License-Identifier: Apache-2.0 */
#ifndef XPHASOR_H
#define XPHASOR_H
#include <stdint.h>

#ifndef XPHS_NS
#define XPHS_NS 80           /* samples per nominal cycle (must match the RTL generic) */
#endif
#ifndef XPHS_NCH
#define XPHS_NCH 8           /* channels, power of two (must match the RTL generic) */
#endif
#define XPHS_Q 32767         /* twiddle scale */

/* phs.tick control bits */
#define XPHS_GATE_A  1u      /* add S1 into window A during the next sample period */
#define XPHS_GATE_B  2u
#define XPHS_CLR_A   4u      /* clear window A (all channels) before the next sample */
#define XPHS_CLR_B   8u
/* phs.rd selectors */
#define XPHS_S1      0u
#define XPHS_A       2u
#define XPHS_B       4u
#define XPHS_IM      1u
#define XPHS_HI      8u
#define XPHS_INFO    6u      /* rd = NS | NCH << 16 | ready << 31 */
#define XPHS_PHASE   7u      /* rd = m */

#ifndef XPHS_SOFT
/* ------------------------------------------------------------------ hardware intrinsics */
static inline int32_t xphs_push(int32_t x, uint32_t ch) {
  int32_t rd;
  __asm__ volatile(".insn r CUSTOM_0, 0, 2, %0, %1, %2" : "=r"(rd) : "r"(x), "r"(ch));
  return rd;
}
static inline uint32_t xphs_tick(uint32_t ctrl) {
  uint32_t rd;
  __asm__ volatile(".insn r CUSTOM_0, 1, 2, %0, %1, x0" : "=r"(rd) : "r"(ctrl));
  return rd;
}
static inline uint32_t xphs_rd(uint32_t sel, uint32_t ch) {
  uint32_t rd;
  __asm__ volatile(".insn r CUSTOM_0, 2, 2, %0, %1, %2" : "=r"(rd) : "r"(sel), "r"(ch));
  return rd;
}
static inline uint32_t xphs_sync(uint32_t m) {
  uint32_t rd;
  __asm__ volatile(".insn r CUSTOM_0, 3, 2, %0, %1, x0" : "=r"(rd) : "r"(m));
  return rd;
}
#else
/* ------------------------------------------------------------------ bit-exact software model */
#include <math.h>
typedef struct {
  int16_t ring[XPHS_NCH][XPHS_NS];
  int64_t s1[XPHS_NCH][2], a[XPHS_NCH][2], b[XPHS_NCH][2];
  int16_t tw[XPHS_NS][2];
  uint32_t m, fill, ga, gb, init;
} xphs_model_t;
static xphs_model_t xphs_m;
static inline int64_t xphs_wrap48(int64_t v) { return (int64_t)((uint64_t)v << 16) >> 16; }
static inline double xphs_rnd(double v) { return v >= 0 ? floor(v + 0.5) : -floor(-v + 0.5); }
static void xphs_clear(void) {
  for (int c = 0; c < XPHS_NCH; c++)
    for (int k = 0; k < 2; k++) xphs_m.s1[c][k] = xphs_m.a[c][k] = xphs_m.b[c][k] = 0;
}
static void xphs_model_init(void) {
  const double pi = 3.14159265358979323846;
  for (int m = 0; m < XPHS_NS; m++) {
    xphs_m.tw[m][0] = (int16_t)xphs_rnd(32767.0 * cos(2.0 * pi * m / XPHS_NS));
    xphs_m.tw[m][1] = (int16_t)xphs_rnd(-32767.0 * sin(2.0 * pi * m / XPHS_NS));
  }
  xphs_m.m = xphs_m.fill = xphs_m.ga = xphs_m.gb = 0;
  xphs_clear();
  xphs_m.init = 1;
}
static inline int32_t xphs_push(int32_t x32, uint32_t ch) {
  if (!xphs_m.init) xphs_model_init();
  int32_t x = (int16_t)(uint16_t)x32;
  ch &= XPHS_NCH - 1;
  int32_t old = xphs_m.fill == XPHS_NS ? xphs_m.ring[ch][xphs_m.m] : 0;
  xphs_m.ring[ch][xphs_m.m] = (int16_t)x;
  int64_t d = (int64_t)x - old;
  xphs_m.s1[ch][0] = xphs_wrap48(xphs_m.s1[ch][0] + d * xphs_m.tw[xphs_m.m][0]);
  xphs_m.s1[ch][1] = xphs_wrap48(xphs_m.s1[ch][1] + d * xphs_m.tw[xphs_m.m][1]);
  for (int k = 0; k < 2; k++) {
    if (xphs_m.ga) xphs_m.a[ch][k] = xphs_wrap48(xphs_m.a[ch][k] + xphs_m.s1[ch][k]);
    if (xphs_m.gb) xphs_m.b[ch][k] = xphs_wrap48(xphs_m.b[ch][k] + xphs_m.s1[ch][k]);
  }
  return old;
}
static inline uint32_t xphs_tick(uint32_t ctrl) {
  if (!xphs_m.init) xphs_model_init();
  xphs_m.m = (xphs_m.m + 1) % XPHS_NS;
  if (xphs_m.fill < XPHS_NS) xphs_m.fill++;
  xphs_m.ga = ctrl & 1u; xphs_m.gb = (ctrl >> 1) & 1u;
  for (int c = 0; c < XPHS_NCH; c++)
    for (int k = 0; k < 2; k++) {
      if (ctrl & 4u) xphs_m.a[c][k] = 0;
      if (ctrl & 8u) xphs_m.b[c][k] = 0;
    }
  return xphs_m.m;
}
static inline uint32_t xphs_rd(uint32_t sel, uint32_t ch) {
  if (!xphs_m.init) xphs_model_init();
  ch &= XPHS_NCH - 1;
  uint32_t which = (sel >> 1) & 3u, im = sel & 1u;
  if (which == 3u)
    return im ? xphs_m.m : (uint32_t)XPHS_NS | ((uint32_t)XPHS_NCH << 16) | (xphs_m.fill == XPHS_NS ? 0x80000000u : 0u);
  int64_t v = which == 0 ? xphs_m.s1[ch][im] : which == 1 ? xphs_m.a[ch][im] : xphs_m.b[ch][im];
  return (sel & 8u) ? (uint32_t)(int32_t)(v >> 32) : (uint32_t)(uint64_t)v;
}
static inline uint32_t xphs_sync(uint32_t m) {
  if (!xphs_m.init) xphs_model_init();
  uint32_t prev = xphs_m.m;
  xphs_m.m = m < XPHS_NS ? m : 0;
  xphs_m.fill = 0; xphs_m.ga = xphs_m.gb = 0;
  xphs_clear();
  return prev;
}
#endif

/* ------------------------------------------------------------------ 48-bit read */
static inline int64_t xphs_read(uint32_t which, uint32_t ch) {   /* which = XPHS_A | XPHS_IM ... */
  uint32_t lo = xphs_rd(which, ch);
  int32_t hi = (int32_t)xphs_rd(which | XPHS_HI, ch);
  return (int64_t)((uint64_t)(int64_t)hi << 32 | lo);
}

/* ------------------------------------------------------------------ integer CORDIC (30 iterations) */
static const uint32_t XPHS_ATAN[30] = {   /* atan(2^-i) in turns * 2^32 */
  536870912u, 316933406u, 167458907u, 85004756u, 42667331u, 21354465u, 10679838u, 5340245u,
  2670163u, 1335087u, 667544u, 333772u, 166886u, 83443u, 41722u, 20861u, 10430u, 5215u, 2608u,
  1304u, 652u, 326u, 163u, 81u, 41u, 20u, 10u, 5u, 3u, 1u};
#define XPHS_CORDIC_K 1.6467602581210654

/* vectoring: |x|,|y| < 2^29 -> *mag = K * sqrt(x^2 + y^2), *ang = atan2(y, x) in turns * 2^32 */
static inline void xphs_cordic_vec(int32_t x, int32_t y, uint32_t *mag, uint32_t *ang) {
  uint32_t z = 0;
  if (x < 0) { x = -x; y = -y; z = 0x80000000u; }
  for (int i = 0; i < 30; i++) {
    int32_t xs = x >> i, ys = y >> i;
    if (y > 0) { x += ys; y -= xs; z += XPHS_ATAN[i]; }
    else       { x -= ys; y += xs; z -= XPHS_ATAN[i]; }
  }
  *mag = (uint32_t)x; *ang = z;
}

/* ------------------------------------------------------------------ report chain
 * P = A + B (two windows a quarter cycle apart). Magnitude in ppm of the full-scale sine rms
 * (input full scale 32767 -> 707107 ppm), angle in micro-degrees, frequency deviation in
 * micro-hertz, ROCOF in micro-hertz per second. Magnitude compensated for the filter
 * attenuation at the measured frequency: 1 + pi^2 k d^2, d = df / f0,
 * k = (1 - 1/NS^2)/3 + 1/32 (2-cycle triangle and quarter-cycle average). */
#ifndef XPHS_F0
#define XPHS_F0 60
#endif
#if XPHS_NS >= 64
#define XPHS_MAG_Q 55
#elif XPHS_NS >= 16
#define XPHS_MAG_Q 51
#else
#define XPHS_MAG_Q 45
#endif
static const uint64_t XPHS_MAG_C = (uint64_t)(1.41421356237309505 * 1e6 * (double)(1ull << XPHS_MAG_Q) /
    (XPHS_CORDIC_K * 2.0 * XPHS_NS * XPHS_NS * 32767.0 * 32767.0) + 0.5);
static const int64_t XPHS_COMP_C40 = (int64_t)(1099511627776.0 * 9.8696044010893586 *
    ((1.0 - 1.0 / ((double)XPHS_NS * XPHS_NS)) / 3.0 + 1.0 / 32.0) /
    ((double)XPHS_F0 * XPHS_F0 * 1e6) + 0.5);

typedef struct { uint32_t ang; int32_t df; int32_t have; } xphs_track_t;
/* flags: bit 0 = frequency valid (second report on), bit 1 = ROCOF valid (third report on) */
typedef struct { uint32_t mag_ppm; int32_t ang_udeg, df_uhz, rocof_uhz_s; uint32_t flags; } xphs_out_t;

static inline int xphs_bitlen64(uint64_t v) { int n = 0; while (v) { v >>= 1; n++; } return n; }

static inline void xphs_report(xphs_track_t *t, int64_t pr, int64_t pi, uint32_t fps, xphs_out_t *o) {
  uint64_t ar = (uint64_t)(pr < 0 ? -pr : pr), ai = (uint64_t)(pi < 0 ? -pi : pi);
  int s = xphs_bitlen64(ar > ai ? ar : ai) - 29;            /* normalize to 29 bits */
  int32_t x = (int32_t)(s >= 0 ? pr >> s : pr * ((int64_t)1 << -s));
  int32_t y = (int32_t)(s >= 0 ? pi >> s : pi * ((int64_t)1 << -s));
  uint32_t mag, ang;
  xphs_cordic_vec(x, y, &mag, &ang);
  int64_t df = 0, rocof = 0;
  if (t->have >= 1) {
    int32_t dth = (int32_t)(ang - t->ang);
    df = ((int64_t)dth * (int64_t)fps * 1000000 + 0x80000000LL) >> 32;
    if (t->have >= 2) rocof = (df - t->df) * (int64_t)fps;
  }
  int sh = XPHS_MAG_Q - s;
  uint64_t p = (uint64_t)mag * XPHS_MAG_C;
  uint64_t ppm = sh >= 64 ? 0 : sh > 0 ? (p + (1ull << (sh - 1))) >> sh : p << -sh;
  int64_t dm = df / 1000;                                     /* mHz */
  uint64_t corr = (uint64_t)(((int64_t)1 << 40) + XPHS_COMP_C40 * dm * dm) >> 10;   /* Q30 */
  ppm = (ppm * corr + (1u << 29)) >> 30;
  o->mag_ppm = (uint32_t)ppm;
  o->ang_udeg = (int32_t)(((int64_t)(int32_t)ang * 360000000LL) >> 32);
  o->df_uhz = (int32_t)df;
  o->rocof_uhz_s = (int32_t)rocof;
  o->flags = (t->have >= 1 ? 1u : 0u) | (t->have >= 2 ? 2u : 0u);
  t->ang = ang; t->df = (int32_t)df; if (t->have < 2) t->have++;
}

/* ------------------------------------------------------------------ sample schedule helper
 * Time tags at n = k * step (n = sample index after the PPS-aligned phs.sync, step = NS*f0/fps,
 * step >= NS, i.e. fps <= f0). Window A of report k ends at e = k*step + XPHS_LAG, window B a
 * quarter cycle earlier; the centre of both windows together is the time tag (NS multiple of 8
 * keeps it on a sample). Call after pushing sample n of all channels; returns the phs.tick
 * control word and tells whether window A or B is complete (read it before the tick).
 * Reports with e < XPHS_FIRST_VALID include the fill phase and must be discarded. */
#define XPHS_QTR (XPHS_NS / 4)
#define XPHS_LAG (XPHS_NS - 1 + XPHS_QTR / 2)
#define XPHS_FIRST_VALID (2 * XPHS_NS - 2 + XPHS_QTR)
static inline uint32_t xphs_rmod(int32_t a, uint32_t step) { int32_t r = a % (int32_t)step; return (uint32_t)(r < 0 ? r + (int32_t)step : r); }
static inline uint32_t xphs_schedule(uint32_t n, uint32_t step, int *a_done, int *b_done) {
  int32_t k = (int32_t)(n % step);                                        /* one 32-bit division */
  uint32_t ra1 = xphs_rmod(XPHS_LAG - k - 1, step);                       /* samples to the end of A */
  uint32_t rb1 = xphs_rmod(XPHS_LAG - XPHS_QTR - k - 1, step);
  uint32_t ctrl = 0;
  *a_done = ra1 == step - 1 && n >= XPHS_LAG;                              /* A ends at this sample */
  *b_done = rb1 == step - 1 && n + XPHS_QTR >= XPHS_LAG;
  if (ra1 <= XPHS_NS - 1) ctrl |= XPHS_GATE_A;
  if (ra1 == XPHS_NS - 1) ctrl |= XPHS_CLR_A;                         /* next sample opens A */
  if (rb1 <= XPHS_NS - 1) ctrl |= XPHS_GATE_B;
  if (rb1 == XPHS_NS - 1) ctrl |= XPHS_CLR_B;
  return ctrl;
}
#endif
