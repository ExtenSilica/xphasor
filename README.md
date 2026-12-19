# Xphasor: synchrophasor (PMU) instructions for RISC-V

Four RISC-V instructions that run the signal processing of a **phasor measurement unit** on a
small core: per channel and sample, one instruction updates an exact integer sliding DFT and
the **P-class reference filter of IEC/IEEE 60255-118-1**. Software reads the result at the
reporting rate and computes magnitude, angle, frequency and ROCOF in integers.

**ISA:** RV32I or later · **Standard status:** custom · **Opcode:** CUSTOM-0, `funct7 = 0000010` · **License:** Apache-2.0

**DOI:** [10.5281/zenodo.25167803](https://doi.org/10.5281/zenodo.25167803) · **Paper:** [10.5281/zenodo.25400616](https://doi.org/10.5281/zenodo.25400616)

| Mnemonic | funct3 | Operation |
| --- | --- | --- |
| `phs.push rd, rs1, rs2` | 000 | sample of channel `rs2`: delay line, exact sliding DFT (S1), window sums A and B; returns the sample leaving the window |
| `phs.tick rd, rs1` | 001 | end of the sample period: phase index, window gates and clears |
| `phs.rd rd, rs1, rs2` | 010 | read S1, A or B (48 bits, two reads) or the info word |
| `phs.sync rd, rs1` | 011 | align the phase index at the PPS edge and clear the state |

Parameters (VHDL generics): `NS` samples per nominal cycle (default 80: 4,800 samples/s at
60 Hz) and `NCH` channels (default 8). Full definition: [`docs/spec.md`](docs/spec.md).
Resumo em português: [`docs/LEIAME.md`](docs/LEIAME.md).

## Results

- **Quality.** On the bit-exact model with the firmware's integer chain, every P-class test we
  ran passes: steady-state TVE ≤ 0.002 % (limit 1 %), harmonics, modulation, ramps and steps.
  The tightest margins are dynamic and come from report-rate differencing in software: ROCOF
  step response 3.8 cycles (limit 4.0), frequency error in a ±1 Hz/s ramp 0.0084 Hz (limit
  0.01). Simulation, with ideal 16-bit samples. ([`docs/quality.md`](docs/quality.md))
- **Speed.** **2.2× faster** in time than the fastest software we know (ExtenSilica server, NEORV32 v1.13.8.2, ECP5 LFE5U-45F, five place-and-route seeds).
  Over 8 channels and 160 sample periods, a folded DFT of the whole block in C takes 46,024 cycles
  and the extension takes 20,481, both with an empty call of 34 cycles. At the median Fmax of each
  core that is 565.057 µs against 256.260 µs. The software has no tables besides 320 bytes of DFT
  coefficients, but it needs the block in memory; the extension takes the samples as they arrive.
  Both sides are in [`examples/server/`](examples/server/). Earlier versions of this page showed 4.8×. That comparison used software that was not the fastest one we know; the erratum is on the [extension page](https://extensilica.com/package/xphasor).
- **Cost.** Inside the same SoC: **+988 LUT4, +893 flip-flops, 2 block RAMs, 2 multipliers**.
  Median Fmax goes from 81.39 to 79.79 MHz, inside the spread between seeds.
- **Agreement.** The RTL inside the complete NEORV32, the C software model and the Python model
  used by the study print the same reports, bit for bit.

What is new is the interface, not the mathematics: the filter is the standard's, the sliding DFT
is Duda's, the quarter-cycle cancellation is known. See `docs/spec.md`, section 8.

## What is in the package

| Path | Content |
| --- | --- |
| `docs/spec.md` | Encoding, state, semantics, windows, report chain, reserved encodings, prior art |
| `docs/quality.md` | P-class study: steady state, harmonics, modulation, ramps, steps |
| `docs/benchmarks.md` | Cycle counts on the NEORV32 against a 64-bit C implementation |
| `docs/synthesis.md` | Area and Fmax on an ECP5: the unit alone and inside the SoC |
| `rtl/xphasor_core.vhd` | Portable VHDL core (no SoC or vendor dependency) |
| `rtl/neorv32/` | NEORV32 CFU adapter and generated single-file drop-ins (v1.13.8.2+ and `legacy/`) |
| `rtl/tb/` | GHDL testbench (drop-in and a second configuration) and generated vectors |
| `sw/xphasor.h` | C intrinsics (`.insn`), bit-exact software model, scheduler, integer report chain |
| `examples/demo.c`, `examples/pmu_demo.h` | Three-phase voltage plus a current, 59.8 Hz, reports at 30/s |
| `examples/neorv32/` | Self-test, hardware demo and benchmark firmware for the NEORV32, plus its raw output |
| `study/` | Quality study, results, summary and figure |
| `fpga/` | Scripts and SoC wrapper to reproduce the synthesis numbers, plus raw results |
| `tests/` | Golden model, Python report chain, vector generator, vectors, expected outputs, test runner |
| `paper/` | Preprint (PDF and LaTeX source), its raw data and the script that draws its figures |
| `opcodes.json`, `opcodes.h` | Machine-readable encodings |

## Run and test

```bash
xsil run .     # builds examples/demo.c against the software model and runs it
xsil test .    # model, generated files, C model, demo, Python chain, GHDL testbenches, mutation
```

Without the CLI: `sh sim/run.sh` and `sh tests/run.sh`. The test runner reports PASS, FAIL or
SKIPPED for each stage. A PARTIAL PASS means some stage could not run.

## Use it on the NEORV32

1. Copy `rtl/neorv32/neorv32_cpu_alu_cfu.vhd` over `rtl/core/neorv32_cpu_alu_cfu.vhd` in your
   NEORV32 tree (before v1.13.8.2: `rtl/neorv32/legacy/neorv32_cpu_alu_cfu.vhd`). Change `NS`
   and `NCH` in the generic map if needed, and the same values in `XPHS_NS` / `XPHS_NCH`.
2. Set `RISCV_ISA_Xcfu => true` on the processor.
3. Lock the ADC sample clock to NS·f₀ from a GNSS-disciplined reference, call `xphs_sync(0)` at
   the PPS edge, then per sample: `xphs_push()` for each channel, `xphs_schedule()` and
   `xphs_tick()`; read A and B when the scheduler says so and call `xphs_report()`.
   `examples/pmu_demo.h` is a complete loop.

Reserved encodings raise the illegal-instruction exception only after the NEORV32 CFU timeout,
not at decode. See `docs/spec.md`, section 7.

## Status

| Target | Status |
| --- | --- |
| Portable VHDL core | working, verified in GHDL (two configurations, mutation check) |
| NEORV32 RTL (v1.13.8.2) | working, verified in GHDL (unit and full system with firmware) |
| NEORV32 RTL (legacy, < v1.13.8.2) | generated from the same sources; elaborates in the full v1.13.7.6 processor with the CFU enabled (GHDL), not simulated with firmware |
| C intrinsics, software model, report chain | working |
| FPGA board, real ADC, GNSS clock | not tested on hardware |
| P-class compliance | simulated with ideal signals; not certified |

Out of scope in 0.1.0: harmonic phasors, M-class filtering, C37.118.2 framing,
positive-sequence computation, clock discipline.
