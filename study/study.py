#!/usr/bin/env python3
"""Xphasor quality study: P-class tests of IEC/IEEE 60255-118-1:2018, run on the bit-exact golden model
plus the integer reporting chain of sw/xphasor.h (tests/pmu_chain.py), i.e. the arithmetic of the
firmware. 60 Hz, NS = 80 (4800 samples/s), 16-bit samples, rated = 50 % of full scale.

  python3 study/study.py        -> study/results.json, study/summary.md   (about 2 minutes)
"""
import json, math, sys, time
from pathlib import Path
import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "tests"))
from xphasor_ref import Unit                      # noqa: E402
from pmu_chain import Chain, read48               # noqa: E402

F0, NS = 60.0, 80
FS = F0 * NS
RATED = 0.5                                       # rated peak as a fraction of full scale
PPM_FS = 1e6 / math.sqrt(2)                       # rms of a full-scale sine, in ppm


def run(signals, seconds, fps=60, ns=NS):
    """signals: list (<= 8) of functions t(np.array) -> (x in FS units, true phasor (complex, rms
    in FS units), true f, true rocof). Returns per channel a list of report dicts."""
    nch = len(signals)
    u = Unit(ns, 8)
    c = Chain(ns, int(F0))
    step = int(ns * F0) // fps
    n_s = int(seconds * FS)
    t = np.arange(n_s) / FS
    xs = []
    for sig in signals:
        x = sig(t)[0]
        xs.append(np.clip(np.round(x * 32767), -32768, 32767).astype(np.int64).tolist())
    tr = [dict(ang=0, df=0, have=0) for _ in range(nch)]
    bsave = [(0, 0)] * nch
    out = [[] for _ in range(nch)]
    u.sync(0)
    for n in range(n_s):
        for ch in range(nch):
            u.push(xs[ch][n] & 0xFFFF, ch)
        ctrl, ad, bd = c.schedule(n, step)
        if bd:
            bsave = [(read48(u, 2, 0, ch), read48(u, 2, 1, ch)) for ch in range(nch)]
        if ad and n >= c.first_valid:
            ttag = (n - c.lag) / FS
            for ch in range(nch):
                mag, ang, df, rocof, flags = c.report(tr[ch], read48(u, 1, 0, ch) + bsave[ch][0],
                                                      read48(u, 1, 1, ch) + bsave[ch][1], fps)
                _, ph, f, rf = signals[ch](np.array([ttag]))
                est = mag / PPM_FS * math.sqrt(0.5) * np.exp(1j * ang * 1e-6 * math.pi / 180)
                tve = abs(est - ph[0]) / abs(ph[0])
                out[ch].append(dict(t=ttag, tve=tve, fe=df * 1e-6 + F0 - f[0], rfe=rocof * 1e-6 - rf[0], flags=flags))
        u.tick(ctrl)
    return out


def tone(f, amp=RATED, phi=0.3, harm=None):
    def s(t):
        x = amp * np.cos(2 * np.pi * f * t + phi)
        if harm:
            h, a = harm
            x = x + a * amp * np.cos(2 * np.pi * h * F0 * t + 0.7 * h)
        ph = amp / math.sqrt(2) * np.exp(1j * (2 * np.pi * (f - F0) * t + phi))
        return x, ph, np.full_like(t, f), np.zeros_like(t)
    return s


def modulated(fm, kx, ka, amp=RATED):
    w = 2 * np.pi * fm
    def s(t):
        x = amp * (1 + kx * np.cos(w * t)) * np.cos(2 * np.pi * F0 * t + ka * np.cos(w * t - np.pi))
        ph = amp / math.sqrt(2) * (1 + kx * np.cos(w * t)) * np.exp(1j * ka * np.cos(w * t - np.pi))
        f = F0 - ka * w / (2 * np.pi) * np.sin(w * t - np.pi)
        rf = -ka * w * w / (2 * np.pi) * np.cos(w * t - np.pi)
        return x, ph, f, rf
    return s


def ramp(rate, t0=0.25, f_start=None, amp=RATED):
    f_start = F0 if f_start is None else f_start
    def s(t):
        tt = np.maximum(t - t0, 0)
        theta = 2 * np.pi * (f_start * t + rate * tt * tt / 2)
        x = amp * np.cos(theta)
        ph = amp / math.sqrt(2) * np.exp(1j * (theta - 2 * np.pi * F0 * t))
        f = f_start + rate * tt
        rf = np.where(t > t0, rate, 0.0)
        return x, ph, f, rf
    return s


