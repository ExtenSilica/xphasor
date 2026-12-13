/* Xphasor demo on the host: the shared PMU run (pmu_demo.h) on the bit-exact software model.
 * Build: cc -O2 -DXPHS_SOFT -Isw -o demo examples/demo.c -lm     (sim/run.sh does this)
 * Copyright 2026 ExtenSilica. SPDX-License-Identifier: Apache-2.0 */
#include <stdio.h>
#define PMU_PRINTF printf
#include "pmu_demo.h"

#include <string.h>

int main(int argc, char **argv) {
  int fw = argc > 1 && strcmp(argv[1], "--fw") == 0;      /* the shorter run of the NEORV32 firmware */
  printf("Xphasor demo: NS=%d, 4 channels, 59.8 Hz, 30 reports/s, %s s\n", XPHS_NS, fw ? "0.2" : "0.5");
  pmu_demo_run(fw ? PMU_FW_SAMPLES : PMU_SAMPLES);
  return 0;
}
