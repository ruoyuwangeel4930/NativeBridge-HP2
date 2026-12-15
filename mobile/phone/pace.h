#pragma once
#include <stdint.h>

/* Issue at most one frame per display tick near 60 Hz. Allow one extra
 * credit after a short delay, never a full swapchain of catch-up frames.
 * Android can choose a different refresh rate despite the window request. */
typedef struct {
    int64_t last_ns, remainder;
    unsigned credits;
} nb_pacer;

static inline void nb_tick(nb_pacer *p, int64_t stamp) {
    if (stamp<=0) {
        *p=(nb_pacer){0};
        return;
    }
    if (stamp<=p->last_ns) return;
    int64_t delta=stamp-p->last_ns;
    unsigned add;
    if (!p->last_ns || delta>60000000) {
        p->remainder=0;
        p->credits=0;
        add=1;
    } else if (delta>=15800000 && delta<=18000000) {
        p->remainder=0;
        add=1;
    } else {
        p->remainder+=delta*60;
        add=(unsigned)(p->remainder/1000000000);
        p->remainder%=1000000000;
    }
    p->last_ns=stamp;
    p->credits=p->credits+add>2 ? 2 : p->credits+add;
}
