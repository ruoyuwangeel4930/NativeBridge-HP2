/* Independent binary64 references and public edge conditions, no game data. */
#include "nb_recip.h"

#ifdef NB_RECIP_EXPORT
#define WRAP(name) uint64_t test_##name(uint64_t a, uint64_t b) { return nb_##name(a, b); }
WRAP(pfrcp)
WRAP(pfrsqrt)
WRAP(pfrcpit1)
WRAP(pfrsqit1)
WRAP(pfrcpit2)
uint64_t test_square(uint64_t a) { return nb_recip_square(a); }
#else
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint32_t U;
typedef uint64_t W;
#define CHECK(cond) do { if (!(cond)) { \
    fprintf(stderr, "%s:%d: %s, input=%08x\n", __FILE__, __LINE__, #cond, current); \
    exit(1); } } while (0)
static U current;
static U rng = 0xc0de1387;
static U noise(void) {
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}
static U bits(float x) { U r; memcpy(&r, &x, sizeof r); return r; }
static float value(U x) { float r; memcpy(&r, &x, sizeof r); return r; }
static W both(U x) { return UINT64_C(0x100000001) * x; }

static void known_vectors(void) {
    /* Independent hand/real-arithmetic vectors for this approximation,
     * including two distinct lanes and corrections on either side of 1. */
    W x = UINT64_C(0xc0a0000040400000); /* lo = 3, hi = -5 */
    W s = UINT64_C(0xbe4ccc003eaaac00);
    CHECK(nb_pfrcp(~x, x) == both(0x3eaaac00));
    CHECK(nb_pfrcp(0, x >> 32) == both(0xbe4ccc00));
    W a = nb_pfrcpit1(x, s);
    CHECK(a == UINT64_C(0x3f8080003f7e0000));
    CHECK(nb_pfrcpit1(s, x) == a);
    CHECK(nb_pfrcpit2(a, s) == UINT64_C(0xbe4ccccd3eaaaaab));
    s = UINT64_C(0xbee4fa003f13ce00);
    CHECK(nb_pfrsqrt(0, x) == both(0x3f13ce00));
    CHECK(nb_pfrsqrt(~x, x >> 32) == both(0xbee4fa00));
    W square = nb_recip_square(s);
    CHECK(square == UINT64_C(0x3e4cce443eaaac74));
    a = nb_pfrsqit1(x, square);
    CHECK(a == UINT64_C(0x3f7f15803f7ea900));
    CHECK(nb_pfrsqit1(square, x) == a);
    CHECK(nb_pfrcpit2(a, s) == UINT64_C(0xbee4f92e3f13cd3a));
}

static void boundaries(void) {
    const U sign = 0x80000000u, max = 0x7f7fffffu, nan = 0x7fc00000u;
    for (U i = 0; i < 2; i++) {
        U sg = i ? sign : 0;
        U small[] = {sg, sg | 1u, sg | 0x7fffffu};
        for (int j = 0; j < 3; ++j) {
            W z = both(small[j]), seed = both(sg | max);
            CHECK(nb_pfrcp(0, z) == seed);
            CHECK(nb_pfrsqrt(0, z) == seed);
            CHECK(nb_pfrcpit1(z, seed) == 0);
            CHECK(nb_pfrcpit2(nb_pfrcpit1(z, seed), seed) == both(sg));
            CHECK(nb_recip_square(seed) == both(max));
            CHECK(nb_pfrsqit1(z, both(max)) == both(sg));
            CHECK(nb_pfrcpit2(nb_pfrsqit1(z, both(max)), seed) == 0);
            CHECK(nb_pfrcpit1(z, both(0xff800000u)) == both(sg ^ sign));
            CHECK(nb_pfrcpit2(both(0xff800000u), z) == both(sg ^ sign));
        }
        CHECK(nb_pfrcp(0, sg | 0x00800000u) == both(sg | 0x7e800000u));
        CHECK(nb_pfrcp(0, sg | 0x7e800000u) == both(sg | 0x00800000u));
        CHECK(nb_pfrcp(0, sg | 0x7e800001u) == both(sg));
        CHECK(nb_pfrcp(0, sg | max) == both(sg));
        CHECK(nb_pfrsqrt(0, sg | 0x00800000u) == both(sg | 0x5f000000u));
        CHECK(nb_pfrsqrt(0, sg | 0x40800000u) == both(sg | 0x3f000000u));
        /* Our deterministic policy in AMD's unsupported domain. */
        CHECK(nb_pfrcp(0, sg | 0x7f800000u) == both(sg | nan));
        CHECK(nb_pfrsqrt(0, sg | 0x7f800001u) == both(sg | nan));
        CHECK(nb_pfrcpit2(both(sg | 0x40000000u), both(max)) == both(sg | max));
        CHECK(nb_pfrcpit2(both(sg | 0x3f000000u), both(0x00800000u)) == both(sg));
        CHECK(nb_pfrsqit1(both(nan), both(sg | max)) == both(nan));
    }
    CHECK(nb_pfrcpit1(both(0x40000000u), both(0x40000000u)) == both(nan));
    CHECK(nb_pfrsqit1(both(0x40800000u), both(0x3f000000u)) == both(nan));
}

