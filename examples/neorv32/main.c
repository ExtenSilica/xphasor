/* SPDX-License-Identifier: Apache-2.0  Copyright 2026 ExtenSilica
 *
 * Xphasor on the NEORV32: self-test + benchmark.
 *  1. golden vectors (first XPHS_VEC_FW_COUNT of the stateful sequence) on the real instructions
 *  2. reserved encodings (funct3 = 1xx, CUSTOM-1) must trap and must not change the state
 *  3. the demo PMU run (examples/pmu_demo.h, 0.2 s) on the hardware: must print the same lines
 *     and checksum as the software model (tests/expected_fw.txt)
 *  4. benchmark, 8 channels x 80 samples/cycle, both windows on (60 reports/s operation):
 *       sw    straightforward C: 64-bit accumulators, delay line in RAM (RV32IMC)
 *       xphs  phs.push per channel + phs.tick per sample
 *     both must end with identical S1 / A / B; plus the cost of one 8-channel report
 * Requires RISCV_ISA_Xcfu = true and this package's CFU (see Makefile). */
#include <neorv32.h>
#define XPHS_VEC_FW_ONLY
#include "xphasor.h"
#include "xphasor_vectors.h"
#define PMU_PRINTF neorv32_uart0_printf
#include "../pmu_demo.h"

#define BAUD_RATE 19200
#define EXPECTED_CHECKSUM 0xec359a37u          /* tests/expected_fw.txt */
#define NCH 8
#define NSAMP (2 * XPHS_NS)

static unsigned checks, errors;
static volatile unsigned illegal_traps;
static void expect(const char *what, uint32_t got, uint32_t want) {
  checks++;
  if (got != want) { errors++; neorv32_uart0_printf("FAIL %s: got 0x%x expected 0x%x\n", what, got, want); }
}
static void expect64(const char *what, int64_t got, int64_t want) {
  expect(what, (uint32_t)got, (uint32_t)want);
  expect(what, (uint32_t)((uint64_t)got >> 32), (uint32_t)((uint64_t)want >> 32));
}
static void illegal_handler(void) { illegal_traps++; }   /* RTE skips the instruction */
static inline uint32_t cyc(void) { return (uint32_t)neorv32_cpu_get_cycle(); }

/* ---- software baseline ------------------------------------------------------------------- */
typedef struct { int64_t s1r, s1i, ar, ai, br, bi; int16_t ring[XPHS_NS]; } ctx_t;
static ctx_t ctx[NCH];
static int16_t TR[XPHS_NS], TI[XPHS_NS];
static int16_t adc[NSAMP][NCH];

static void __attribute__((noinline)) step_sw(const int16_t *x, unsigned m, int ga, int gb) {
  int32_t tr = TR[m], ti = TI[m];
  for (int c = 0; c < NCH; c++) {
    ctx_t *p = &ctx[c];
    int32_t d = (int32_t)x[c] - p->ring[m];
    p->ring[m] = x[c];
    p->s1r += (int64_t)d * tr;
    p->s1i += (int64_t)d * ti;
    if (ga) { p->ar += p->s1r; p->ai += p->s1i; }
    if (gb) { p->br += p->s1r; p->bi += p->s1i; }
  }
}
static void __attribute__((noinline)) step_hw(const int16_t *x) {
  for (int c = 0; c < NCH; c++) xphs_push(x[c], (uint32_t)c);
  xphs_tick(XPHS_GATE_A | XPHS_GATE_B);
}

