# Measurement quality against the P class

`study/study.py` runs the P-class tests of IEC/IEEE 60255-118-1 on the **bit-exact golden
model of the unit plus the integer report chain of `sw/xphasor.h`** (its Python port,
`tests/pmu_chain.py`, reproduces the C demo bit for bit: `tests/run.sh`, stage 5). So the
numbers below are what the firmware computes, not an idealized algorithm. Configuration: 60 Hz,
NS = 80 (4,800 samples/s), 16-bit samples, rated signal = 50 % of full scale, 60 reports/s,
windows A + B. It takes a few seconds; `study/summary.md` and `study/results.json` are its output.

**This is simulation.** The signals are ideal sines quantized to 16 bits. A real PMU adds the
analog front end (anti-alias filter, ADC noise and nonlinearity, gain and phase errors of the
transformers) and the time error of the sample clock. Those consume part of the 1 % TVE budget
and are not modelled here.

## Results

| Test (P class) | Worst TVE | Worst FE | Worst RFE | Limits (TVE / FE / RFE) |
| --- | --- | --- | --- | --- |
| Frequency 58–62 Hz, 41 points | 0.0019 % | 0.00009 Hz | 0.0086 Hz/s | 1 % / 0.005 Hz / 0.4 Hz/s |
| Voltage 80–120 % of rated | 0.0012 % | 0.00009 Hz | 0.0097 Hz/s | 1 % / 0.005 Hz / 0.4 Hz/s |
| Harmonics 1 %, orders 2–39 | 0.0012 % | < 0.00001 Hz | < 0.0001 Hz/s | 1 % / 0.005 Hz / 0.4 Hz/s |
| Modulation kx = ka = 0.1, fm 0.1–2 Hz | 0.060 % | 0.021 Hz | 0.53 Hz/s | 3 % / 0.06 Hz / 3 Hz/s |
| Modulation ka = 0.1 only | 0.040 % | 0.021 Hz | 0.52 Hz/s | 3 % / 0.06 Hz / 3 Hz/s |
| Frequency ramp ±1 Hz/s over ±2 Hz | 0.017 % | 0.0084 Hz | 0.046 Hz/s | 1 % / 0.01 Hz / 0.1 Hz/s |

Also: phase sweep −180°…180°, worst TVE 0.0007 %; current 10–200 % of rated (TVE limit 1 %),
worst TVE 0.0076 % at 10 %.

| Step (40 equivalent-time offsets) | Phasor response | Frequency response | ROCOF response | Delay | Overshoot |
| --- | --- | --- | --- | --- | --- |
| P-class limit | 1.70 cycles | 3.50 cycles | 4.00 cycles | 4.17 ms | 5 % |
| Magnitude +10 % | 1.07 cycles | 2.72 cycles | 3.70 cycles | 0.32 ms | 0.01 % |
| Phase +10° | 1.42 cycles | 2.83 cycles | 3.80 cycles | 1.47 ms | 0.00 % |

Reporting latency: the time tag is the centre of both windows, 89 samples (18.5 ms) before the
last sample used; the P-class limit at 60 reports/s is 2/Fs = 33.3 ms.

![Share of each limit used](../study/margins.png)

## What the numbers say

- **Steady state is far inside the limits.** TVE uses under 0.2 % of its budget. The integer
  arithmetic is not the limiting factor: in the scope study, 16-bit twiddles cost 0.001 % TVE
  against floating point, and the sliding DFT is exact (no drift).
- **Harmonics are rejected exactly at nominal frequency.** The triangle has double zeros at
  every harmonic of f₀; the quarter-cycle average adds more. Orders above 39 alias at NS = 80
  (Nyquist is the 40th): the anti-alias filter in front of the ADC must remove them, as in any
  sampled PMU. NS = 128 moves the limit to the 63rd.
- **The tight margins are dynamic and come from the reporting rate, not the unit:** the ROCOF
  response to a step (95 % of the limit), the phasor response to a phase step (84 %), and the
  frequency error during a ramp (84 %). Frequency and ROCOF are differences of report-rate
  angles; a better estimator in software would gain margin. We tried a central difference over
  two reports for ROCOF: less noise, but the ramp RFE rose to 0.27 Hz/s (over the 0.1 limit)
  and the ROCOF response to 5.1 cycles. It was dropped.
- **ROCOF noise grows as the signal shrinks.** At 61.3 Hz, the ROCOF error from 16-bit
  quantization alone is 0.004 Hz/s at rated level, 0.010 Hz/s at 50 % of rated, 0.05 Hz/s at
  10 %. The 2018 limit (0.4 Hz/s) is far away; the 0.01 Hz/s of the superseded 2011 text is not
  for small signals. The magnitude tests of the standard check TVE only.
- **The first report after `phs.sync` has no frequency** and is not magnitude-compensated
  (0.38 % TVE at ±2 Hz); `xphs_out_t.flags` marks it. Discard reports until bit 0 is set.

## Limits used, and their source

The limits are those of the P class in the current edition, IEC/IEEE 60255-118-1:2018. We read
the 2011 text (IEEE C37.118.1-2011) directly. For the 2018 values that differ from it (the
steady-state ROCOF limit of 0.4 Hz/s instead of 0.01, and the step-response thresholds TVE 1 %,
FE 5 mHz, RFE 0.4 Hz/s) we relied on published papers that test against the 2018 edition, not
on the standard's text. The ramp limits (FE 0.01 Hz, RFE 0.1 Hz/s) are the 2011 values, the
stricter reading. A revision of the standard was authorized in November 2025: limits may change.

Not tested here: out-of-band interference (no P-class requirement), the M class (needs longer
filters), reporting rates below 60/s (supported by the scheduler and the host test, but the
study runs at 60), 50 Hz systems (same mathematics with NS·50 samples/s), and noise and front-
end errors.
