/* Model the first failing memory read inside an MSVC __try region.
   Resolve the local filter through the same guest dispatch as all callbacks.
   Unsupported frame shapes stop instead of guessing a continuation. */
#include <stdio.h>
#include <stdint.h>
#include "win32hle.h"
extern _Noreturn void nb_translation_stop(uint32_t);

void nb_low_read(uint32_t pc, uint32_t addr, uint32_t landing) {
    uint32_t rec = MEM32(g_fs_base), frame = g_ebp;
    if (addr >= 4096 || rec < 65536 || rec + 16 != frame ||
        MEM32(frame-4) != 0) nb_translation_stop(pc);
    uint32_t scope=MEM32(rec+8);
    if(scope<65536 || MEM32(scope)!=UINT32_MAX ||
       !MEM32(scope+4) || MEM32(scope+8)!=landing) nb_translation_stop(pc);
    uint32_t filter=MEM32(scope+4);
    if(!recomp_lookup(filter)) nb_translation_stop(pc);
    /* x86 EXCEPTION_POINTERS, EXCEPTION_RECORD and integer/control CONTEXT. */
    uint32_t mark=hle_scratch_mark(), pointers=hle_scratch(8+80+716);
    uint32_t er=pointers+8, context=er+80;
    MEM32(pointers)=er; MEM32(pointers+4)=context;
    MEM32(er)=0xc0000005u; MEM32(er+12)=pc; MEM32(er+16)=2;
    MEM32(er+20)=0; MEM32(er+24)=addr;
    MEM32(context)=0x10003;
    MEM32(context+156)=g_edi; MEM32(context+160)=g_esi; MEM32(context+164)=g_ebx;
    MEM32(context+168)=g_edx; MEM32(context+172)=g_ecx; MEM32(context+176)=g_eax;
    MEM32(context+180)=frame; MEM32(context+184)=pc; MEM32(context+196)=g_esp;
    uint32_t old=MEM32(frame-20);
    MEM32(frame-20)=pointers;
    uint32_t action=hle_call_guest(filter,0,NULL);
    MEM32(frame-20)=old;
    hle_scratch_release(mark);
    fprintf(stderr,"[seh] low read %08X at %08X, filter action %d\n",addr,pc,(int)action);
    if(action!=1) nb_translation_stop(pc);
}