int main(void) {
  neorv32_rte_setup();
  neorv32_uart0_setup(BAUD_RATE, 0, 0);
#ifdef SIM
  NEORV32_UART0->CTRL |= (1u << UART_CTRL_TX_SIM_EN);
#endif
  neorv32_uart0_printf("\nXphasor on NEORV32\n");
  if ((neorv32_cpu_csr_read(CSR_MXISA) & (1u << CSR_MXISA_XCFU)) == 0) {
    neorv32_uart0_printf("ERROR: CFU (Xcfu) not implemented\n");
    return 1;
  }
  uint32_t info = xphs_rd(XPHS_INFO, 0);
  neorv32_uart0_printf("info: NS=%u NCH=%u\n", info & 0xFFFFu, (info >> 16) & 0xFFu);
  expect("info NS/NCH", info & 0x00FFFFFFu, (uint32_t)XPHS_NS | ((uint32_t)XPHS_NCH << 16));

  /* 1. golden vectors */
  for (unsigned i = 0; i < XPHS_VEC_COUNT; i++) {
    const xphs_vec_t *v = &XPHS_VECTORS[i];
    uint32_t r = v->f3 == 0 ? (uint32_t)xphs_push((int32_t)v->rs1, v->rs2) : v->f3 == 1 ? xphs_tick(v->rs1)
               : v->f3 == 2 ? xphs_rd(v->rs1, v->rs2) : xphs_sync(v->rs1);
    expect("vector", r, v->rd);
  }
  neorv32_uart0_printf("vectors: %u run\n", (unsigned)XPHS_VEC_COUNT);

  /* 2. reserved encodings */
  neorv32_rte_handler_install(TRAP_CODE_I_ILLEGAL, illegal_handler);
  uint32_t m_before = xphs_rd(XPHS_PHASE, 0), dummy = 0, t0, c_res = 0, c_dec = 0;
  for (int i = 0; i < 3; i++) {
    t0 = cyc();
    __asm__ volatile(".insn r CUSTOM_0, 4, 2, %0, %1, %2" : "=r"(dummy) : "r"(1), "r"(2));
    c_res = cyc() - t0;
  }
  __asm__ volatile(".insn r CUSTOM_0, 7, 2, %0, %1, %2" : "=r"(dummy) : "r"(1), "r"(2));
  __asm__ volatile(".insn r CUSTOM_1, 1, 2, %0, %1, x0" : "=r"(dummy) : "r"(3));    /* tick on CUSTOM-1 */
  __asm__ volatile(".insn r CUSTOM_1, 3, 2, %0, %1, x0" : "=r"(dummy) : "r"(9));    /* sync on CUSTOM-1 */
  (void)dummy;
  expect("reserved encodings trap", illegal_traps, 6);
  expect("phase index unchanged", xphs_rd(XPHS_PHASE, 0), m_before);
  for (int i = 0; i < 3; i++) { t0 = cyc(); __asm__ volatile(".word 0x0000007F"); c_dec = cyc() - t0; }
  neorv32_uart0_printf("illegal-instruction trap: reserved encoding %u cycles, decode-time %u cycles\n", c_res, c_dec);

  /* single instruction cost (warm) */
  uint32_t c_nop = 0, c_push = 0, c_tick = 0, c_rd = 0;
  xphs_sync(0);
  for (int i = 0; i < 3; i++) {
    t0 = cyc(); __asm__ volatile("nop"); c_nop = cyc() - t0;
    t0 = cyc(); (void)xphs_push(1234, 0); c_push = cyc() - t0;
    t0 = cyc(); (void)xphs_tick(0); c_tick = cyc() - t0;
    t0 = cyc(); (void)xphs_rd(XPHS_A, 0); c_rd = cyc() - t0;
  }
  neorv32_uart0_printf("cycles per measured block: nop %u, push %u, tick %u, rd %u\n", c_nop, c_push, c_tick, c_rd);

  /* 3. demo PMU run on the hardware (same lines as tests/expected.txt) */
  neorv32_uart0_printf("Xphasor demo: NS=%d, 4 channels, 59.8 Hz, 30 reports/s, 0.2 s\n", XPHS_NS);
  t0 = cyc();
  uint32_t chk = pmu_demo_run(PMU_FW_SAMPLES);
  uint32_t c_demo = cyc() - t0;
  expect("demo checksum = software model", chk, EXPECTED_CHECKSUM);

  /* 4. benchmark. The baseline uses the unit's own twiddle table, read back once:
   * after phs.sync(m) the delay line counts as zeros, so pushing 1 at phase m leaves S1 = T[m]. */
  for (int m = 0; m < XPHS_NS; m++) {
    (void)xphs_sync((uint32_t)m);
    (void)xphs_push(1, 0);
    TR[m] = (int16_t)xphs_rd(XPHS_S1, 0); TI[m] = (int16_t)xphs_rd(XPHS_S1 | XPHS_IM, 0);
  }
  uint32_t s = 12345;
  for (int n = 0; n < NSAMP; n++)
    for (int c = 0; c < NCH; c++) { s = s * 1103515245u + 12345u; adc[n][c] = (int16_t)(s >> 16); }
  /* sync clears the gates, so sample 0 is not added to A/B on either side */
  t0 = cyc();
  for (int n = 0; n < NSAMP; n++) step_sw(adc[n], (unsigned)(n % XPHS_NS), n > 0, n > 0);
  uint32_t c_sw = cyc() - t0;
  (void)xphs_sync(0);
  t0 = cyc();
  for (int n = 0; n < NSAMP; n++) step_hw(adc[n]);
  uint32_t c_hw = cyc() - t0;
  for (int c = 0; c < NCH; c++) {
    expect64("S1 re sw = hw", xphs_read(XPHS_S1, c), ctx[c].s1r);
    expect64("S1 im sw = hw", xphs_read(XPHS_S1 | XPHS_IM, c), ctx[c].s1i);
    expect64("A re sw = hw", xphs_read(XPHS_A, c), ctx[c].ar);
    expect64("A im sw = hw", xphs_read(XPHS_A | XPHS_IM, c), ctx[c].ai);
    expect64("B re sw = hw", xphs_read(XPHS_B, c), ctx[c].br);
    expect64("B im sw = hw", xphs_read(XPHS_B | XPHS_IM, c), ctx[c].bi);
  }
  /* report cost: 8 channels, reads of A and B through the unit + integer report chain */
  xphs_track_t tr[NCH];
  for (int c = 0; c < NCH; c++) { tr[c].ang = 0; tr[c].df = 0; tr[c].have = 2; }
  xphs_out_t o;
  t0 = cyc();
  for (int c = 0; c < NCH; c++)
    xphs_report(&tr[c], xphs_read(XPHS_A, c) + xphs_read(XPHS_B, c),
                xphs_read(XPHS_A | XPHS_IM, c) + xphs_read(XPHS_B | XPHS_IM, c), 60, &o);
  uint32_t c_rep = cyc() - t0;
  uint32_t cs = NSAMP * NCH;
  neorv32_uart0_printf("BENCH sw   %u cycles  %u.%u per channel-sample\n", c_sw, c_sw / cs, (10 * (c_sw % cs)) / cs);
  neorv32_uart0_printf("BENCH xphs %u cycles  %u.%u per channel-sample\n", c_hw, c_hw / cs, (10 * (c_hw % cs)) / cs);
  neorv32_uart0_printf("BENCH report (8 channels) %u cycles\n", c_rep);
  neorv32_uart0_printf("BENCH demo run (4 ch, 0.2 s incl. table signal generation) %u cycles\n", c_demo);
  neorv32_uart0_printf("XPHASOR NEORV32 TEST: %s (%u checks, %u errors)\n", errors ? "FAIL" : "PASS", checks, errors);
  return 0;
}
