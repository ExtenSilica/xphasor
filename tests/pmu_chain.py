#!/usr/bin/env python3
"""Python port of the integer reporting chain in sw/xphasor.h (CORDIC, report, schedule) and
of the demo run in examples/pmu_demo.h, on top of the golden model. Used by the quality study,
so the study measures exactly the arithmetic the firmware runs.

  python3 tests/pmu_chain.py     -> prints the demo output (must equal tests/expected.txt)
"""
import math
from xphasor_ref import Unit

M32 = 0xFFFFFFFF
ATAN = [536870912, 316933406, 167458907, 85004756, 42667331, 21354465, 10679838, 5340245,
        2670163, 1335087, 667544, 333772, 166886, 83443, 41722, 20861, 10430, 5215, 2608,
        1304, 652, 326, 163, 81, 41, 20, 10, 5, 3, 1]
K = 1.6467602581210654


def s32(v):
    v &= M32
    return v - (1 << 32) if v >> 31 else v


def cordic_vec(x, y):
    z = 0
    if x < 0:
        x, y, z = -x, -y, 0x80000000
    for i in range(30):
        xs, ys = x >> i, y >> i
        if y > 0:
            x, y, z = x + ys, y - xs, (z + ATAN[i]) & M32
        else:
            x, y, z = x - ys, y + xs, (z - ATAN[i]) & M32
    return x, z


LUT = [int(math.floor(abs(v) + 0.5)) * (1 if v >= 0 else -1) for v in
       (32767 * math.cos(math.pi / 2 * i / 1024) for i in range(1025))]


def pmu_cos(amp, ph):
    q, i, f = ph >> 30, (ph >> 20) & 1023, ph & 0xFFFFF
    if q in (0, 2):
        v = LUT[i] + (((LUT[i + 1] - LUT[i]) * f) >> 20)
    else:
        v = LUT[1024 - i] + (((LUT[1023 - i] - LUT[1024 - i]) * f) >> 20)
    if q in (1, 2):
        v = -v
    return (amp * v + 16384) >> 15


