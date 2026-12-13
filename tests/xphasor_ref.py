#!/usr/bin/env python3
"""Xphasor golden model (bit-exact reference for the RTL and the C soft model).

State (generics NS = samples per nominal cycle, NCH = channels, power of two):
  m        phase index 0..NS-1          fill   ticks since sync, saturates at NS
  gA, gB   window gates for the current sample period
  per channel: ring[NS] (int16), S1 (re, im), A (re, im), B (re, im): 48-bit two's complement

Instructions (CUSTOM-0, funct7 = 0000010):
  f3=0 phs.push rd, rs1, rs2   x = sext(rs1[15:0]), ch = rs2 mod NCH
         old = ring[ch][m] if fill == NS else 0;  ring[ch][m] = x;  d = x - old
         S1 += d * T[m];  if gA: A += S1;  if gB: B += S1;   rd = sext(old)
  f3=1 phs.tick rd, rs1        m = (m+1) mod NS; fill = min(fill+1, NS)
         gA = rs1[0]; gB = rs1[1]; rs1[2]: A = 0 (all ch); rs1[3]: B = 0 (all ch); rd = m (new)
  f3=2 phs.rd   rd, rs1, rs2   ch = rs2 mod NCH; rs1[2:1]: 0 S1, 1 A, 2 B, 3 info; rs1[0]: imag
         rs1[3] = 0: rd = acc[31:0]; rs1[3] = 1: rd = sext(acc[47:32])
         info (rs1[2:1] = 3): rs1[0] = 0: rd = NS | NCH << 16 | (fill == NS) << 31; rs1[0] = 1: rd = m
  f3=3 phs.sync rd, rs1        m = rs1 if rs1 < NS else 0; fill = 0; gates = 0;
         all S1, A, B = 0; ring contents treated as 0 (fill); rd = previous m
  f3=4..7 reserved (illegal instruction)
Twiddles: T[m] = (rnd(32767 cos(2 pi m / NS)), rnd(-32767 sin(2 pi m / NS))), rnd = half away from zero.
"""
import math, random, sys

ACC_BITS = 48
MASK48 = (1 << ACC_BITS) - 1
M32 = 0xFFFFFFFF


def rnd(v):
    return int(math.floor(abs(v) + 0.5)) * (1 if v >= 0 else -1)


def twiddles(ns):
    return [(rnd(32767 * math.cos(2 * math.pi * m / ns)), rnd(-32767 * math.sin(2 * math.pi * m / ns)))
            for m in range(ns)]


def wrap48(v):
    v &= MASK48
    return v - (1 << ACC_BITS) if v >> (ACC_BITS - 1) else v


def s16(v):
    v &= 0xFFFF
    return v - 0x10000 if v & 0x8000 else v


class Unit:
    def __init__(self, ns=80, nch=8):
        assert 2 <= ns <= 256 and nch in (1, 2, 4, 8, 16)
        self.ns, self.nch, self.T = ns, nch, twiddles(ns)
        self.ring = [[0] * ns for _ in range(nch)]
        self.reset()

    def reset(self):
        self.m = 0; self.fill = 0; self.gA = self.gB = 0
        self.s1 = [[0, 0] for _ in range(self.nch)]
        self.a = [[0, 0] for _ in range(self.nch)]
        self.b = [[0, 0] for _ in range(self.nch)]
        # power-on: ring contents are don't-care (fill = 0 masks them)
        for r in self.ring:
            for i in range(self.ns):
                r[i] = 0x5A5A - 0x10000

    # -- instructions, operands and result as unsigned 32-bit
    def push(self, rs1, rs2):
        x = s16(rs1); ch = rs2 % self.nch
        old = self.ring[ch][self.m] if self.fill == self.ns else 0
        self.ring[ch][self.m] = x
        d = x - old
        tr, ti = self.T[self.m]
        s = self.s1[ch]
        s[0] = wrap48(s[0] + d * tr); s[1] = wrap48(s[1] + d * ti)
        if self.gA:
            a = self.a[ch]; a[0] = wrap48(a[0] + s[0]); a[1] = wrap48(a[1] + s[1])
        if self.gB:
            b = self.b[ch]; b[0] = wrap48(b[0] + s[0]); b[1] = wrap48(b[1] + s[1])
        return old & M32

    def tick(self, rs1):
        self.m = (self.m + 1) % self.ns
        self.fill = min(self.fill + 1, self.ns)
        self.gA, self.gB = rs1 & 1, (rs1 >> 1) & 1
        if rs1 & 4:
            self.a = [[0, 0] for _ in range(self.nch)]
        if rs1 & 8:
            self.b = [[0, 0] for _ in range(self.nch)]
        return self.m

    def rd(self, rs1, rs2):
        ch = rs2 % self.nch; which = (rs1 >> 1) & 3; im = rs1 & 1; hi = (rs1 >> 3) & 1
        if which == 3:
            if im:
                return self.m
            return (self.ns | (self.nch << 16) | ((1 << 31) if self.fill == self.ns else 0)) & M32
        v = (self.s1, self.a, self.b)[which][ch][im]
        return ((v >> 32) & M32) if hi else (v & M32)

    def sync(self, rs1):
        prev = self.m
        self.m = rs1 if rs1 < self.ns else 0
        self.fill = 0; self.gA = self.gB = 0
        self.s1 = [[0, 0] for _ in range(self.nch)]
        self.a = [[0, 0] for _ in range(self.nch)]
        self.b = [[0, 0] for _ in range(self.nch)]
        return prev

    def exec(self, f3, rs1, rs2):
        rs1 &= M32; rs2 &= M32
        return (self.push, lambda a, b: self.tick(a), self.rd, lambda a, b: self.sync(a))[f3](rs1, rs2)

    # convenience for the study: signed 48-bit read
    def acc(self, which, ch):
        return complex(*(self.s1, self.a, self.b)[which][ch])


