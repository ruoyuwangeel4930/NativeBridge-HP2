/*
 * eh.c - the landing pads of translated functions that catch C++ exceptions.
 *
 * Each such body announces itself here on entry (RECOMP_EH_FRAME) and leaves
 * on return. upstream's native32/eh32.c dispatches throws over the same list,
 * but needs windows.h; nothing here does that yet, so a throw still ends the
 * run in upstream's RaiseException, naming where it came from.
 */
#include "recomp_types.h"

static _Thread_local recomp_ehframe_t *t_frames;                /* newest first */

void recomp_eh_push(recomp_ehframe_t *f) { f->prev = t_frames, t_frames = f; }
void recomp_eh_pop(recomp_ehframe_t *f) {
    for (recomp_ehframe_t *p = t_frames; p; p = p->prev)        /* a longjmp past it already dropped it */
        if (p == f) { t_frames = f->prev; return; }
}
