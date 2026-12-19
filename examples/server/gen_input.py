#!/usr/bin/env python3
"""Xphasor bench input: the unit twiddle table, then the LCG samples.

Twiddles use the same half-away-from-zero rounding as ieee.math_real.round
and as xphasor.h. The sample generator is the one in examples/neorv32/main.c
(s = 12345; s = s * 1103515245 + 12345; adc = (int16)(s >> 16)), 160 samples
by 8 channels.

The file is the mailbox image: magic, n_in, then the payload. n_in is the
payload size. n_out stays in the manifest.
"""
import math
import struct
import sys

NS = 80
NCH = 8
NSAMP = 2 * NS
MAGIC = 0x5853494E


def rnd(v):
    return math.floor(v + 0.5) if v >= 0 else -math.floor(-v + 0.5)


def payload():
    out = bytearray()
    for m in range(NS):
        a = 2.0 * math.pi * m / NS
        out += struct.pack("<h", rnd(32767.0 * math.cos(a)))
    for m in range(NS):
        a = 2.0 * math.pi * m / NS
        out += struct.pack("<h", rnd(-32767.0 * math.sin(a)))
    s = 12345
    for _n in range(NSAMP):
        for _c in range(NCH):
            s = (s * 1103515245 + 12345) & 0xFFFFFFFF
            sample = (s >> 16) & 0xFFFF
            if sample >= 0x8000:
                sample -= 0x10000
            out += struct.pack("<h", sample)
    return bytes(out)


def main():
    if len(sys.argv) != 2:
        raise SystemExit("usage: gen_input.py xs_input.bin")
    body = payload()
    blob = struct.pack("<II", MAGIC, len(body)) + body
    with open(sys.argv[1], "wb") as f:
        f.write(blob)
    print(f"xs_input {len(blob)} bytes n_in {len(body)}")


if __name__ == "__main__":
    main()
