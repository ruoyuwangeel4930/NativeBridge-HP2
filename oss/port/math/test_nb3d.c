#include "nb3d.h"

#include <float.h>
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

_Static_assert(sizeof(float) == 4 && FLT_RADIX == 2 && FLT_MANT_DIG == 24 &&
               FLT_MIN_EXP == -125 && FLT_MAX_EXP == 128 && DBL_MANT_DIG >= 53,
               "The reference requires IEEE binary32 and at least binary64 precision");
static unsigned checks;
static uint32_t seed = 0xc001d00du;
static void check(int line, uint64_t got, uint64_t expected) {
    ++checks;
    if (got != expected) {
        fprintf(stderr, "nb3d line %d, case %u, RNG %08" PRIx32
                        ", got %016" PRIx64 ", expected %016" PRIx64 "\n",
                line, checks, seed, got, expected);
        exit(1);
    }
}
#define CHECK(a,b) check(__LINE__,(a),(b))

static uint64_t pair(uint32_t low, uint32_t high) {
    return (uint64_t)high * UINT64_C(0x100000000) + low;
}
static uint32_t bits(float f) {
    uint32_t x;
    memcpy(&x, &f, 4);
    return x;
}
static uint64_t fp(float lo, float hi) { return pair(bits(lo), bits(hi)); }

static void fixed_cases(void) {
    const uint64_t a = fp(7,-3), b = fp(2,4);
    CHECK(nb_pfadd(a,b), fp(9,1));
    CHECK(nb_pfsub(a,b), fp(5,-7));
    CHECK(nb_pfsubr(a,b), fp(-5,7));
    CHECK(nb_pfmul(a,b), fp(14,-12));
    CHECK(nb_pfacc(a,b), fp(4,6));
    CHECK(nb_pfnacc(a,b), fp(10,-2));
    CHECK(nb_pfpnacc(a,b), fp(10,6));
    CHECK(nb_pfpnacc(a,a), fp(10,4));
    CHECK(nb_pfmin(a,b), fp(2,-3));
    CHECK(nb_pfmax(a,b), fp(7,4));
    CHECK(nb_pfcmpge(a,a), UINT64_MAX);
    CHECK(nb_pfcmpeq(a,b), 0);
    CHECK(nb_pfcmpgt(a,b), UINT32_MAX);
    CHECK(nb_pfcmpgt(b,a), UINT64_C(0xffffffff00000000));
    CHECK(nb_pfcmpgt(a,a), 0);
    CHECK(nb_pswapd(a,UINT64_C(0x7f800123ff800001)), UINT64_C(0xff8000017f800123));
    CHECK(nb_pi2fd(a,pair(0x7fffffffu,0x80000000u)), pair(0x4effffffu,0xcf000000u));
    CHECK(nb_pi2fd(a,pair(16777219u,0xfefffffdu)), fp(16777218.f,-16777218.f));
    CHECK(nb_pi2fd(a,pair(0,0xffffffffu)), fp(0,-1));
    CHECK(nb_pf2id(a,fp(3.99f,-3.99f)), pair(3,0xfffffffdu));
    CHECK(nb_pf2id(a,fp(FLT_MAX,-FLT_MAX)), pair(0x7fffffffu,0x80000000u));
    CHECK(nb_pf2id(a,fp(0x1p31f,-0x1p31f)), pair(0x7fffffffu,0x80000000u));
    CHECK(nb_pf2id(a,fp(2147483520.f,-2147483520.f)), pair(0x7fffff80u,0x80000080u));

    // Half-ULP ties, leading carry, and asymmetric rounding below a power of two.
    CHECK(nb_pfadd(pair(0x3f800000u,0x3f800001u),fp(0x1p-24f,0x1p-24f)),
          pair(0x3f800000u,0x3f800002u));
    CHECK(nb_pfadd(pair(0x3fffffffu,0x40000000u),fp(0x1p-24f,0x1p-25f)),fp(2,2));
    CHECK(nb_pfsub(fp(1,1),pair(0x33000000u,0x33000001u)),pair(0x3f800000u,0x3f7fffffu));
    CHECK(nb_pfadd(a,fp(-7,3)),fp(0.f,-0.f));
    CHECK(nb_pfsub(a,a),fp(0.f,-0.f));
    CHECK(nb_pfadd(fp(-0.f,0.f),fp(-0.f,-0.f)),fp(-0.f,0.f));
    CHECK(nb_pfmul(fp(-0.f,-0.f),fp(2,-2)),fp(-0.f,0.f));
    CHECK(nb_pfmul(fp(FLT_MAX,-FLT_MAX),fp(2,2)),fp(FLT_MAX,-FLT_MAX));
    CHECK(nb_pfadd(fp(FLT_MAX,-FLT_MAX),fp(FLT_MAX,-FLT_MAX)),fp(FLT_MAX,-FLT_MAX));
    CHECK(nb_pfmul(fp(FLT_MIN,-FLT_MIN),fp(.5f,.5f)),fp(0.f,-0.f));
    CHECK(nb_pfsub(pair(0x00800001,0x80800001),fp(FLT_MIN,-FLT_MIN)),fp(0.f,-0.f));
    CHECK(nb_pfadd(pair(1,0x807fffffu),fp(FLT_MIN,-FLT_MIN)),fp(FLT_MIN,-FLT_MIN));
    CHECK(nb_pfmin(fp(-0.f,0.f),fp(2,-0.f)),0);
    CHECK(nb_pfmax(fp(-0.f,-2),fp(-0.f,-0.f)),0);
    CHECK(nb_pfcmpeq(pair(0x007fffffu,0x80000001u),fp(-0.f,0.f)),UINT64_MAX);
    CHECK(nb_pfcmpge(fp(-0.f,0.f),fp(0.f,-0.f)),UINT64_MAX);
    CHECK(nb_pf2id(a,pair(0x7f800000u,0xff800000u)),pair(0x7fffffffu,0x80000000u));
    CHECK(nb_pf2id(a,pair(0xffc00010u,0x7f800001u)),pair(0x80000000u,0x80000000u));
    CHECK(nb_pfadd(a,pair(0x7f800001u,0xff800000u)),pair(0x7fc00000u,0x7fc00000u));
    CHECK(nb_pfcmpeq(UINT64_MAX,UINT64_MAX),0);
    CHECK(nb_pfcmpge(UINT64_MAX,b),0);
    CHECK(nb_pfcmpgt(a,UINT64_MAX),0);
}

