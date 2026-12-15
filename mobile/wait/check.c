/* Exercise actual Win32 shims in the serialised guest. No guest executable. */
#ifdef NDEBUG
#error "The synthetic wait test requires assertions"
#endif
#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "win32hle.h"

extern volatile unsigned hle_dbg_takes, hle_dbg_yields;
enum { WORKERS = 5, ROUNDS = 200, TIMEOUT = 258 };
#define FOREVER UINT32_MAX

/* Every ordinary import may give the guest machine to a waiting worker.
 * For two race tests, dispatch the second operation as a guest callback
 * calling the real shim body, with the same guest stack and no yield in
 * between. This makes Set/Reset and Close/reuse deterministic. */
enum { CREATE_NOW = 0x401000, RESET_NOW = 0x401100 };
static void kernel_body(const char *name) {
    for (const win32hle_shim *p = win32hle_kernel32; p->name; ++p) {
        if (!strcmp(name, p->name)) { p->fn(); return; }
    }
    assert(0);
}
static void create_now(void) { kernel_body("CreateEventA"); }
static void reset_now(void) { kernel_body("ResetEvent"); }
const recomp_dispatch_entry_t recomp_dispatch_table[] = {
    {CREATE_NOW, create_now}, {RESET_NOW, reset_now}
};
const uint32_t recomp_dispatch_count = 2;

static uint32_t create_event(unsigned manual, unsigned initial) {
    uint32_t h = hle_call_guest(hle_resolve("CreateEventA"), 4,
                                (uint32_t[]){0, manual, initial, 0});
    assert(h);
    return h;
}
static void perform(const char *name, uint32_t h) {
    assert(hle_call_guest(hle_resolve(name), 1, &h) == 1);
}
static uint32_t wait_one(uint32_t h, uint32_t timeout) {
    return hle_call_guest(hle_resolve("WaitForSingleObject"), 2,
                          (uint32_t[]){h, timeout});
}

/* A registered wait hook can become ready without SetEvent. */
static unsigned polls;
static int on_third_poll(uint32_t h) {
    assert(hle_handle_type(h) == HLE_H_EVENT);
    return ++polls == 3;
}
static void basic(void) {
    uint32_t h = create_event(0, 1);
    assert(wait_one(h, 0) == 0);
    assert(wait_one(h, 0) == TIMEOUT);
    perform("SetEvent", h);
    perform("SetEvent", h);
    assert(wait_one(h, FOREVER) == 0);
    assert(wait_one(h, 0) == TIMEOUT); /* auto-reset signals coalesce */
    uint64_t start = hle_mono_ns();
    assert(wait_one(h, 12) == TIMEOUT);
    assert(hle_mono_ns() - start >= 11000000); /* upstream uses integer ms */
    hle_wait_hook = on_third_poll;
    assert(wait_one(h, FOREVER) == 0 && polls == 3);
    hle_wait_hook = NULL;
    perform("CloseHandle", h);
    assert(wait_one(h, 0) == UINT32_MAX);
    assert(hle_get_last_error() == 6);

    h = create_event(1, 0);
    perform("SetEvent", h);
    assert(wait_one(h, FOREVER) == 0 && wait_one(h, 0) == 0);
    perform("ResetEvent", h);
    assert(wait_one(h, 0) == TIMEOUT);
    uint32_t other = create_event(0, 1);
    mach_enter();
    assert(hle_wait(2, (uint32_t[]){h, other}, 0, 100) == 1);
    mach_leave();
    assert(wait_one(other, 0) == TIMEOUT);
    perform("CloseHandle", h);
    perform("CloseHandle", other);
    uint32_t m = hle_call_guest(hle_resolve("CreateMutexA"), 3, (uint32_t[]){0, 0, 0});
    assert(m && wait_one(m, FOREVER) == 0 && wait_one(m, 0) == 0);
    perform("ReleaseMutex", m);
    perform("ReleaseMutex", m);
    perform("CloseHandle", m);
    puts("PASS auto/manual persistence, 0/12 ms, hook, invalid handle, wait-any and mutex");
}

typedef struct {
    uint32_t event;
    pthread_t threads[WORKERS];
    _Atomic unsigned entered, finished;
    unsigned order[WORKERS];
} group;

static void *park(void *arg) {
    group *g = arg;
    mach_enter();
    /* Publish entry with the machine held. There is no yield before hle_wait
     * releases the machine, so the next acquisition observes a parked thread. */
    unsigned k = atomic_fetch_add(&g->entered, 1);
    uint32_t stack = g_esp;
    g_esi = 0x13572468u + k;
    assert(hle_wait(1, &g->event, 0, FOREVER) == 0);
    assert(g_esp == stack && g_esi == 0x13572468u + k);
    unsigned n = atomic_load(&g->finished);
    g->order[n] = k;
    atomic_store(&g->finished, n + 1);
    mach_leave();
    return NULL;
}
static void await_count(_Atomic unsigned *value, unsigned target) {
    uint64_t start = hle_mono_ns();
    while (atomic_load(value) < target) {
        assert(hle_mono_ns() - start < 3000000000ull);
        usleep(100);
    }
    assert(atomic_load(value) == target);
}
static void start_group(group *g, int manual) {
    g->event = create_event(manual, 0);
    for (unsigned i = 0; i < WORKERS; i++)
        assert(pthread_create(&g->threads[i], NULL, park, g) == 0);
    await_count(&g->entered, WORKERS);
    mach_enter();
    assert(!atomic_load(&g->finished));
    mach_leave();
}
static void join_group(group *g) {
    await_count(&g->finished, WORKERS);
    for (unsigned i = 0; i < WORKERS; i++)
        assert(pthread_join(g->threads[i], NULL) == 0);
}

