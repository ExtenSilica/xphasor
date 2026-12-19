> Medições históricas do SoC anterior; os números atuais estão no README e na página da extensão.
>
> Historical measurements of the previous SoC; the current numbers are in the README and on the extension page.

# Xphasor specification, version 0.1.0

Xphasor adds four RV32 instructions for the signal-processing core of a phasor measurement
unit (PMU) on a small RISC-V core. Per channel and sample, one instruction updates a one-cycle
sliding DFT of the fundamental and two window sums. A window of one nominal cycle of that DFT
is the 2-cycle triangular filter of the P-class reference model of IEC/IEEE 60255-118-1. Two
windows a quarter cycle apart, added, cancel the ripple at twice the fundamental.

The unit does not compute frequency, ROCOF, magnitude or angle. Software does that at the
reporting rate (at most 60 times per second) from the window sums, with the integer chain in
`sw/xphasor.h`. The unit does not replace the analog front end: the anti-alias filter, the
ADC and a sample clock locked to UTC (GNSS) are the system's job.

## 1. Encoding

All four instructions are R-type in the CUSTOM-0 major opcode (`0001011`) with
`funct7 = 0000010`.

| Mnemonic | funct3 | Operation |
| --- | --- | --- |
| `phs.push rd, rs1, rs2` | `000` | sample `rs1[15:0]` of channel `rs2`: sliding DFT and window update; `rd` ← sample leaving the window |
| `phs.tick rd, rs1` | `001` | end of the sample period: phase index, window gates and clears from `rs1`; `rd` ← new phase index |
| `phs.rd rd, rs1, rs2` | `010` | read S1, A or B of channel `rs2` (selector `rs1`), or the info word |
| `phs.sync rd, rs1` | `011` | phase index ← `rs1`, clear all state; `rd` ← previous phase index |
| reserved | `1xx` | raises illegal instruction (see 7) |

Any other `funct7` in CUSTOM-0 is outside Xphasor and, in the NEORV32 integration, raises
illegal instruction. ExtenSilica packages keep their encodings apart by `funct7`: Xcrcind uses
`0000000`, Xsatlink `0000001`, Xphasor `0000010`.

```asm
.insn r CUSTOM_0, 0, 2, rd, rs1, rs2   # phs.push
.insn r CUSTOM_0, 1, 2, rd, rs1, x0    # phs.tick
.insn r CUSTOM_0, 2, 2, rd, rs1, rs2   # phs.rd
.insn r CUSTOM_0, 3, 2, rd, rs1, x0    # phs.sync
```

## 2. Parameters

Two implementation parameters, fixed at synthesis (VHDL generics) and readable through the
info word:

| Parameter | Range | Default | Meaning |
| --- | --- | --- | --- |
| `NS` | 2–256 | 80 | samples per nominal cycle (window length). 80 gives 4,800 samples/s at 60 Hz, 4,000 at 50 Hz |
| `NCH` | 1, 2, 4, 8, 16 | 8 | channels |

The nominal frequency f₀ is not a parameter of the unit: the sample rate is NS·f₀. Use an NS
that is a multiple of 8, so that the quarter-cycle offset (NS/4) and the time tag of the two
windows together (NS/8 between their centres) fall on samples.

## 3. State

| State | Width | Meaning |
| --- | --- | --- |
| `m` | ⌈log₂ NS⌉ | phase index, 0..NS−1 |
| `fill` | ⌈log₂ NS⌉ + 1 | sample periods since `phs.sync`, saturates at NS |
| `gA`, `gB` | 1 each | window gates for the current sample period |
| `ring[ch][0..NS−1]` | 16 each | delay line: the last NS samples of each channel |
| `S1[ch]`, `A[ch]`, `B[ch]` | 2 × 48 each | complex accumulators (real, imaginary), two's complement |

Twiddle table (a ROM, computed at synthesis):
**T[m] = (rnd(32767·cos(2πm/NS)), rnd(−32767·sin(2πm/NS)))**, where rnd rounds half away
from zero.

Reset: `m = fill = gA = gB = 0`; S1, A and B read as 0; the delay line counts as zeros.

## 4. Instructions

