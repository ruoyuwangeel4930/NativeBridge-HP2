/* GNU C11. Numerical 3DNow! approximation, not a bit-exact K6/Athlon ROM.
 * AMD 21928G tables 14-18, 26569 vol. 5 pp. 115-128. See README.md.
 * Keep iteration-1 results as raw bits. They contain compressed significands.
 * All arithmetic below is integer, independent of host rounding and FZ modes. */
#ifndef NB_RECIP_H
#define NB_RECIP_H

#include <stdint.h>

static inline uint64_t nb_rc_pack(uint32_t lo, uint32_t hi) {
    return (uint64_t)lo | ((uint64_t)hi << 32);
}

static inline int nb_rc_exp(uint32_t v) {
    return (int)((v >> 23) & 255u);
}

static inline uint32_t nb_rc_sig(uint32_t v) {
    return (v & 0x007fffffu) | 0x00800000u;
}

/* Round even. All internal shifts are between 14 and 32. */
static inline uint32_t nb_rc_round(uint64_t v, int bits) {
    uint64_t top = v >> bits;
    uint64_t half = UINT64_C(1) << (bits - 1);
    uint64_t rem = v & ((half << 1) - 1);
    return (uint32_t)(top + (rem > half || (rem == half && (top & 1))));
}

static inline uint32_t nb_rc_seed(uint32_t input, int root) {
    uint32_t sign = input & 0x80000000u;
    int e = nb_rc_exp(input);
    if (!e) return sign | 0x7f7fffffu;    /* signed zero, including denormals */
    if (e == 255) return sign | 0x7fc00000u; /* unsupported by AMD */
    uint32_t m = nb_rc_sig(input);
    if (!root) {
        if (e > 253 || (e == 253 && m > 0x800000u)) return sign;
        /* Round 2^37/m to a 14-bit normalized significand. */
        uint32_t q = (uint32_t)((UINT64_C(1) << 37) / m);
        uint32_t r = (uint32_t)((UINT64_C(1) << 37) % m);
        q += 2*r > m || (2*r == m && (q & 1));
        int out = 253 - e;
        if (q == 0x4000u) { q >>= 1; ++out; }
        return sign | ((uint32_t)out << 23) | ((q & 0x1fffu) << 10);
    }

    /* Fold the odd exponent into m. The 15-bit result is the nearest
     * integer to sqrt(2^53 / m), found by a bounded integer search. */
    int odd = (e & 1) ^ 1;
    m <<= odd;
    int out = 126 - (e - 127 - odd) / 2;
    uint32_t q = 0x4000u;
    for (uint32_t bit = 0x2000u; bit; bit >>= 1) {
        uint64_t candidate = q | bit;
        if (candidate * candidate * m <= (UINT64_C(1) << 53)) q |= bit;
    }
    uint64_t mid = 2*q + 1;
    uint64_t test = mid * mid * m;
    q += test < (UINT64_C(1) << 55) || (test == (UINT64_C(1) << 55) && (q & 1));
    if (q == 0x8000u) { q >>= 1; ++out; }
    return sign | ((uint32_t)out << 23) | ((q & 0x3fffu) << 9);
}

static inline uint64_t nb_pfrcp(uint64_t dst, uint64_t src) {
    (void)dst;
    uint32_t q = nb_rc_seed((uint32_t)src, 0);
    return nb_rc_pack(q, q);
}

static inline uint64_t nb_pfrsqrt(uint64_t dst, uint64_t src) {
    (void)dst;
    uint32_t q = nb_rc_seed((uint32_t)src, 1);
    return nb_rc_pack(q, q);
}

/* For ordinary paired inputs the correction is very close to +1.
 * PFRCPIT1 computes 2 - p. PFRSQIT1 computes (3 - p) / 2, where one
 * operand is already the squared estimate. Both use p = |a| * |b|. */
static inline uint32_t nb_rc_first(uint32_t a, uint32_t b, int root) {
    int ea = nb_rc_exp(a), eb = nb_rc_exp(b);
    uint32_t sign = (a ^ b) & 0x80000000u;
    if (!ea || !eb) return sign;
    if (ea == 255 || eb == 255 || (!root && sign)) return 0x7fc00000u;

    /* p = product / 2^k. Valid approximations require 1/2 < p < 2. */
    int k = 300 - ea - eb;
    if (k < 46 || k > 48) return 0x7fc00000u;
    uint64_t product = (uint64_t)nb_rc_sig(a) * nb_rc_sig(b);
    uint64_t unit = UINT64_C(1) << k;
    if (product <= unit / 2 || product >= unit * 2) return 0x7fc00000u;
    uint64_t correction = (root ? 3u : 2u) * unit - product;
    k += root;
    int below = correction < (UINT64_C(1) << k);
    uint32_t sig = nb_rc_round(correction, k - 31 - below);
    if (!sig) { sig = 0x80000000u; below = 0; }  /* rounded up to 1 */
    /* Bits 30..23 must repeat bit 22 for a lossless compressed result. */
    if ((sig >> 22) != 0x200u && (sig >> 22) != 0x3ffu) return 0x7fc00000u;
    return ((uint32_t)(127 - below) << 23) | (sig & 0x007fffffu);
}

static inline uint64_t nb_pfrcpit1(uint64_t dst, uint64_t src) {
    return nb_rc_pack(nb_rc_first((uint32_t)dst, (uint32_t)src, 0),
                      nb_rc_first((uint32_t)(dst >> 32), (uint32_t)(src >> 32), 0));
}

static inline uint64_t nb_pfrsqit1(uint64_t dst, uint64_t src) {
    return nb_rc_pack(nb_rc_first((uint32_t)dst, (uint32_t)src, 1),
                      nb_rc_first((uint32_t)(dst >> 32), (uint32_t)(src >> 32), 1));
}

/* Expand the optional 32-bit correction, multiply by the seed, then
 * round the 56-bit product once. Underflow is tested before rounding. */
static inline uint32_t nb_rc_mul(uint32_t left, uint32_t right, int compressed) {
    int ea = nb_rc_exp(left), eb = nb_rc_exp(right);
    uint32_t sign = (left ^ right) & 0x80000000u;
    if (!ea || !eb) return sign;
    if (ea == 255 || eb == 255) return sign | 0x7fc00000u;
    uint32_t a = compressed
        ? ((left & 0x00400000u) ? 0xff800000u : 0x80000000u) | (left & 0x007fffffu)
        : nb_rc_sig(left) << 8;
    uint64_t product = (uint64_t)a * nb_rc_sig(right);
    int high = (int)(product >> 55);
    int e = ea + eb - 127 + high;
    if (e < 1) return sign;
    uint32_t q = nb_rc_round(product, 31 + high);
    if (q == 0x01000000u) { ++e; q >>= 1; }
    if (e > 254) return sign | 0x7f7fffffu;
    return sign | ((uint32_t)e << 23) | (q & 0x007fffffu);
}

static inline uint64_t nb_pfrcpit2(uint64_t dst, uint64_t src) {
    return nb_rc_pack(nb_rc_mul((uint32_t)dst, (uint32_t)src, 1),
                      nb_rc_mul((uint32_t)(dst >> 32), (uint32_t)(src >> 32), 1));
}

/* Optional helper for the intervening PFMUL x0,x0 in the sqrt chain. */
static inline uint64_t nb_recip_square(uint64_t seed) {
    uint32_t lo = (uint32_t)seed, hi = (uint32_t)(seed >> 32);
    return nb_rc_pack(nb_rc_mul(lo, lo, 0), nb_rc_mul(hi, hi, 0));
}
#endif
