/*
 * timers.c - winmm's multimedia timers on one thread, as Windows has them.
 *
 * The game keeps its 120 Hz clock by setting the next one-shot timer from
 * inside the last one's callback. Upstream starts a host thread for each, and
 * every one of them keeps a 4 MB guest stack for good.
 */
#include <errno.h>
#include <pthread.h>
#include <time.h>
#include "win32hle.h"
#include "hp2.h"

#define TIMERS 16
#define PERIODIC 1u
#define SETS_EVENT 0x10u
#define PULSES_EVENT 0x20u

static struct timer { uint32_t id, delay, proc, user, flags; uint64_t due; } g_timer[TIMERS];
static uint32_t g_next_id = 1, g_running;                       /* the timer whose callback runs now */
static pthread_t g_thread;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_changed;

static uint64_t now_ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
}
static void wait_until(uint64_t due) {                          /* with g_lock held */
#ifdef __APPLE__
    uint64_t now = now_ns(), left = due > now ? due - now : 0;
    struct timespec t = { (time_t)(left / 1000000000u), (long)(left % 1000000000u) };
    pthread_cond_timedwait_relative_np(&g_changed, &g_lock, &t);
#else
    struct timespec t = { (time_t)(due / 1000000000u), (long)(due % 1000000000u) };
    pthread_cond_timedwait(&g_changed, &g_lock, &t);
#endif
}

static void *run(void *unused) {
    (void)unused;
    pthread_mutex_lock(&g_lock);
    for (;;) {
        struct timer *next = NULL;
        for (int i = 0; i < TIMERS; i++)
            if (g_timer[i].id && (!next || g_timer[i].due < next->due)) next = &g_timer[i];
        if (!next) { pthread_cond_wait(&g_changed, &g_lock); continue; }
        uint64_t now = now_ns();
        if (next->due > now) { wait_until(next->due); continue; }
        struct timer t = *next;
        if (t.flags & PERIODIC) {
            next->due += (uint64_t)(t.delay ? t.delay : 1) * 1000000u;
            if (next->due + 1000000000u < now) next->due = now;  /* a second behind: do not catch up in a burst */
        } else {
            next->id = 0;
        }
        g_running = t.id;
        pthread_mutex_unlock(&g_lock);
        if (t.flags & (SETS_EVENT | PULSES_EVENT)) {
            mach_enter(), hle_set_event(t.proc), mach_leave();
        } else {
            uint32_t args[5] = { t.id, 0, t.user, 0, 0 };
            hle_call_guest(t.proc, 5, args);
        }
        pthread_mutex_lock(&g_lock);
        g_running = 0;
        pthread_cond_broadcast(&g_changed);
    }
    return NULL;
}

static void s_timeSetEvent(void) {                              /* (delay, resolution, proc, user, flags) */
    uint32_t id = 0;
    pthread_mutex_lock(&g_lock);
    if (!g_thread) {
#ifdef __APPLE__
        pthread_cond_init(&g_changed, NULL);
#else
        pthread_condattr_t a;
        pthread_condattr_init(&a), pthread_condattr_setclock(&a, CLOCK_MONOTONIC);
        pthread_cond_init(&g_changed, &a);
#endif
        if (pthread_create(&g_thread, NULL, run, NULL)) hle_fatal("no thread for the timers");
    }
    for (int i = 0; i < TIMERS && !id; i++)
        if (!g_timer[i].id) {
            id = g_next_id++;
            g_timer[i] = (struct timer){ id, A32(0), A32(2), A32(3), A32(4), now_ns() + (uint64_t)A32(0) * 1000000u };
        }
    pthread_cond_broadcast(&g_changed);
    pthread_mutex_unlock(&g_lock);
    RET(id, 5);
}
/* No callback runs once this returns: one that is running is waited for, with
 * the machine given up so that it can finish. */
static void s_timeKillEvent(void) {
    uint32_t id = A32(0), result = 97;                          /* MMSYSERR_INVALPARAM */
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < TIMERS; i++)
        if (id && g_timer[i].id == id) g_timer[i].id = 0, result = 0;
    int busy = id && g_running == id && !pthread_equal(g_thread, pthread_self());
    pthread_mutex_unlock(&g_lock);
    if (busy) {
        hle_block_begin();
        pthread_mutex_lock(&g_lock);
        while (g_running == id) pthread_cond_wait(&g_changed, &g_lock);
        pthread_mutex_unlock(&g_lock);
        hle_block_end();
    }
    RET(result, 1);
}

static const win32hle_shim shims[] = {
    { "timeSetEvent", s_timeSetEvent }, { "timeKillEvent", s_timeKillEvent }, { NULL, NULL } };
void hp2_timers_register(void) { win32hle_register(shims); }