# ------------------------------------------------------------------ self-checks
def _check():
    fails = 0
    def ok(c, msg):
        nonlocal fails
        if not c:
            print("FAIL:", msg); fails += 1
    # 1. twiddle table: known points
    T = twiddles(80)
    ok(T[0] == (32767, 0) and T[20] == (0, -32767) and T[40] == (-32767, 0), "twiddle anchors")
    # 2. invariant S1 == sum(ring * T) after fill, random samples, wrap-free range
    rng = random.Random(1)
    for ns, nch in ((80, 8), (15, 4), (256, 1)):
        u = Unit(ns, nch); u.sync(0)
        for n in range(3 * ns + 7):
            for c in range(nch):
                u.push(rng.randrange(-32768, 32768), c)
            u.tick(3)
        for c in range(nch):
            sr = sum(u.ring[c][i] * u.T[i][0] for i in range(ns))
            si = sum(u.ring[c][i] * u.T[i][1] for i in range(ns))
            ok((wrap48(sr), wrap48(si)) == tuple(u.s1[c]), f"S1 invariant ns={ns} ch={c}")
    # 3. window A over NS samples = triangle-weighted demodulation (direct sum)
    ns = 80; u = Unit(ns, 1); u.sync(0); xs = []
    for n in range(4 * ns):
        x = rng.randrange(-20000, 20000); xs.append(x); u.push(x, 0)
        if n == 2 * ns - 1:
            u.tick(1 | 4)                       # open A (cleared) for the next ns samples
        elif n == 3 * ns - 1:
            u.tick(0); break
        else:
            u.tick(1 if 2 * ns <= n < 3 * ns - 1 else 0)
    e = 3 * ns - 1; dr = di = 0
    for j in range(ns):
        for i in range(e - j - ns + 1, e - j + 1):
            dr += xs[i] * u.T[i % ns][0]; di += xs[i] * u.T[i % ns][1]
    ok((dr, di) == tuple(u.a[0]), "window A == triangle-weighted direct sum")
    # 4. phasor accuracy on a clean 60 Hz tone: window A over the last NS samples
    ns = 80; u = Unit(ns, 1); u.sync(0); a16 = 16383; phi = 0.7
    for n in range(6 * ns):
        u.push(rnd(a16 * math.cos(2 * math.pi * n / ns + phi)) & 0xFFFF, 0)
        u.tick((1 | 4) if n == 5 * ns - 1 else (1 if n >= 5 * ns else 0))
    est = u.acc(1, 0) * math.sqrt(2) / (ns * ns * 32767 * a16)
    ok(abs(est - math.sqrt(0.5) * complex(math.cos(phi), math.sin(phi))) < 2e-4, "phasor at nominal frequency")
    # 5. 48-bit wrap and hi/lo read
    u = Unit(16, 1); u.sync(0); u.s1[0][0] = wrap48((1 << 47) - 1)
    u.push(0, 0)                                  # d = 0: unchanged
    ok(u.rd(0b1000, 0) == 0x7FFF and u.rd(0, 0) == 0xFFFFFFFF, "hi/lo read")
    u.s1[0][0] = wrap48((1 << 47) - 1); u.ring[0] = [0] * 16; u.fill = 16; u.m = 0
    u.push(1, 0)                                  # +32767 -> wraps negative
    ok(u.s1[0][0] == wrap48((1 << 47) - 1 + 32767) and u.s1[0][0] < 0, "48-bit wrap")
    # 6. info word and sync
    u = Unit(80, 8); u.sync(5)
    ok(u.rd(0b110, 0) == 80 | (8 << 16), "info word before fill")
    for _ in range(80):
        u.tick(0)
    ok(u.rd(0b110, 0) >> 31 == 1 and u.rd(0b111, 0) == 5, "info word after fill, m")
    ok(u.sync(200) == 5 and u.m == 0, "sync out of range -> 0")
    print("golden model self-checks:", "PASS" if fails == 0 else f"FAIL ({fails})")
    return fails


if __name__ == "__main__":
    sys.exit(1 if _check() else 0)