struct stats { U max_ulp, exact, flushed, refined; };
static struct stats report[2];

static void chain(U x, int root) {
    current = x;
    double b = fabs((double)value(x));
    double target = 1.0 / (root ? sqrt(b) : b);
    U sign = x & 0x80000000u;
    /* Junk in the high lane and destination must not affect either seed. */
    W operand = ((W)noise() << 32) | x;
    W seed = root ? nb_pfrsqrt(~operand, operand) : nb_pfrcp(~operand, operand);
    CHECK(seed == both((U)seed));
    int e;
    double frac = frexp(target, &e);
    int precision = root ? 15 : 14;
    double rounded = ldexp(nearbyint(ldexp(frac, precision)), e - precision);
    U expected = (target < FLT_MIN ? 0 : bits((float)rounded)) | sign;
    CHECK(seed == both(expected));
    W sq = root ? nb_recip_square(seed) : seed;
    if (root) {
        double square = rounded * rounded;
        CHECK(sq == both(square < FLT_MIN ? 0 : bits((float)square)));
    }
    W first = root ? nb_pfrsqit1(both(x), sq) : nb_pfrcpit1(both(x), seed);
    W last = nb_pfrcpit2(first, seed);
    struct stats *st = &report[root];
    if (!((U)sq & 0x7fffffffu)) {
        CHECK(last == both(root ? 0 : sign));
        st->flushed++;
        return;
    }
    /* Verify intermediate against exact binary64 products, then independently
     * compare the full result to correctly rounded 1/b or 1/sqrt(b). */
    double product = b * fabs((double)value((U)sq));
    double correction = root ? (3.0 - product) * 0.5 : (2.0 - product);
    frac = frexp(correction, &e);
    W mantissa = (W)nearbyint(ldexp(frac, 32));
    if (mantissa == (UINT64_C(1) << 32)) { mantissa >>= 1; e++; }
    U packed = ((U)(126 + e) << 23) | ((U)mantissa & 0x7fffffu);
    CHECK(first == both(packed));
    CHECK(last == both((U)last));
    U want = bits((float)target) | sign;
    U got = (U)last;
    U delta = got > want ? got - want : want - got;
    CHECK(delta <= 1);
    if (delta > st->max_ulp) st->max_ulp = delta;
    st->exact += !delta;
    st->refined += got != expected;
}
int main(void) {
    _Static_assert(sizeof(float) == 4 && FLT_MANT_DIG == 24 && DBL_MANT_DIG >= 53,
                   "need IEEE binary32 and binary64");
    known_vectors();
    boundaries();
    U total = 0;
    for (U e = 1; e <= 254; ++e) for (U sign = 0; sign <= 1; ++sign) {
        for (U i = 0; i < 1024; ++i) {
            U mantissa = i < 16 ? i : i < 32 ? 0x7fffffu - (i - 16) : noise() & 0x7fffffu;
            U x = (sign << 31) | (e << 23) | mantissa;
            chain(x, 0);
            chain(x, 1);
            total++;
        }
    }
    for (int r = 0; r < 2; ++r) {
        struct stats s = report[r];
        CHECK(s.refined > total / 2);
        printf("%s: total=%u flushed=%u exact=%u within_one_ulp=%u max_ulp=%u changed_seed=%u\n",
               r ? "rsqrt" : "rcp", total, s.flushed, s.exact, total - s.flushed, s.max_ulp, s.refined);
    }
    return 0;
}
#endif
