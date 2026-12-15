/* App-side timing only. No GPU barriers, frame readback or file writes.
 * This meter has one writer per guest rendering thread and a UI reader. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE 1
#endif
#include <jni.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/resource.h>
#include "win32hle.h"
#include "frame_stats.h"
#include "pace.h"

#ifndef NB_GETCPU
#if defined(__linux__)
#define NB_GETCPU sched_getcpu
#else
#define NB_GETCPU() (-1)
#endif
#endif

static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
static nb_history history;
static _Atomic unsigned last_wait_caller;
static _Atomic uint64_t worker_us;
static _Atomic unsigned worker_calls;
static uint64_t prev_worker_us;
static unsigned prev_worker_calls;
static _Atomic unsigned epoch; /* odd while enabled; changes on pause or toggle */
static _Thread_local struct {
    unsigned epoch;
    uint64_t start, cpu, wait_start, blocked, reacquire, presenting, present, first_draw;
    uint64_t io, pace, yield_us, max_yield, first_cpu, pre_present, pre_cpu;
    uint64_t vb_ns, vb_max_ns;
    long voluntary, involuntary;
    unsigned io_calls, yields;
    unsigned vb_locks, vb_discards, vb_fallbacks, vb_bytes;
    int switches_valid, first_core, pre_core;
} t;

static uint64_t nanos(clockid_t clock) {
    struct timespec ts;
    clock_gettime(clock,&ts);
    return (uint64_t)ts.tv_sec*1000000000+ts.tv_nsec;
}
static uint64_t micros(clockid_t clock) { return nanos(clock)/1000; }
static uint64_t now(void) { return micros(CLOCK_MONOTONIC); }

uint64_t nb_io_begin(void) { return (atomic_load(&epoch)&1) ? now() : 0; }
void nb_io_end(uint64_t stamp) {
    if (!stamp) return;
    uint64_t elapsed=now()-stamp;
    if (t.epoch) {
        t.io+=elapsed;
        ++t.io_calls;
    } else {
        atomic_fetch_add_explicit(&worker_us,elapsed,memory_order_relaxed);
        atomic_fetch_add_explicit(&worker_calls,1,memory_order_relaxed);
    }
}

void __real_hle_block_begin(void);
void __real_hle_block_end(void);
void __wrap_hle_block_begin(void) {
    if (t.epoch) atomic_store_explicit(&last_wait_caller,g_cur_func,memory_order_relaxed);
    __real_hle_block_begin();
    if (t.epoch) t.wait_start=now();
}
void __wrap_hle_block_end(void) {
    uint64_t end=t.wait_start ? now() : 0;
    __real_hle_block_end();
    if (t.wait_start) {
        t.blocked+=end-t.wait_start;
        t.reacquire+=now()-end;
        t.wait_start=0;
    }
}
/* Internal cooperative handovers do not pass through the external
 * --wrap hooks. Record them separately, on the rendering thread only. */
uint64_t nb_yield_begin(void) { return t.epoch ? now() : 0; }
void nb_yield_end(uint64_t stamp) {
    if (!stamp) return;
    uint64_t span=now()-stamp;
    ++t.yields;
    t.yield_us+=span;
    if (span>t.max_yield) t.max_yield=span;
}

/* One guest VB Lock, including any retry. Sum in ns before converting
 * short calls to us. Never read a clock on the disabled path. */
uint64_t nb_vb_begin(void) { return t.epoch ? nanos(CLOCK_MONOTONIC) : 0; }
void nb_vb_end(uint64_t stamp, unsigned discarded, unsigned fallback, unsigned bytes) {
    if (!stamp) return;
    uint64_t span=nanos(CLOCK_MONOTONIC)-stamp;
    ++t.vb_locks;
    if (discarded) {
        ++t.vb_discards;
        t.vb_bytes+=bytes;
    }
    if (fallback) ++t.vb_fallbacks;
    t.vb_ns+=span;
    if (span>t.vb_max_ns) t.vb_max_ns=span;
}

void nb_present_begin(void) {
    if (!t.epoch) return;
    t.pre_core=NB_GETCPU();
    t.pre_cpu=micros(CLOCK_THREAD_CPUTIME_ID);
    t.pre_present=t.presenting=now();
}
void nb_present_end(void) {
    if (t.presenting) {
        t.present+=now()-t.presenting;
        t.presenting=0;
    }
}
void nb_first_draw(void) {
    if (!t.epoch) return;
    t.first_draw=now();
    t.first_cpu=micros(CLOCK_THREAD_CPUTIME_ID);
    t.first_core=NB_GETCPU();
}
extern unsigned nb_current_phase(void);