static uint32_t random_bits(void) {
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed;
}

static double finite_value(uint32_t x) {
    if ((x & 0x7f800000u) == 0) return (x >> 31) ? -0.0 : 0.0;
    float f;
    memcpy(&f,&x,4);
    return f;
}
static uint32_t normal_random(void) {
    uint32_t x;
    do { x=random_bits(); } while ((x&0x7f800000u)==0x7f800000u);
    return x;
}
static uint32_t ref_result(double x) {
    if (fabs(x)<FLT_MIN) return signbit(x)?0x80000000u:0u;
    if (fabs(x)>FLT_MAX) return bits(signbit(x)?-FLT_MAX:FLT_MAX);
    return bits((float)x);
}
static uint32_t ref_add(double a,double b) {
    if (a!=0.0 && a==-b) return signbit(a)?0x80000000u:0u;
    return ref_result(a+b);
}
static uint32_t ref_pi2fd(uint32_t raw) {
    const double exact=(raw>>31)?(double)raw-4294967296.0:(double)raw;
    float nearest=(float)exact;
    if (fabs(nearest)>fabs(exact)) nearest=nextafterf(nearest,0.f);
    return bits(nearest);
}
static uint32_t ref_pf2id(double x) {
    if (x>=2147483648.0) return 0x7fffffffu;
    if (x<=-2147483648.0) return 0x80000000u;
    return (uint32_t)(int32_t)x;
}

static void random_cases(void) {
    for (int i=0;i<100000;++i) {
        uint32_t aa=normal_random(), bb=normal_random(), cc=normal_random(), dd=normal_random();
        double a=finite_value(aa), b=finite_value(bb), c=finite_value(cc), d=finite_value(dd);
        const uint64_t x=pair(aa,bb), y=pair(cc,dd);
        CHECK(nb_pfadd(x,y),pair(ref_add(a,c),ref_add(b,d)));
        CHECK(nb_pfsub(x,y),pair(ref_add(a,-c),ref_add(b,-d)));
        CHECK(nb_pfsubr(x,y),pair(ref_add(c,-a),ref_add(d,-b)));
        CHECK(nb_pfmul(x,y),pair(ref_result(a*c),ref_result(b*d)));
        CHECK(nb_pfacc(x,y),pair(ref_add(a,b),ref_add(c,d)));
        CHECK(nb_pfnacc(x,y),pair(ref_add(a,-b),ref_add(c,-d)));
        CHECK(nb_pfpnacc(x,y),pair(ref_add(a,-b),ref_add(c,d)));
        CHECK(nb_pfmax(x,y),pair(ref_result(fmax(a,c)+0.),ref_result(fmax(b,d)+0.)));
        CHECK(nb_pfmin(x,y),pair(ref_result(fmin(a,c)+0.),ref_result(fmin(b,d)+0.)));
        CHECK(nb_pfcmpeq(x,y),pair(a==c?UINT32_MAX:0,b==d?UINT32_MAX:0));
        CHECK(nb_pfcmpgt(x,y),pair(a>c?UINT32_MAX:0,b>d?UINT32_MAX:0));
        CHECK(nb_pfcmpge(x,y),pair(a>=c?UINT32_MAX:0,b>=d?UINT32_MAX:0));
        CHECK(nb_pf2id(x,y),pair(ref_pf2id(c),ref_pf2id(d)));
        CHECK(nb_pswapd(x,y),pair(dd,cc));
        const uint32_t n=random_bits(),m=random_bits();
        CHECK(nb_pi2fd(x,pair(n,m)),pair(ref_pi2fd(n),ref_pi2fd(m)));
    }
}
int main(void) {
    fixed_cases();
    random_cases();
    printf("nb3d: %u packed-register checks passed (15 operations).\n",checks);
    return 0;
}