static void auto_reset(void) {
    group g = {0};
    start_group(&g, 0);
    for (unsigned i = 0; i < WORKERS; i++) {
        if (i & 1) {
            mach_enter();
            hle_set_event(g.event);
            mach_leave();
        } else {
            perform("SetEvent", g.event);
        }
        await_count(&g.finished, i + 1);
        assert(wait_one(g.event, 0) == TIMEOUT);
        if (!NB_BASELINE) assert(g.order[i] == i);
    }
    join_group(&g);
    perform("CloseHandle", g.event);
    puts(NB_BASELINE ? "PASS single wake" : "PASS single wake, FIFO");
}

static void races(void) {
    group g = {0};
    start_group(&g, 1);
    mach_enter();
    perform("SetEvent", g.event);
    assert(hle_call_guest(RESET_NOW, 1, &g.event) == 1);
    assert(!atomic_load(&g.finished));
    mach_leave();
    join_group(&g);
    assert(wait_one(g.event, 0) == TIMEOUT);
    perform("CloseHandle", g.event);

    group closed = {0};
    start_group(&closed, 0);
    mach_enter();
    perform("CloseHandle", closed.event);
    uint32_t next = hle_call_guest(CREATE_NOW, 4, (uint32_t[]){0, 0, 1, 0});
    assert(next == closed.event && !atomic_load(&closed.finished));
    mach_leave();
    join_group(&closed);
    assert(wait_one(next, 0) == 0 && wait_one(next, 0) == TIMEOUT);
    perform("CloseHandle", next);
    puts("PASS immediate reset after broadcast, close and immediate reuse without signal theft");
}

typedef struct { uint32_t start, ack; } channel;
static void *relay(void *arg) {
    channel *c = arg;
    for (int i = 0; i < ROUNDS; ++i) {
        assert(wait_one(c->start, FOREVER) == 0);
        perform("SetEvent", c->ack);
    }
    return NULL;
}
static void stress(void) {
    channel channels[WORKERS];
    pthread_t ids[WORKERS];
    for (int i = 0; i < WORKERS; ++i) {
        channels[i] = (channel){create_event(0, 0), create_event(0, 0)};
        assert(pthread_create(&ids[i], NULL, relay, &channels[i]) == 0);
    }
    for (int j = 0; j < ROUNDS; ++j) {
        for (int i = 0; i < WORKERS; ++i)
            perform("SetEvent", channels[i].start);
        for (int i = 0; i < WORKERS; ++i)
            assert(wait_one(channels[i].ack, j % 2 ? 1000 : FOREVER) == 0);
    }
    for (int i = 0; i < WORKERS; ++i) {
        assert(pthread_join(ids[i], NULL) == 0);
        assert(wait_one(channels[i].start, 0) == TIMEOUT);
        assert(wait_one(channels[i].ack, 0) == TIMEOUT);
        perform("CloseHandle", channels[i].start);
        perform("CloseHandle", channels[i].ack);
    }
    printf("PASS %d round trips via SetEvent/WaitForSingleObject imports\n", WORKERS * ROUNDS);
}

static void contention(void) {
    group g = {0};
    start_group(&g, 1);
    mach_enter();
    unsigned before = hle_dbg_takes;
    uint64_t start = hle_mono_ns();
    mach_leave();
    usleep(250000);
    mach_enter();
    unsigned idle = hle_dbg_takes - before - 1; /* exclude our own acquisition */
    uint64_t idle_ns = hle_mono_ns() - start;
    uint32_t get_tid = hle_resolve("GetCurrentThreadId"), me = hle_thread_id();
    unsigned calls = 0, yields = hle_dbg_yields;
    before = hle_dbg_takes;
    start = hle_mono_ns();
    do {
        for (unsigned i = 0; i < 128; i++) assert(hle_call_guest(get_tid, 0, NULL) == me);
        calls += 128;
    } while (hle_mono_ns() - start < 250000000);
    uint64_t busy_ns = hle_mono_ns() - start;
    unsigned busy = hle_dbg_takes - before;
    yields = hle_dbg_yields - yields;
    mach_leave();
    printf("variant=%s waiters=%d idle_ms=%.2f idle_takes=%u import_ms=%.2f "
           "imports=%u import_takes=%u import_yields=%u\n",
           NB_BASELINE ? "baseline" : "candidate", WORKERS, idle_ns / 1e6, idle,
           busy_ns / 1e6, calls, busy, yields);
    assert(!atomic_load(&g.finished));
    if (!NB_BASELINE) assert(idle < 10 && busy < 10);
    perform("SetEvent", g.event);
    join_group(&g);
    assert(wait_one(g.event, 0) == 0);
    perform("ResetEvent", g.event);
    assert(wait_one(g.event, 0) == TIMEOUT);
    perform("CloseHandle", g.event);
    puts("PASS manual broadcast and persistence");
}

int main(void) {
    setvbuf(stdout, NULL, _IOLBF, 0);
    alarm(30);
    hle_mem_init();
    win32hle_register(win32hle_kernel32);
    win32hle_register(win32hle_kernel32_ext);
    basic();
    auto_reset();
    if (!NB_BASELINE) races();
    else puts("SKIP immediate reset, FIFO and reuse on polling baseline");
    stress();
    contention();
    return 0;
}
