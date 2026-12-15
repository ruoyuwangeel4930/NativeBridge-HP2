#pragma once
#include <SDL3/SDL.h>

/* SDL 3.4.10 on Android queues a lifecycle WAKE for every event, even the
 * synthetic end-of-poll marker. WaitEventTimeout filters that marker out
 * and immediately consumes its own WAKE, spinning up to the full timeout.
 * We never need that marker because a batch uses one bounded queue read. */
static inline void nb_event_init(void) {
    SDL_SetEventEnabled(SDL_EVENT_POLL_SENTINEL, false);
}

enum { NB_EVENT_BATCH = 64 };
static inline int nb_events(SDL_Event batch[NB_EVENT_BATCH]) {
    if (!SDL_WaitEventTimeout(batch, 8)) return 0;
    /* No additional pumps during the drain. A continuous stream of motion
     * events cannot starve poll_input, and the next batch keeps FIFO order. */
    int n = SDL_PeepEvents(batch + 1, NB_EVENT_BATCH - 1, SDL_GETEVENT,
                           SDL_EVENT_FIRST, SDL_EVENT_LAST);
    return n > 0 ? 1 + n : 1;
}