class Chain:
    """Report constants for a given NS and f0 (as the C preprocessor computes them)."""
    def __init__(self, ns=80, f0=60):
        self.ns, self.f0 = ns, f0
        self.mag_q = 55 if ns >= 64 else 51 if ns >= 16 else 45
        self.mag_c = int(1.41421356237309505 * 1e6 * float(1 << self.mag_q) /
                         (K * 2.0 * ns * ns * 32767.0 * 32767.0) + 0.5)
        self.c40 = int(1099511627776.0 * 9.8696044010893586 *
                       ((1.0 - 1.0 / (float(ns) * ns)) / 3.0 + 1.0 / 32.0) / (float(f0) * f0 * 1e6) + 0.5)
        self.qtr = ns // 4
        self.lag = ns - 1 + self.qtr // 2
        self.first_valid = 2 * ns - 2 + self.qtr

    def report(self, t, pr, pi, fps):
        """t: dict(ang, df, have) updated in place; returns (mag_ppm, ang_udeg, df_uhz, rocof, flags)"""
        m = max(abs(pr), abs(pi))
        s = m.bit_length() - 29
        x = pr >> s if s >= 0 else pr << -s
        y = pi >> s if s >= 0 else pi << -s
        mag, ang = cordic_vec(x, y)
        df = rocof = 0
        if t["have"] >= 1:
            dth = s32(ang - t["ang"])
            df = (dth * fps * 1000000 + 0x80000000) >> 32
            if t["have"] >= 2:
                rocof = (df - t["df"]) * fps
        sh = self.mag_q - s
        p = mag * self.mag_c
        ppm = 0 if sh >= 64 else (p + (1 << (sh - 1))) >> sh if sh > 0 else p << -sh
        dm = -((-df) // 1000) if df < 0 else df // 1000      # C division truncates toward zero
        corr = ((1 << 40) + self.c40 * dm * dm) >> 10
        ppm = (ppm * corr + (1 << 29)) >> 30
        flags = (1 if t["have"] >= 1 else 0) | (2 if t["have"] >= 2 else 0)
        ang_udeg = (s32(ang) * 360000000) >> 32
        t["ang"], t["df"] = ang, df
        t["have"] = min(t["have"] + 1, 2)
        return ppm & M32, ang_udeg, df, rocof, flags

    def schedule(self, n, step):
        def rmod(a):
            return a % step
        ra1 = rmod(self.lag - n - 1); rb1 = rmod(self.lag - self.qtr - n - 1)
        a_done = rmod(self.lag - n) == 0 and n >= self.lag
        b_done = rmod(self.lag - self.qtr - n) == 0 and n + self.qtr >= self.lag
        ctrl = 0
        if ra1 <= self.ns - 1: ctrl |= 1
        if ra1 == self.ns - 1: ctrl |= 4
        if rb1 <= self.ns - 1: ctrl |= 2
        if rb1 == self.ns - 1: ctrl |= 8
        return ctrl, a_done, b_done


def read48(u, which, im, ch):
    return int((u.s1, u.a, u.b)[which][ch][im])


def run_pmu(samples_fn, nch, n_samples, fps, ns=80, f0=60, on_report=None):
    """Generic PMU loop: samples_fn(n) -> list of nch int16 samples. on_report(n_tag, ch, out)."""
    u = Unit(ns, max(1, 1 << (nch - 1).bit_length()))
    c = Chain(ns, f0)
    step = ns * f0 // fps
    tr = [dict(ang=0, df=0, have=0) for _ in range(nch)]
    bsave = [(0, 0)] * nch
    u.sync(0)
    for n in range(n_samples):
        xs = samples_fn(n)
        for ch in range(nch):
            u.push(xs[ch] & 0xFFFF, ch)
        ctrl, ad, bd = c.schedule(n, step)
        if bd:
            bsave = [(read48(u, 2, 0, ch), read48(u, 2, 1, ch)) for ch in range(nch)]
        if ad and n >= c.first_valid:
            for ch in range(nch):
                out = c.report(tr[ch], read48(u, 1, 0, ch) + bsave[ch][0], read48(u, 1, 1, ch) + bsave[ch][1], fps)
                if on_report:
                    on_report(n - c.lag, ch, out)
        u.tick(ctrl)
    return c


def demo(seconds=0.5):
    dph = 53508134
    ph0 = [0, 2863311531, 1431655765, 3937053355]
    amp = [22937, 22937, 22937, 3277]
    lines = []
    st = {"check": 0, "nrep": 0}

    def samples(n):
        out = []
        for c in range(4):
            ph = (ph0[c] + n * dph) & M32
            x = pmu_cos(amp[c], ph)
            if c == 0:
                x += pmu_cos(229, (5 * ph) & M32)
            out.append(x)
        return out

    def on_report(n_tag, ch, o):
        mag, ang, df, rocof, _ = o
        for v in (mag, ang, df, rocof):
            st["check"] = (st["check"] * 31 + (v & M32)) & M32
        if st["nrep"] % 4 == 1:
            t_us = n_tag * 1000000 // (80 * 60)
            lines.append(f"t_us={t_us} ch{ch} mag_ppm={mag} ang_udeg={ang} df_uhz={df} rocof_uhz_s={rocof}")
        if ch == 3:
            st["nrep"] += 1

    run_pmu(samples, 4, int(80 * 60 * seconds), 30, on_report=on_report)
    lines.append(f"reports={st['nrep']} checksum={st['check']:x}")
    return lines


if __name__ == "__main__":
    import sys
    sec = 0.2 if "--fw" in sys.argv else 0.5
    print(f"Xphasor demo: NS=80, 4 channels, 59.8 Hz, 30 reports/s, {sec} s")
    print("\n".join(demo(sec)))
