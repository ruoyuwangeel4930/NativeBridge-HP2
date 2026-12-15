/* Link verification only. Expose table inspection, never a guest entry call. */
#include "win32hle.h"
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>

static _Thread_local recomp_ehframe_t *stack_top;

/* Only the structured frame stack is provided here. No claim of SEH delivery. */
void recomp_eh_push(recomp_ehframe_t *f) {
    if (!f || f==stack_top) abort();
    f->prev=stack_top;
    stack_top=f;
}
void recomp_eh_pop(recomp_ehframe_t *f) {
    if (!f || f!=stack_top) abort();
    stack_top=f->prev;
}
_Noreturn void nb_translation_stop(uint32_t pc) {
    fprintf(stderr,"incomplete static translation at %08x\n",pc);
    abort();
}

#include "expected.h"

__attribute__((visibility("default")))
int nb_check_tables(uint32_t *slots, uint32_t *matched) {
    if (!slots || !matched) return -1;
    *slots=0; *matched=0;
    if (recomp_dispatch_count!=NB_EXPECTED || !recomp_lookup(NB_START)) return -2;
    for (uint32_t i=0; i<recomp_dispatch_count; ++i) {
        const recomp_dispatch_entry_t *e=&recomp_dispatch_table[i];
        if (!e->func || (i && (e-1)->address>=e->address) ||
            recomp_lookup(e->address)!=e->func) return -3;
        ++*slots;
    }
    for (uint32_t j=0; j<NB_REQUEST_COUNT; ++j) {
        const win32hle_shim *it=requests[j].table;
        if (!it) continue;
        while (it->name && strcmp(it->name,requests[j].key)) ++it;
        if (it->name && it->fn) ++*matched;
    }
    return 0;
}
