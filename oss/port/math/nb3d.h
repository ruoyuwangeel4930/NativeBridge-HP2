#ifndef NATIVEBRIDGE_NB3D_H
#define NATIVEBRIDGE_NB3D_H

/*
 * Register helpers for a subset of AMD 3DNow! (AMD publications 21928, 22466).
 * Inputs and outputs are unsigned bit patterns, not pointers or host floats.
 * See README.md for the exact zero, overflow and unsupported-input policies.
 */
#include <stdint.h>
#include <limits.h>
#if ULLONG_MAX != UINT64_MAX
#error "nb3d requires a 64-bit unsigned long long for __builtin_clzll"
#endif

static inline uint64_t nb3d_pair(uint32_t lo, uint32_t hi) {
    return (uint64_t)lo | ((uint64_t)hi << 32);
}
static inline uint32_t nb3d_hi(uint64_t pair) { return (uint32_t)(pair >> 32); }
static inline uint32_t nb3d_abs(uint32_t x) { return x & 0x7fffffffu; }
static inline uint32_t nb3d_mant(uint32_t x) { return (x & 0x7fffffu) | 0x800000u; }
static inline int nb3d_exp(uint32_t x) { return (int)(nb3d_abs(x) >> 23); }
static inline int nb3d_unsupported(uint32_t x) { return nb3d_exp(x) == 255; }

/*
 * Magnitude = m * 2^(base - 127 - 23). Inputs have at most 50 significant
 * bits. Normalize exactly once. Flush a tiny magnitude before rounding.
 */
static inline uint32_t nb3d_pack(uint32_t sign, uint64_t m, int base, int truncate) {
    if (m == 0) return sign;
    const int shift = 63 - __builtin_clzll(m) - 23;
    int exponent = base + shift;
    if (exponent <= 0) return sign;
    if (shift > 0) {
        const uint64_t half = UINT64_C(1) << (shift - 1);
        const uint64_t tail = m & ((half << 1) - 1);
        m >>= shift;
        if (!truncate && (tail > half || (tail == half && (m & 1)))) ++m;
        if (m == 0x1000000u) {
            ++exponent;
            m >>= 1;
        }
    } else {
        m <<= -shift;
    }
    if (exponent >= 255) return sign | 0x7f7fffffu;
    return sign | ((uint32_t)exponent << 23) | ((uint32_t)m & 0x7fffffu);
}

static inline uint32_t nb3d_add(uint32_t a, uint32_t b) {
    if (nb3d_unsupported(a) || nb3d_unsupported(b)) return 0x7fc00000u;
    if (!nb3d_exp(a)) return nb3d_exp(b) ? b : ((a & b) & 0x80000000u);
    if (!nb3d_exp(b)) return a;
    if (nb3d_abs(a) < nb3d_abs(b)) {
        const uint32_t swap = a;
        a = b;
        b = swap;
    }
    const int distance = nb3d_exp(a) - nb3d_exp(b);
    /* Beyond this gap even borrowing across a power of two rounds back to a. */
    if (distance > 25) return a;
    const uint64_t large = (uint64_t)nb3d_mant(a) << distance;
    const uint64_t small = nb3d_mant(b);
    const uint64_t m = ((a ^ b) >> 31) ? large - small : large + small;
    return nb3d_pack(a & 0x80000000u, m, nb3d_exp(b), 0);
}

static inline uint32_t nb3d_sub(uint32_t a, uint32_t b) {
    return nb3d_add(a, b ^ 0x80000000u);
}
static inline uint32_t nb3d_rsub(uint32_t a, uint32_t b) { return nb3d_sub(b, a); }

static inline uint32_t nb3d_mul(uint32_t a, uint32_t b) {
    if (nb3d_unsupported(a) || nb3d_unsupported(b)) return 0x7fc00000u;
    const uint32_t sign = (a ^ b) & 0x80000000u;
    if (!nb3d_exp(a) || !nb3d_exp(b)) return sign;
    const uint64_t product = (uint64_t)nb3d_mant(a) * nb3d_mant(b);
    return nb3d_pack(sign, product, nb3d_exp(a) + nb3d_exp(b) - 150, 0);
}

