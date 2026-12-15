#pragma once
#include <stdint.h>
#include "math/nb3d.h"
#include "recip/nb_recip.h"
_Noreturn void nb_translation_stop(uint32_t guest_va);
static inline uint32_t nb_movemask8(uint64_t in) {
    uint32_t out=0;
    for (unsigned n=0;n<8;n++) out|=(uint32_t)((in>>(8*n+7))&1u)<<n;
    return out;
}

/* Conservative virtual i686 feature set. PCRecomp's default CPUID_impl
   leaves all registers unchanged on non-MSVC builds. Only report the basic
   x87, TSC, CMPXCHG8B, CMOV and MMX bits. No extended SIMD capabilities. */
static inline void nb_cpuid(uint32_t *a,uint32_t *b,uint32_t *c,uint32_t *d) {
    uint32_t leaf=*a;
    *a=*b=*c=*d=0;
    switch (leaf) {
        case 0:
            *a=1; *b=0x756e6547u; *d=0x49656e69u; *c=0x6c65746eu;
            break;
        case 1:
            *a=0x00000633u;
            *d=(1u<<0)|(1u<<4)|(1u<<8)|(1u<<15)|(1u<<23);
            break;
        case 0x80000000u: *a=0x80000000u; break;
    }
}