### 4.1 `phs.push rd, rs1, rs2`

```
x   = sext(rs1[15:0])                         # 16-bit sample; rs1[31:16] ignored
ch  = rs2 mod NCH                             # low log2(NCH) bits
old = ring[ch][m] if fill == NS else 0
ring[ch][m] = x
d   = x − old                                 # 17 bits
S1[ch] += d · T[m]                            # 48-bit wrap-around
if gA: A[ch] += S1[ch]                        # the updated S1
if gB: B[ch] += S1[ch]
rd  = sext(old)
```

Because the update adds and removes the same integer products, **S1[ch] equals the direct sum
Σ ring[ch][i]·T[i] at all times**, exactly. There is no recursive rounding and no drift, which
is the usual weakness of sliding DFTs in fixed point. S1 is the demodulated sum over the last
NS samples with the phase referenced to the sample at which `m` was 0: with `phs.sync` issued
at the PPS edge, that is UTC.

`rd` returns the sample that left the window, useful for running sums such as an RMS.

Use protocol: push every channel exactly once per sample period, then `phs.tick`. The result is
defined for any sequence (the golden model defines it), but S1 is a one-cycle DFT only under
this protocol.

### 4.2 `phs.tick rd, rs1`

```
m    = (m + 1) mod NS
fill = min(fill + 1, NS)
gA   = rs1[0];  gB = rs1[1]                   # gates for the next sample period
if rs1[2]: A[all channels] = 0
if rs1[3]: B[all channels] = 0
rd   = m
```

`rs1[31:4]` ignored. Clears act before the next push, so a window can be read after its last
sample and cleared and reopened in the same tick.

### 4.3 `phs.rd rd, rs1, rs2`

`ch = rs2 mod NCH`.

| `rs1[2:1]` | `rs1[0]` | `rs1[3] = 0` | `rs1[3] = 1` |
| --- | --- | --- | --- |
| 00 | 0 / 1 | S1 real / imaginary, bits [31:0] | sext(bits [47:32]) |
| 01 | 0 / 1 | A real / imaginary, bits [31:0] | sext(bits [47:32]) |
| 10 | 0 / 1 | B real / imaginary, bits [31:0] | sext(bits [47:32]) |
| 11 | 0 | info: `NS \| NCH << 16 \| (fill == NS) << 31` | same |
| 11 | 1 | `m` | same |

`rs1[31:4]` ignored. Two reads give the full 48-bit value; `xphs_read()` returns it as `int64_t`.

### 4.4 `phs.sync rd, rs1`

```
rd   = m
m    = rs1 if rs1 < NS else 0                 # unsigned compare of the full register
fill = 0;  gA = gB = 0
S1, A, B = 0 for all channels                 # the delay line counts as zeros until refilled
```

Issue it at the PPS edge, before pushing the sample taken at that edge, with the sample's
phase index (0 when the sample rate is an integer multiple of f₀ and one sample falls on the
second). `fill` then masks the stale delay line for NS sample periods, so the first NS samples
see an all-zero history.

### 4.5 Latency and timing

Every operation completes 5 cycles after it starts, one operation at a time (the CPU waits).
All operations finish well inside the NEORV32's 512-cycle co-processor limit. Clears of all
channels (`phs.tick` with clear bits, `phs.sync`) take one cycle: they set per-channel flags,
and a flagged accumulator reads as 0 until its channel's next push writes it.

## 5. Meaning of the windows

With all gates on, window A over the NS samples ending at sample *e* is

  A = Σⱼ₌₀^{NS−1} S1(e−j) = Σᵢ x(i)·T[i mod NS]·(NS − |i − c|),  c = e − NS + 1,

the 2-cycle triangular filter with weights NS − |k| over 2·NS − 1 samples. This is the P-class
reference filter of IEC/IEEE 60255-118-1 (weights 1 − 2|k|/(N + 2) with N = 2(NS − 1)), which
the standard also describes as a one-cycle Fourier conversion followed by a one-cycle average.