def step(kind, ts, amp=RATED, phi=0.3):
    def s(t):
        on = t >= ts
        m = amp * np.where(on, 1.1, 1.0) if kind == "mag" else np.full_like(t, amp)
        p = phi + (np.where(on, np.pi / 18, 0.0) if kind == "ph" else 0.0)
        x = m * np.cos(2 * np.pi * F0 * t + p)
        return x, m / math.sqrt(2) * np.exp(1j * p), np.full_like(t, F0), np.zeros_like(t)
    return s


def worst(reps, skip=3, key=("tve", "fe", "rfe"), tmin=None, tmax=None):
    r = {}
    sel = reps[skip:]
    if tmin is not None:
        sel = [x for x in sel if tmin <= x["t"] <= tmax]
    r["tve"] = max(x["tve"] for x in sel) * 100
    fsel = [x for x in sel if x["flags"] & 1]
    rsel = [x for x in sel if x["flags"] & 2]
    r["fe"] = max(abs(x["fe"]) for x in fsel) if fsel else None
    r["rfe"] = max(abs(x["rfe"]) for x in rsel) if rsel else None
    return r


def batched(sigs, seconds, fps=60):
    out = []
    for i in range(0, len(sigs), 8):
        out += run(sigs[i:i + 8], seconds, fps)
    return out


