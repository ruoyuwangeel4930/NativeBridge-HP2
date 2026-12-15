#pragma once
#include <stdint.h>

/* Single rendering thread. The UI samples the last interval and can
 * request a copy of the bounded history. All access is under the meter lock.
 * Intervals end after a successful device Present and machine reacquisition. */
enum { NB_HISTORY=4096, NB_FIELDS=31 };
typedef struct {
    int32_t id, elapsed_us, present_us, reacquire_us, waits_us, cpu_us,
            draws, first_draw_us, io_us, io_calls, pace_us, worker_io_us, worker_io_calls, end_ms,
            phase, yield_us, yields, max_yield_us, voluntary_cs, involuntary_cs,
            first_draw_cpu_us, pre_present_us, pre_present_cpu_us,
            vb_locks, vb_discards, vb_fallbacks, vb_lock_us, vb_max_lock_us, vb_bytes,
            first_draw_core, pre_present_core;
} nb_sample;
typedef struct {
    nb_sample samples[NB_HISTORY];
    unsigned head, count;
    uint64_t last_us;
} nb_history;

static inline void nb_reset(nb_history *h) {
    h->head=h->count=0;
    h->last_us=0;
}
static inline void nb_push(nb_history *h, uint64_t now, nb_sample sample) {
    uint64_t last=h->last_us;
    h->last_us=now;
    if (!last || now<=last || now-last>INT32_MAX) {
        h->head=h->count=0;
        return;
    }
    sample.elapsed_us=(int32_t)(now-last);
    sample.end_ms=(int32_t)((now/1000)&INT32_MAX);
    h->samples[h->head]=sample;
    h->head=(h->head+1)%NB_HISTORY;
    if (h->count<NB_HISTORY) ++h->count;
}
/* Low 16 bits are the last interval's rate, high 16 the worst hitch in
 * the last two seconds, in milliseconds. Include a live unfinished hitch. */
static inline int nb_reading(const nb_history *h, uint64_t now) {
    if (!h->last_us || now<h->last_us) return 0xffff;
    uint64_t age=now-h->last_us;
    uint64_t dt=h->count ? h->samples[(h->head+NB_HISTORY-1)%NB_HISTORY].elapsed_us : 0;
    if (age>=25000 && age>dt) dt=age;
    unsigned fps=dt ? (dt>=1000000 ? 0 : (1000000+dt/2)/dt) : 0xffff;
    if (dt && fps>999) fps=999;
    uint64_t worst=age, span=age;
    for (unsigned n=0; n<h->count && span<2000000; n++) {
        uint64_t prior=h->samples[(h->head+NB_HISTORY-1-n)%NB_HISTORY].elapsed_us;
        if (prior>worst) worst=prior;
        span+=prior;
    }
    unsigned ms=worst<25000 ? 0 : worst>=9999000 ? 9999 : (worst+500)/1000;
    return (int)(fps | (ms<<16));
}
