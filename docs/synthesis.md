> Medições históricas do SoC anterior; os números atuais estão no README e na página da extensão.
>
> Historical measurements of the previous SoC; the current numbers are in the README and on the extension page.

# Synthesis: cost on a Lattice ECP5

No FPGA board was used. These are synthesis and place-and-route results from the open flow
(GHDL → Verilog, Yosys `synth_ecp5`, nextpnr-ecp5) for an LFE5U-45F, CABGA381, speed grade 6,
with a 100 MHz target and three placement seeds. `fpga/core_alone.sh` and
`fpga/ecp5-compare/compare.sh` reproduce them; the raw outputs are `fpga/core_alone_stat.txt`,
`fpga/core_alone_fmax.txt` and `fpga/ecp5-compare/results.txt`. Configuration: NS = 80, NCH = 8.

## The unit alone

`rtl/xphasor_core.vhd` synthesized out of context:

| LUT4 | CCU2C | Flip-flops | LUT RAM (DPR16X4) | Block RAM (DP16KD) | DSP (MULT18X18D) | Fmax (seeds 1 / 2 / 3) |
| ---: | ---: | ---: | ---: | ---: | ---: | --- |
| 1,303 | 175 | 859 | 72 | 2 | 2 | 95.7 / 95.6 / 93.6 MHz |

Where it goes:

- **Delay line**, 8 channels × 128 slots × 16 bits (the address is {channel, phase index}, so
  NS = 80 leaves 48 slots per channel unused): one block RAM.
- **Twiddle ROM**, 80 × 32 bits: one block RAM.
- **Accumulators**, 8 channels × 6 × 48 bits: LUT RAM (the 72 DPR16X4).
- **Two 17 × 16 multipliers** (real and imaginary product): two DSP blocks.
- **The adders** of S1 and both windows, 48 bits wide: most of the CCU2C carry cells. The
  flip-flops are the operand and pipeline registers (one operation in flight, five stages).

Timing drove one change. The first version fed the ROM output straight into the multiplier:
block RAM clock-to-output (5.8 ns) plus routing plus the multiplier made a 14 ns path and
71–75 MHz. One 32-bit register between them (the twiddle is read a cycle early anyway) raised
the unit to 94–96 MHz with no change in latency.

## Inside the NEORV32 SoC (v1.13.8.2)

The SoC is the same in every variant: RV32IMC, fast multiplier and barrel shifter, 16 KB IMEM,
8 KB DMEM, two UARTs, 16 GPIO, SPI, CLINT, WDT and the bootloader, Zbb off
(`fpga/ecp5-compare/soc_wrapper.vhd.in`).

| Variant | LUT4 | CCU2C | Flip-flops | EBR | DSP | Fmax, seeds 1 / 2 / 3 |
| --- | ---: | ---: | ---: | ---: | ---: | --- |
| base (no CFU) | 3,782 | 414 | 1,853 | 14 | 4 | 82.7 / 82.0 / 81.1 MHz |
| + NEORV32's example CFU (control) | 4,215 | 510 | 2,145 | 14 | 4 | 70.0 / 79.4 / 78.2 MHz |
| **+ Xphasor** | **4,845** | **589** | **2,746** | **16** | **6** | **74.1 / 75.6 / 79.3 MHz** |

- **Cost of Xphasor:** +1,063 LUT4, +175 CCU2C, +893 flip-flops, +72 LUT-RAM cells, +2 block
  RAMs and +2 DSPs. The SoC uses 16.0 % of the device's logic cells (7,009 of 43,848
  TRELLIS_COMB after packing), against 11.7 % for the base. That is about three times the cost of
  Xsatlink (+346 LUT4): the unit holds 8 channels of state, two 48-bit complex windows each.
- **Timing:** in all three seeds, the critical path is the NEORV32's own multiplier
  (`neorv32_prim_mul`), not Xphasor. Seed by seed, the SoC loses 2–9 MHz against the base, the
  same kind of loss the stock example CFU causes (3–13 MHz): placement of a larger design, not a
  slow path in the unit, which closes at 94–96 MHz alone.

Budget for scale (not synthesized): NCH = 16 doubles the accumulators (LUT RAM) and the delay
line (one block RAM up to 64 slots per channel, two up to 128); NS = 128 or 256 grows the delay
line and the ROM, not the logic.
