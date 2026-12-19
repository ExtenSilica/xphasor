> Medições históricas do SoC anterior; os números atuais estão no README e na página da extensão.
>
> Historical measurements of the previous SoC; the current numbers are in the README and on the extension page.

# Benchmarks: cycles on the NEORV32

All numbers come from the firmware in `examples/neorv32/` running on the complete NEORV32
v1.13.8.2 processor in GHDL simulation: the stock `sim/neorv32_tb.vhd` configuration in
single-core mode (`-gDUAL_CORE_EN=false`), RV32IMC and more, **fast (DSP) multiplier**, barrel
shifter, I-cache and D-cache, 100 MHz, with this package's CFU installed (NS = 80, NCH = 8).
Cycles are read from `mcycle`. Raw output: `examples/neorv32/results_neorv32_v1.13.8.2.txt`.

## What the firmware checks first

- 700 golden vectors on the real instructions (a prefix of the stateful sequence).
- Reserved encodings (funct3 = 1xx, CUSTOM-1) trap and leave the phase index unchanged. The
  trap comes after the CFU timeout: 1,005 cycles against 492 for a decode-time illegal instruction.
- The demo PMU run (`examples/pmu_demo.h`, 4 channels, 59.8 Hz, 0.2 s) prints **the same lines
  and checksum as the software model** (`tests/expected_fw.txt`): the hardware and the C model
  agree bit for bit through the whole chain, report values included.
- After the benchmark, the software implementation and the unit hold identical S1, A and B for
  all 8 channels (48 values of 64 bits, 96 checks).

Total: 800 checks, 0 errors.

## The task

8 channels, 160 sample periods (2 cycles at 80 samples per cycle), pseudo-random 16-bit samples,
both windows open: steady operation at 60 reports per second. Per sample period, every channel's
sample enters the sliding DFT and both windows.

| Implementation | What it is |
| --- | --- |
| sw | straightforward C, `-O2`: delay line in RAM, 64-bit accumulators for S1, A and B (`(int64_t)d * T`), the unit's twiddle table read back once. The same results as the unit, exactly |
| xphs | one `phs.push` per channel, one `phs.tick` per sample period |

A 32-bit software version would be faster but not equivalent: with 16-bit samples and twiddles,
S1 needs up to 38 bits at NS = 80, and scaling the products down breaks the exact cancellation
the recursion relies on (it drifts). We did not measure it.

## Results

| Implementation | Cycles (1,280 channel-samples) | Per channel-sample |
| --- | ---: | ---: |
| sw | 380,786 | 297.4 |
| **xphs** | **36,493** | **28.5** |

These counts time only the per-sample loop. The gain of a whole call, measured on the ExtenSilica
server, is 4.8× in time (see the README). The 28.5 cycles include the
load of the sample, the instruction (5-cycle latency in the unit), the loop and one eighth of a
`phs.tick`. The scope study predicted 29.1–32.5 cycles from a stand-in instruction (on the dual-core
configuration); the real one came in at 28.5.

One report for 8 channels (reading A and B through the unit, CORDIC, frequency, ROCOF,
magnitude compensation, all in integers on RV32IMC) takes 24,035 cycles, about 3,000 per channel.

## What it means for a PMU

8 channels × 80 samples per cycle × 60 Hz = 38,400 channel-samples per second, 60 reports per
second, on a 100 MHz core:

| | Per-sample loop | Reports | CPU load |
| --- | ---: | ---: | ---: |
| sw | 11.4 M cycles/s | 1.4 M cycles/s | **12.9 %** |
| xphs | 1.1 M cycles/s | 1.4 M cycles/s | **2.5 %** |

The whole measurement path costs **5.1× less** CPU. Once the per-sample work moves into the
unit, the report chain (57 % of what is left) dominates; it runs at the report rate and is
ordinary software, so it can be optimized without changing the hardware.

Not measured: a NEORV32 without the fast multiplier (the serial multiplier makes each of the
software's four 32 × 32 → 64-bit products far slower, so the gain would be larger), other
cores, and an optimized assembly version of the software loop.
