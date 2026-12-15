/* The retail mixer continually writes small chunks into a looping DS
 * buffer. A loop with a fixed sound must keep playing indefinitely.
 * Only arm the guard after repeated partial updates during playback.
 * Accessed under g_mix. Positions and remaining time use source frames. */
typedef struct {
    unsigned refills;
    double left;
    float gain;
} nb_ring;

static inline void nb_refill(nb_ring *s, unsigned bytes, unsigned start,
        unsigned written, unsigned block, double pos, unsigned rate) {
    if (!block || !written || !rate || start>=bytes) return;
    if (written>=bytes) { *s=(nb_ring){0}; return; }
    if (s->refills<8) {
        ++s->refills;
        s->gain=1.f;
    }
    double length=(double)bytes/block;
    double left=((uint64_t)start+written)%bytes/(double)block-pos;
    if (left<=0) left+=length;
    /* Give a producer that trails the callback time to refill. Never let
     * stale data survive a whole revolution, even across a wrapped write. */
    double grace=rate*.060;
    if (left<grace) left=grace;
    s->left=left<length ? left : length;
}

static inline float nb_stream_gain(nb_ring *s, double step, unsigned rate) {
    if (s->refills<8) return 1.f;
    double ramp=rate*.010;
    if (s->left<=0 || ramp<=0) return s->gain=0;
    s->left-=step;
    if (s->left<ramp) {
        float limit=s->left>0 ? (float)(s->left/ramp) : 0.f;
        if (s->gain>limit) s->gain=limit;
    } else if (s->gain<1.f) {
        s->gain+=(float)(step/ramp);
        if (s->gain>1.f) s->gain=1.f;
    }
    return s->gain;
}