Window B over the NS samples ending a quarter cycle earlier (*e* − NS/4) has the same filter,
centred NS/4 samples earlier. Off nominal frequency, both carry a small ripple at 2·f₀ from the
negative-frequency image; a quarter cycle apart, the two ripples have opposite sign. **P = A + B**
cancels it at a cost of NS/8 samples of extra latency. In the floating-point scope study the
ROCOF error at 58–62 Hz fell from 0.029 to 0.0008 Hz/s.

For a sine of amplitude *a* LSB at f₀, |P| = 32767·a·NS², and the phase of P is the
synchrophasor angle at the time tag, the centre of both windows: *e* − (NS − 1) − NS/8. Off
nominal, the filter attenuates the magnitude by sinc²·cos(πδ/4), δ = Δf/f₀; the report chain
compensates it from the measured frequency.

## 6. Software reporting chain (`sw/xphasor.h`)

The unit stops at the window sums; the header gives an integer chain for the rest, so a core
without an FPU reports without floating point:

- `xphs_schedule(n, step, &a_done, &b_done)` returns the `phs.tick` control word for reports
  every `step` samples (`step` = NS·f₀/fps, `step` ≥ NS, so at most f₀ reports per second) and
  says when A or B is complete. Reports before `XPHS_FIRST_VALID` include the fill phase.
- `xphs_report()` normalizes P to 29 bits, runs a 30-iteration CORDIC (angle, magnitude),
  derives the frequency deviation from the angle advance since the previous report, ROCOF from
  the frequency change, and compensates the magnitude for the filter attenuation. Outputs:
  magnitude in ppm of the full-scale rms, angle in µdeg, Δf in µHz, ROCOF in µHz/s, with flags
  for the first two reports (no frequency yet, no ROCOF yet).

Positive-sequence and per-phase combinations, the C37.118.2 frames and the clock discipline are
outside this package.

## 7. Reserved encodings and errors

- `funct3 = 1xx` with `funct7 = 0000010`: reserved. The NEORV32 integration never completes
  them, so the CPU raises an illegal-instruction exception after its co-processor timeout
  (about 1,000 cycles in total on v1.13.8.2 against about 500 for a decode-time illegal
  instruction). They do not change the state.
- Channel numbers wrap (`rs2 mod NCH`): software must keep them below NCH.
- Accumulators wrap at 48 bits. With 16-bit samples, |S1| < NS·2³⁰ and one full window
  |A| < NS²·2³⁰ (2⁴²·⁶ at NS = 80). A gate left open for W samples reaches W·NS·2³⁰, so at
  NS = 80 it wraps after about 1,600 samples (20 nominal cycles). Windows longer than a few cycles are not a use of this version.

## 8. Prior art and what is new

Nothing in the signal processing is new, and this package does not claim it is:

- **The filter** is the P-class reference filter of IEC/IEEE 60255-118-1, which the standard
  itself describes as a one-cycle Fourier conversion followed by a one-cycle average.
- **The sliding DFT with the modulation folded into the twiddle index** (so the recursion never
  rotates the accumulator) is the modulated sliding DFT (K. Duda, IEEE Signal Processing
  Magazine, 2010). Exactness in integer arithmetic follows from adding and removing the same
  products; it is a property of the arithmetic, not an invention.
- **Cancelling the negative-frequency image with a copy delayed by a quarter period** is the idea
  of the delayed in-quadrature interpolated DFT (C. García-Veloso, M. Paolone, J. M. Maza-Ortega,
  arXiv 2304.07634). Xphasor applies it to the two window outputs.
- **PMUs on FPGAs and microcontrollers** are common, with dedicated hardware or with software on
  general-purpose cores; open platforms exist (OpenPMU). **Complex multiply instructions** exist
  in several ISAs and custom RISC-V extensions.

What we did not find, in an open-web search (not a formal patent search): a processor
instruction-set extension whose instruction is the per-sample, per-channel update of a
synchrophasor estimator — delay line, twiddle table, exact sliding DFT and the standard's
window filter in one instruction — so that a small RISC-V core runs the P-class reference
filter for many channels at a fraction of its time. The contribution is that interface, its
exact integer semantics, and the measurements in `docs/quality.md`, `docs/benchmarks.md` and
`docs/synthesis.md`.
