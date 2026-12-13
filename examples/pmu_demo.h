/* pmu_demo.h - the demo PMU run shared by examples/demo.c (host, software model) and
 * examples/neorv32/main.c (hardware). Both must print the same lines, bit for bit.
 * The includer defines PMU_PRINTF(fmt, ...) (int32/uint32 %d/%u only: NEORV32 printf).
 *
 * Signal (quarter-wave table + linear interpolation, 16-bit samples, NS = 80 -> 4800 samples/s at 60 Hz):
 *   ch0..2  three-phase voltage, 70 % FS, 59.8 Hz, +1 % 5th harmonic on ch0
 *   ch3     current, 10 % FS, lagging 30 degrees
 * PPS-aligned phs.sync, 30 reports/s; n_samples = PMU_SAMPLES (0.5 s) on the host, PMU_FW_SAMPLES
 * (0.2 s) on the simulated NEORV32 (tests/expected_fw.txt). Copyright 2026 ExtenSilica. Apache-2.0 */
#include "xphasor.h"
#include "pmu_sine_lut.h"

/* round(amp * cos(2 pi ph / 2^32)) to about 1 LSB; amp <= 32767 */
static inline int32_t pmu_cos(int32_t amp, uint32_t ph) {
  uint32_t q = ph >> 30, i = (ph >> 20) & 1023u;
  int32_t f = (int32_t)(ph & 0xFFFFFu), v;
  if (q == 0 || q == 2) v = PMU_COS_Q[i] + (((PMU_COS_Q[i + 1] - PMU_COS_Q[i]) * f) >> 20);
  else                  v = PMU_COS_Q[1024 - i] + (((PMU_COS_Q[1023 - i] - PMU_COS_Q[1024 - i]) * f) >> 20);
  if (q == 1 || q == 2) v = -v;
  return (amp * v + 16384) >> 15;
}

#define PMU_FPS 30u
#define PMU_STEP (XPHS_NS * XPHS_F0 / PMU_FPS)
#define PMU_SAMPLES (XPHS_NS * XPHS_F0 / 2)          /* 0.5 s */
#define PMU_FW_SAMPLES (XPHS_NS * XPHS_F0 / 5)       /* 0.2 s */
#define PMU_CH 4

static uint32_t pmu_demo_run(uint32_t n_samples) {
  /* phase increment = round(59.8 / 4800 * 2^32); phases at t = 0 (turns * 2^32) */
  const uint32_t dph = 53508134u;
  const uint32_t ph0[PMU_CH] = {0u, 2863311531u, 1431655765u, 3937053355u};   /* 0, -120, +120, -30 deg */
  const int32_t amp[PMU_CH] = {22937, 22937, 22937, 3277};
  uint32_t ph[PMU_CH];
  int64_t br[PMU_CH], bi[PMU_CH];
  xphs_track_t tr[PMU_CH] = {{0, 0, 0}};
  uint32_t check = 0, nrep = 0;
  for (int c = 0; c < PMU_CH; c++) ph[c] = ph0[c];
  xphs_sync(0);                                           /* sample 0 is at the PPS edge */
  for (uint32_t n = 0; n < n_samples; n++) {
    for (int c = 0; c < PMU_CH; c++) {
      int32_t x = pmu_cos(amp[c], ph[c]);
      if (c == 0) x += pmu_cos(229, 5u * ph[c]);   /* 1 % 5th harmonic */
      xphs_push(x, (uint32_t)c);
      ph[c] += dph;
    }
    int ad, bd;
    uint32_t ctrl = xphs_schedule(n, PMU_STEP, &ad, &bd);
    if (bd)
      for (int c = 0; c < PMU_CH; c++) { br[c] = xphs_read(XPHS_B, c); bi[c] = xphs_read(XPHS_B | XPHS_IM, c); }
    if (ad && n >= XPHS_FIRST_VALID) {
      uint32_t t_us = (uint32_t)(((uint64_t)(n - XPHS_LAG) * 1000000u) / (XPHS_NS * XPHS_F0));
      for (int c = 0; c < PMU_CH; c++) {
        xphs_out_t o;
        xphs_report(&tr[c], xphs_read(XPHS_A, c) + br[c], xphs_read(XPHS_A | XPHS_IM, c) + bi[c], PMU_FPS, &o);
        check = check * 31u + o.mag_ppm; check = check * 31u + (uint32_t)o.ang_udeg;
        check = check * 31u + (uint32_t)o.df_uhz; check = check * 31u + (uint32_t)o.rocof_uhz_s;
        if (nrep % 4 == 1)
          PMU_PRINTF("t_us=%u ch%d mag_ppm=%u ang_udeg=%d df_uhz=%d rocof_uhz_s=%d\n", t_us, c,
                     o.mag_ppm, o.ang_udeg, o.df_uhz, o.rocof_uhz_s);
      }
      nrep++;
    }
    xphs_tick(ctrl);
  }
  PMU_PRINTF("reports=%u checksum=%x\n", nrep, check);
  return check;
}