def main():
    t_start = time.time()
    R = {"config": dict(f0=F0, NS=NS, fs=FS, rated_fraction_of_FS=RATED, reports_per_s=60)}
    # P-class limits of the 2018 edition (steady-state ROCOF 0.4 Hz/s; step response times measured
    # against TVE 1 %, FE 5 mHz, RFE 0.4 Hz/s). The superseded 2011 text had 0.01 Hz/s for the
    # steady-state ROCOF: reported as rfe_2011 for information. Ramp: 2011 values (FE 0.01 Hz,
    # RFE 0.1 Hz/s), the stricter reading.
    LIM = dict(steady=dict(tve=1.0, fe=0.005, rfe=0.4, rfe_2011=0.01), harm=dict(tve=1.0, fe=0.005, rfe=0.4, rfe_2011=0.01),
               mod=dict(tve=3.0, fe=0.06, rfe=3.0), ramp=dict(tve=1.0, fe=0.01, rfe=0.1),
               step=dict(resp_cycles=1.7, f_resp_cycles=3.5, rocof_resp_cycles=4.0, delay_s=1 / (4 * 60),
                         overshoot_pct=5.0, thresholds=dict(tve_pct=1.0, fe_hz=0.005, rfe_hz_s=0.4)))
    R["limits_P_class"] = LIM

    # frequency range f0 +- 2 Hz (rated magnitude)
    freqs = [round(F0 - 2 + 0.1 * k, 2) for k in range(41)]
    res = batched([tone(f, phi=0.3 + 0.1 * k) for k, f in enumerate(freqs)], 1.0)
    R["freq_range"] = [dict(f=f, **worst(r)) for f, r in zip(freqs, res)]

    # magnitude: voltage 80-120 % and current 10-200 % of rated, at nominal and off-nominal frequency
    mags = [0.1, 0.2, 0.5, 0.8, 1.0, 1.2, 1.5, 2.0]
    res = batched([tone(F0, RATED * m) for m in mags] + [tone(61.3, RATED * m) for m in mags], 1.0)
    R["magnitude"] = [dict(rel=m, f=f, **worst(r)) for (m, f), r in
                      zip([(m, F0) for m in mags] + [(m, 61.3) for m in mags], res)]

    # phase angle sweep
    phis = [-math.pi + k * math.pi / 8 for k in range(16)]
    res = batched([tone(F0, phi=p) for p in phis], 0.6)
    R["phase"] = [dict(phi_deg=round(p * 180 / math.pi, 1), **worst(r)) for p, r in zip(phis, res)]

    # harmonics, 1 % each, h = 2..39 (Nyquist at NS = 80 is the 40th; above it an anti-alias
    # filter is needed in the analog front end, as in any sampled PMU)
    hs = list(range(2, 40))
    res = batched([tone(F0, harm=(h, 0.01)) for h in hs], 1.0)
    R["harmonics"] = [dict(h=h, **worst(r)) for h, r in zip(hs, res)]

    # modulation: kx = 0.1 / ka = 0.1 rad together, and ka = 0.1 alone; fm 0.1..2 Hz
    fms = [0.1] + [round(0.2 * k, 1) for k in range(1, 11)]
    res = batched([modulated(fm, 0.1, 0.1) for fm in fms] + [modulated(fm, 0.0, 0.1) for fm in fms], 3.0)
    R["modulation"] = [dict(fm=fm, kx=kx, ka=0.1, **worst(r, skip=6)) for (fm, kx), r in
                       zip([(fm, 0.1) for fm in fms] + [(fm, 0.0) for fm in fms], res)]

    # frequency ramps +-1 Hz/s from f0 -+ 2 Hz over 4 s; exclusion 2/Fs around the ramp start
    res = run([ramp(1.0, t0=0.25, f_start=F0 - 2), ramp(-1.0, t0=0.25, f_start=F0 + 2)], 4.2)
    R["ramp"] = [dict(rate=r_, **worst(r, tmin=0.25 + 2 / 60, tmax=4.2)) for r_, r in zip((1.0, -1.0), res)]

    # steps (equivalent-time sampling: 40 step instants spread over one report interval)
    R["step"] = {}
    for kind in ("mag", "ph"):
        sigs = [step(kind, 0.3 + k / (60 * 40)) for k in range(40)]
        res = batched(sigs, 0.5)
        pts = []
        for k, reps in enumerate(res):
            ts = 0.3 + k / (60 * 40)
            for x in reps[3:]:
                pts.append((x["t"] - ts, x["tve"], x))
        pts.sort(key=lambda p: p[0])
        span = lambda b: (max(b) - min(b)) if b else 0.0
        bad = [p[0] for p in pts if p[1] > 0.01]
        fbad = [p[0] for p in pts if (p[2]["flags"] & 1) and abs(p[2]["fe"]) > 0.005]
        rbad = [p[0] for p in pts if (p[2]["flags"] & 2) and abs(p[2]["rfe"]) > 0.4]
        R["step"][kind] = dict(response_time_s=span(bad), response_cycles=span(bad) * F0,
                               f_response_cycles=span(fbad) * F0, rocof_response_cycles=span(rbad) * F0)
    # overshoot and delay from a fine magnitude/phase trace of the same runs
    for kind in ("mag", "ph"):
        sigs = [step(kind, 0.3 + k / (60 * 40)) for k in range(40)]
        trace = []
        for i in range(0, 40, 8):
            u_res = run_trace(sigs[i:i + 8], 0.5, [0.3 + k / (60 * 40) for k in range(i, i + 8)], kind)
            trace += u_res
        trace.sort()
        # delay: first 50 % crossing of the merged (equivalent-time) trace, linearly interpolated
        delay = None
        for (d0, v0), (d1, v1) in zip(trace, trace[1:]):
            if v0 < 0.5 <= v1:
                delay = d0 + (0.5 - v0) * (d1 - d0) / (v1 - v0)
                break
        over = max(v for _, v in trace) - 1.0
        under = min(v for _, v in trace)
        R["step"][kind].update(delay_s=abs(delay) if delay is not None else None,
                               overshoot_pct=max(over, -under, 0) * 100)

    R["runtime_s"] = round(time.time() - t_start, 1)
    (HERE / "results.json").write_text(json.dumps(R, indent=1) + "\n")
    summarize(R)


def run_trace(signals, seconds, tsteps, kind):
    """Normalized step trace: (t - ts, fraction of the step reached) for each report."""
    out = []
    reps = run_with_values(signals, seconds)
    for ch, ts in enumerate(tsteps):
        for t, mag, ang in reps[ch][3:]:
            if kind == "mag":
                v = (mag / PPM_FS / RATED - 1.0) / 0.1
            else:
                v = (ang * 1e-6 - 0.3 * 180 / math.pi) / 10.0
            out.append((t - ts, v))
    return out


def run_with_values(signals, seconds, fps=60):
    nch = len(signals)
    u = Unit(NS, 8); c = Chain(NS, int(F0)); step_ = int(NS * F0) // fps
    n_s = int(seconds * FS); t = np.arange(n_s) / FS
    xs = [np.clip(np.round(s(t)[0] * 32767), -32768, 32767).astype(np.int64).tolist() for s in signals]
    tr = [dict(ang=0, df=0, have=0) for _ in range(nch)]; bsave = [(0, 0)] * nch
    out = [[] for _ in range(nch)]
    u.sync(0)
    for n in range(n_s):
        for ch in range(nch):
            u.push(xs[ch][n] & 0xFFFF, ch)
        ctrl, ad, bd = c.schedule(n, step_)
        if bd:
            bsave = [(read48(u, 2, 0, ch), read48(u, 2, 1, ch)) for ch in range(nch)]
        if ad and n >= c.first_valid:
            for ch in range(nch):
                mag, ang, *_ = c.report(tr[ch], read48(u, 1, 0, ch) + bsave[ch][0], read48(u, 1, 1, ch) + bsave[ch][1], fps)
                out[ch].append(((n - c.lag) / FS, mag, ang))
        u.tick(ctrl)
    return out


