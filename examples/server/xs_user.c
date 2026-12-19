/* Xphasor: 160 samples of 8 channels, the one-cycle DFT S1 and the gated window sums A and B.
 *
 * xs_ref: the same integers from the block of samples, without running state. After the last
 * sample, S1 is the DFT bin of the last cycle, and a window that adds up S1 is a DFT with a
 * triangular weight: 80 for the first cycle (79 for sample 0, whose gate is shut) and 80 - m
 * for the second. cos and sin repeat with a sign at m + 40, 40 - m and 80 - m, so four samples
 * of each cycle share one product. A and B are separate windows and each has its own products.
 *
 * xs_acc: phs.push per channel and phs.tick per sample.
 * The input is the twiddle table followed by the samples, both int16 little-endian. The output
 * is 8 channels of S1, A, B, real then imag, each an int64, 384 bytes. */
#include <stddef.h>
#include <stdint.h>
#include "xphasor.h"
#include "xs.h"

#define NCH 8
#define NS XPHS_NS
#define NSAMP (2 * NS)
#define H (NS / 2)
#define Q (NS / 4)

static int ready(size_t n_in) {
  return n_in >= (size_t)(NS * 2 * 2 + NSAMP * NCH * 2);
}

/* A value the compiler treats as new, so the products of B are not those of A. */
static inline int32_t own(int32_t v) { __asm__("" : "+r"(v)); return v; }

__attribute__((noinline))
void xs_ref(const uint8_t *in, size_t n_in, uint8_t *out) {
  if (!ready(n_in)) return;
  const int16_t *tr = (const int16_t *)(const void *)in, *ti = tr + NS;
  const int16_t *x = ti + NS;
  int64_t *o = (int64_t *)(void *)out;
#define X(p, n) ((int32_t)(p)[(n) * NCH])
  for (const int16_t *end = x + NCH; x != end; x++, o += 6) {
    int32_t c = tr[0], s = ti[Q];
    /* m = 0 has no sine and m = 20 has no cosine */
    int32_t u = X(x, NS) - X(x, NS + H), v = X(x, NS + Q) - X(x, NS + H + Q);
    int32_t wr = 79 * X(x, 0) - 80 * X(x, H) + 80 * X(x, NS) - 40 * X(x, NS + H);
    int32_t wi = 80 * (X(x, Q) - X(x, H + Q)) + 60 * X(x, NS + Q) - 20 * X(x, NS + H + Q);
    int64_t s1r = (int64_t)u * c, s1i = (int64_t)v * s;
    int64_t ar = (int64_t)wr * c, ai = (int64_t)wi * s, br = (int64_t)own(wr) * c, bi = (int64_t)own(wi) * s;
    const int16_t *p = x + NCH, *q = x + (H - 1) * NCH;
    for (int32_t m = 1; m < Q; m++, p += NCH, q -= NCH) {
      int32_t u1 = X(p, 0) - X(p, H), v1 = X(q, 0) - X(q, H);
      int32_t a = X(p, NS), b = X(q, NS);
      u = a - X(p, NS + H); v = b - X(q, NS + H);
      int32_t e = 2 * (u1 - v1) + a - b, f = 2 * (u1 + v1) + a + b;
      c = tr[m]; s = ti[m];
      s1r += (int64_t)(u - v) * c; s1i += (int64_t)(u + v) * s;
#define WINDOW(wre, wim, k, g) do { int32_t g_ = (g), y_ = (H - (k)) * u, z_ = (k) * v; \
      wre += (int64_t)(g_ * e + y_ - z_) * c; wim += (int64_t)(g_ * f + y_ + z_) * s; } while (0)
      WINDOW(ar, ai, m, H);
      int32_t k = own(m);
      WINDOW(br, bi, k, own(H));
    }
    o[0] = s1r; o[1] = s1i; o[2] = ar; o[3] = ai; o[4] = br; o[5] = bi;
  }
}

__attribute__((noinline))
void xs_acc(const uint8_t *in, size_t n_in, uint8_t *out) {
  if (!ready(n_in)) return;
  const uint32_t *x = (const uint32_t *)(const void *)(in + NS * 4), *end = x + NSAMP * NCH / 2;
  (void)xphs_sync(0);
  do {                                   /* the unit takes the low half of the operand */
    uint32_t a = x[0], b = x[1], c = x[2], d = x[3];
    (void)xphs_push((int32_t)a, 0); (void)xphs_push((int32_t)(a >> 16), 1);
    (void)xphs_push((int32_t)b, 2); (void)xphs_push((int32_t)(b >> 16), 3);
    (void)xphs_push((int32_t)c, 4); (void)xphs_push((int32_t)(c >> 16), 5);
    (void)xphs_push((int32_t)d, 6); (void)xphs_push((int32_t)(d >> 16), 7);
    (void)xphs_tick(XPHS_GATE_A | XPHS_GATE_B);
    x += 4;
  } while (x != end);
  int64_t *o = (int64_t *)(void *)out;
  for (uint32_t c = 0; c < NCH; c++, o += 6) {
    o[0] = xphs_read(XPHS_S1, c); o[1] = xphs_read(XPHS_S1 | XPHS_IM, c);
    o[2] = xphs_read(XPHS_A, c);  o[3] = xphs_read(XPHS_A | XPHS_IM, c);
    o[4] = xphs_read(XPHS_B, c);  o[5] = xphs_read(XPHS_B | XPHS_IM, c);
  }
}