void nb_meter_frame(unsigned id, unsigned draws) {
    unsigned current=atomic_load(&epoch);
    if (!(current&1)) { t.epoch=0; return; }
    struct rusage usage={0};
    int valid=getrusage(RUSAGE_THREAD,&usage)==0;
    uint64_t end=now(), cpu=micros(CLOCK_THREAD_CPUTIME_ID);
    pthread_mutex_lock(&lock);
    if (current==atomic_load(&epoch)) {
        if (t.epoch!=current) nb_reset(&history);
        uint64_t us=atomic_load(&worker_us);
        unsigned calls=atomic_load(&worker_calls);
        nb_sample s={.id=id, .present_us=t.present, .reacquire_us=t.reacquire,
            .worker_io_us=us-prev_worker_us, .worker_io_calls=calls-prev_worker_calls,
            .waits_us=t.blocked>=t.present+t.pace ? t.blocked-t.present-t.pace : 0,
            .io_us=t.io, .io_calls=t.io_calls, .pace_us=t.pace,
            .cpu_us=t.epoch==current ? cpu-t.cpu : 0, .draws=draws,
            .first_draw_us=t.first_draw ? (int32_t)(t.first_draw-t.start) : -1,
            .phase=nb_current_phase(), .yield_us=t.yield_us, .yields=t.yields,
            .max_yield_us=t.max_yield,
            .voluntary_cs=valid && t.switches_valid ? usage.ru_nvcsw-t.voluntary : -1,
            .involuntary_cs=valid && t.switches_valid ? usage.ru_nivcsw-t.involuntary : -1,
            .first_draw_cpu_us=t.first_cpu ? (int32_t)(t.first_cpu-t.cpu) : -1,
            .pre_present_us=t.pre_present ? (int32_t)(t.pre_present-t.start) : -1,
            .pre_present_cpu_us=t.pre_cpu ? (int32_t)(t.pre_cpu-t.cpu) : -1,
            .vb_locks=t.vb_locks, .vb_discards=t.vb_discards, .vb_fallbacks=t.vb_fallbacks,
            .vb_lock_us=t.vb_ns/1000, .vb_max_lock_us=t.vb_max_ns/1000, .vb_bytes=t.vb_bytes,
            .first_draw_core=t.first_draw ? t.first_core : -1,
            .pre_present_core=t.pre_present ? t.pre_core : -1};
        nb_push(&history,end,s);
        prev_worker_us=us;
        prev_worker_calls=calls;
    }
    pthread_mutex_unlock(&lock);
    memset(&t,0,sizeof(t));
    t.epoch=current;
    t.start=end;
    t.cpu=cpu;
    t.switches_valid=valid;
    t.voluntary=usage.ru_nvcsw;
    t.involuntary=usage.ru_nivcsw;
}

JNIEXPORT jint JNICALL Java_dev_nativebridge_racer_MainActivity_frameRate(
        JNIEnv *env, jclass cls, jboolean enabled) {
    (void)env; (void)cls;
    pthread_mutex_lock(&lock);
    if ((atomic_load(&epoch)&1)!=(unsigned)!!enabled) {
        nb_reset(&history);
        atomic_fetch_add(&epoch,1);
    }
    int reading=enabled ? nb_reading(&history,now()) : 0xffff;
    pthread_mutex_unlock(&lock);
    return reading;
}

extern void nb_mix_stats(int64_t *values);
JNIEXPORT jlongArray JNICALL Java_dev_nativebridge_racer_MainActivity_frameStatus(
        JNIEnv *env, jclass cls) {
    (void)cls;
    jlong data[11]={0};
    pthread_mutex_lock(&lock);
    data[0]=now()/1000;
    data[1]=history.last_us/1000;
    if (history.count) data[2]=history.samples[(history.head+NB_HISTORY-1)%NB_HISTORY].id;
    pthread_mutex_unlock(&lock);
    data[3]=atomic_load(&last_wait_caller);
    nb_mix_stats(data+4);
    jlongArray result=(*env)->NewLongArray(env,11);
    if (result) (*env)->SetLongArrayRegion(env,result,0,11,data);
    return result;
}

/* Only used for an explicit dumpsys request. Copy before entering the JVM. */
JNIEXPORT jintArray JNICALL Java_dev_nativebridge_racer_MainActivity_frameHistory(
        JNIEnv *env, jclass cls) {
    (void)cls;
    _Static_assert(sizeof(nb_sample)==NB_FIELDS*sizeof(jint),"sample layout");
    jint *data=malloc(sizeof(history.samples));
    if (!data) return NULL;
    pthread_mutex_lock(&lock);
    unsigned n=history.count, start=(history.head+NB_HISTORY-n)%NB_HISTORY;
    unsigned first=n<NB_HISTORY-start ? n : NB_HISTORY-start;
    memcpy(data,history.samples+start,first*sizeof(nb_sample));
    memcpy(data+first*NB_FIELDS,history.samples,(n-first)*sizeof(nb_sample));
    pthread_mutex_unlock(&lock);
    jintArray result=(*env)->NewIntArray(env,n*NB_FIELDS);
    if (result && n) (*env)->SetIntArrayRegion(env,result,0,n*NB_FIELDS,data);
    free(data);
    return result;
}

/* The frame clock continues when the counter is hidden. Wait only with
 * the guest machine released. Never wait on the UI thread. */
static nb_pacer pacer;
static pthread_mutex_t pace_lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t tick_ready=PTHREAD_COND_INITIALIZER;
JNIEXPORT void JNICALL Java_dev_nativebridge_racer_MainActivity_frameTick(
        JNIEnv *env, jclass cls, jlong stamp) {
    (void)env; (void)cls;
    pthread_mutex_lock(&pace_lock);
    nb_tick(&pacer,stamp);
    if (!stamp || pacer.credits) pthread_cond_signal(&tick_ready);
    pthread_mutex_unlock(&pace_lock);
}

void nb_pace(void) {
    uint64_t start=t.epoch ? now() : 0;
    pthread_mutex_lock(&pace_lock);
    if (pacer.last_ns && !pacer.credits) {
        struct timespec until;
        clock_gettime(CLOCK_REALTIME,&until);
        until.tv_nsec+=24000000;
        if (until.tv_nsec>=1000000000) {
            ++until.tv_sec;
            until.tv_nsec-=1000000000;
        }
        while (pacer.last_ns && !pacer.credits) {
            if (pthread_cond_timedwait(&tick_ready,&pace_lock,&until)) {
                /* No UI ticks during lifecycle changes. Fall back to FIFO
                 * until the next real callback re-establishes the clock. */
                nb_tick(&pacer,0);
                break;
            }
        }
    }
    if (pacer.credits) --pacer.credits;
    pthread_mutex_unlock(&pace_lock);
    if (start) t.pace+=now()-start;
}