def summarize(R):
    L = R["limits_P_class"]
    def row(name, items, lim):
        tv = max(x["tve"] for x in items)
        fe = max((x["fe"] for x in items if x["fe"] is not None), default=None)
        rf = max((x["rfe"] for x in items if x["rfe"] is not None), default=None)
        ok = tv <= lim["tve"] and (fe is None or fe <= lim["fe"]) and (rf is None or rf <= lim["rfe"])
        old = f" (2011 text: ≤ {lim['rfe_2011']})" if "rfe_2011" in lim else ""
        return (f"| {name} | {tv:.4f} % (≤ {lim['tve']} %) | {fe:.5f} Hz (≤ {lim['fe']}) | "
                f"{rf:.4f} Hz/s (≤ {lim['rfe']}{old}) | {'pass' if ok else 'FAIL'} |")
    mag_v = [x for x in R["magnitude"] if 0.8 <= x["rel"] <= 1.2]
    lines = ["# Xphasor quality study (generated by study/study.py)", "",
             f"P class, 60 Hz, NS = 80 (4800 samples/s), 16-bit samples, rated = 50 % FS, 60 reports/s. "
             f"Bit-exact model of the unit plus the firmware's integer report chain. Runtime {R['runtime_s']} s.", "",
             "| Test | max TVE | max FE | max RFE | |", "|---|---|---|---|---|",
             row("Frequency 58-62 Hz (41 points)", R["freq_range"], L["steady"]),
             row("Voltage magnitude 80-120 %", mag_v, L["steady"]),
             row("Harmonics 1 %, h = 2..39", R["harmonics"], L["harm"]),
             row("Modulation kx = ka = 0.1, fm 0.1-2 Hz", [x for x in R["modulation"] if x["kx"] > 0], L["mod"]),
             row("Modulation ka = 0.1, fm 0.1-2 Hz", [x for x in R["modulation"] if x["kx"] == 0], L["mod"]),
             row("Frequency ramp +-1 Hz/s", R["ramp"], L["ramp"]), ""]
    tv_ph = max(x["tve"] for x in R["phase"])
    cur = [x for x in R["magnitude"] if x["rel"] < 0.8 or x["rel"] > 1.2]
    lines.append(f"Phase sweep -180..180 deg: max TVE {tv_ph:.4f} %.  Current magnitudes 10-200 % (TVE limit 1 %): "
                 f"max TVE {max(x['tve'] for x in cur):.4f} %, worst at {min(cur, key=lambda x: -x['tve'])['rel']*100:.0f} %.")
    lines.append("ROCOF error vs signal level at 61.3 Hz (16-bit quantization; no limit in the magnitude test): " +
                 ", ".join(f"{x['rel']*100:.0f} % -> {x['rfe']:.4f} Hz/s" for x in R["magnitude"] if x["f"] != 60.0) + ".")
    lines.append("")
    lines.append("| Step (equivalent-time, 40 offsets) | phasor response | frequency response | ROCOF response | delay | overshoot |")
    lines.append("|---|---|---|---|---|---|")
    lines.append("| P-class limit | 1.70 cycles | 3.50 cycles | 4.00 cycles | 4.17 ms | 5 % |")
    for k, name in (("mag", "Magnitude +10 %"), ("ph", "Phase +10 deg")):
        s = R["step"][k]
        lines.append(f"| {name} | {s['response_cycles']:.2f} cycles | {s['f_response_cycles']:.2f} cycles | "
                     f"{s['rocof_response_cycles']:.2f} cycles | {s['delay_s']*1e3:.2f} ms | {s['overshoot_pct']:.2f} % |")
    lines.append("")
    lines.append("Latency: the time tag is the window centre, XPHS_LAG = 89 samples = 18.5 ms before the last "
                 "sample (P-class reporting latency limit at 60 reports/s: 2/Fs = 33.3 ms).")
    (HERE / "summary.md").write_text("\n".join(lines) + "\n")
    print("\n".join(lines))


if __name__ == "__main__":
    main()
