/* The real-time thread only counts the final signed-16 stereo output.
   The counts include SFX; they do not identify an individual music voice. */
#include <stdatomic.h>
#include <android/log.h>

static atomic_uint nb_voices, nb_plays, nb_opens;
static atomic_uint nb_writes, nb_wraps, nb_retiring;
static atomic_ullong nb_input, nb_pcm, nb_nonzero, nb_next;
_Static_assert(ATOMIC_LLONG_LOCK_FREE == 2, "lock-free counters required");

void nb_mix_finish(void) {
    atomic_store(&nb_retiring,1);
}

/* Called only on the audio thread. Keep advancing DirectSound cursors
 * during the final fade. No locks, sleeps or device calls on this path. */
static void nb_mix_fade(int16_t *data, unsigned frames) {
    static unsigned remaining=441;
    if (!atomic_load(&nb_retiring)) return;
    for (unsigned i=0;i<frames;i++) {
        if (remaining) --remaining;
        for (unsigned ch=0;ch<2;ch++) {
            int16_t *v=data+2*i+ch;
            *v=(int16_t)((int)*v*(int)remaining/441);
        }
    }
}

void nb_mix_stats(int64_t *values) {
    values[0]=atomic_load(&nb_voices);
    values[1]=atomic_load(&nb_writes);
    values[2]=atomic_load(&nb_wraps);
    values[3]=atomic_load(&nb_input);
    values[4]=atomic_load(&nb_pcm);
    values[5]=atomic_load(&nb_nonzero);
    values[6]=atomic_load(&nb_retiring);
}

static void nb_mix_count(unsigned voices, const uint8_t *data, unsigned n) {
    unsigned nz = 0;
    for (unsigned i=0; i<n; ++i) nz += data[i] != 0;
    atomic_store_explicit(&nb_voices, voices, memory_order_relaxed);
    atomic_fetch_add_explicit(&nb_pcm, n, memory_order_relaxed);
    atomic_fetch_add_explicit(&nb_nonzero, nz, memory_order_relaxed);
}

/* Guest-side only. Deltas of successive log entries show if a stream stalled.
   No file paths, user identifiers, PCM data, or samples are retained. */
static void nb_mix_report(void) {
    unsigned long long next = atomic_load_explicit(&nb_next, memory_order_relaxed);
    unsigned long long now = SDL_GetTicks();
    if (now < next || !atomic_compare_exchange_strong(&nb_next, &next, now + 5000)) return;
    __android_log_print(ANDROID_LOG_INFO, "NativeBridge",
        "mixer voices=%u plays=%u asfOpens=%u asfBytes=%llu pcmBytes=%llu nonzeroBytes=%llu",
        atomic_load(&nb_voices), atomic_load(&nb_plays), atomic_load(&nb_opens),
        atomic_load(&nb_input), atomic_load(&nb_pcm), atomic_load(&nb_nonzero));
}
void nb_mix_read(unsigned open, unsigned bytes) {
    if (open) atomic_fetch_add_explicit(&nb_opens, 1, memory_order_relaxed);
    if (bytes) atomic_fetch_add_explicit(&nb_input, bytes, memory_order_relaxed);
    nb_mix_report();
}