/* Comparisons and extrema collapse both signed zeros and all subnormals. */
static inline uint32_t nb3d_zero(uint32_t x) { return nb3d_exp(x) ? x : 0u; }
static inline uint32_t nb3d_key(uint32_t x) {
    x = nb3d_zero(x);
    return (x >> 31) ? ~x : (x ^ 0x80000000u);
}
static inline uint32_t nb3d_eq(uint32_t a, uint32_t b) {
    if (nb3d_unsupported(a) || nb3d_unsupported(b)) return 0;
    return nb3d_zero(a) == nb3d_zero(b) ? UINT32_MAX : 0u;
}
static inline uint32_t nb3d_ge(uint32_t a, uint32_t b) {
    if (nb3d_unsupported(a) || nb3d_unsupported(b)) return 0;
    return nb3d_key(a) >= nb3d_key(b) ? UINT32_MAX : 0u;
}
static inline uint32_t nb3d_gt(uint32_t a, uint32_t b) {
    if (nb3d_unsupported(a) || nb3d_unsupported(b)) return 0;
    return nb3d_key(a) > nb3d_key(b) ? UINT32_MAX : 0u;
}
static inline uint32_t nb3d_max(uint32_t a, uint32_t b) {
    if (nb3d_unsupported(a) || nb3d_unsupported(b)) return 0x7fc00000u;
    return nb3d_zero(nb3d_key(a) > nb3d_key(b) ? a : b);
}
static inline uint32_t nb3d_min(uint32_t a, uint32_t b) {
    if (nb3d_unsupported(a) || nb3d_unsupported(b)) return 0x7fc00000u;
    return nb3d_zero(nb3d_key(a) < nb3d_key(b) ? a : b);
}

/* Both conversions truncate towards zero. Never cast an out-of-range float. */
static inline uint32_t nb3d_i2f(uint32_t x) {
    const uint32_t sign = x & 0x80000000u;
    const uint32_t magnitude = sign ? (~x + 1u) : x;
    return nb3d_pack(sign, magnitude, 150, 1);
}
static inline uint32_t nb3d_f2i(uint32_t x) {
    const int e = nb3d_exp(x);
    if (e < 127) return 0;
    if (nb3d_abs(x) > 0x7f800000u) return 0x80000000u;
    if (e >= 158) return (x >> 31) ? 0x80000000u : 0x7fffffffu;
    const uint32_t m = nb3d_mant(x);
    const uint32_t n = e >= 150 ? m << (e - 150) : m >> (150 - e);
    return (x >> 31) ? (~n + 1u) : n;
}

#define NB3D_LANES(name, op) \
    static inline uint64_t name(uint64_t dst, uint64_t src) { \
        return nb3d_pair(op((uint32_t)dst, (uint32_t)src), \
                         op(nb3d_hi(dst), nb3d_hi(src))); \
    }
NB3D_LANES(nb_pfmul, nb3d_mul)
NB3D_LANES(nb_pfadd, nb3d_add)
NB3D_LANES(nb_pfsub, nb3d_sub)
NB3D_LANES(nb_pfsubr, nb3d_rsub)
NB3D_LANES(nb_pfcmpge, nb3d_ge)
NB3D_LANES(nb_pfcmpgt, nb3d_gt)
NB3D_LANES(nb_pfcmpeq, nb3d_eq)
NB3D_LANES(nb_pfmax, nb3d_max)
NB3D_LANES(nb_pfmin, nb3d_min)
#undef NB3D_LANES

static inline uint64_t nb_pfacc(uint64_t dst, uint64_t src) {
    return nb3d_pair(nb3d_add((uint32_t)dst, nb3d_hi(dst)),
                     nb3d_add((uint32_t)src, nb3d_hi(src)));
}
static inline uint64_t nb_pfnacc(uint64_t dst, uint64_t src) {
    return nb3d_pair(nb3d_sub((uint32_t)dst, nb3d_hi(dst)),
                     nb3d_sub((uint32_t)src, nb3d_hi(src)));
}
static inline uint64_t nb_pfpnacc(uint64_t dst, uint64_t src) {
    return nb3d_pair(nb3d_sub((uint32_t)dst, nb3d_hi(dst)),
                     nb3d_add((uint32_t)src, nb3d_hi(src)));
}
static inline uint64_t nb_pi2fd(uint64_t dst, uint64_t src) {
    (void)dst;
    return nb3d_pair(nb3d_i2f((uint32_t)src), nb3d_i2f(nb3d_hi(src)));
}
static inline uint64_t nb_pf2id(uint64_t dst, uint64_t src) {
    (void)dst;
    return nb3d_pair(nb3d_f2i((uint32_t)src), nb3d_f2i(nb3d_hi(src)));
}
static inline uint64_t nb_pswapd(uint64_t dst, uint64_t src) {
    (void)dst;
    return (src << 32) | (src >> 32);
}
#endif
