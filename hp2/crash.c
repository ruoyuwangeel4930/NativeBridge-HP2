/*
 * crash.c - what a fault in translated code says before the process goes.
 *
 * The translated functions are ordinary C functions named after their guest
 * address, so the host's own stack is the guest's call chain.
 */
#include <execinfo.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "win32hle.h"
#include "hp2.h"

void hp2_call_chain(void) {
    char text[512];
    int n;
    const char *dump = getenv("HP2_DUMP");                      /* guest addresses to show, "7929E0 14AA63A0" */
    for (char *end; dump && *dump; dump = end) {
        uint32_t va = (uint32_t)strtoul(dump, &end, 16);
        if (end == dump) break;
        for (int row = 0; row < 8; row++) {
            n = snprintf(text, sizeof text, "[dump] %08X:", va + (uint32_t)row * 16);
            for (int i = 0; i < 4; i++) n += snprintf(text + n, sizeof text - (size_t)n, " %08X", MEM32(va + (uint32_t)(row * 16 + i * 4)));
            text[n++] = '\n';
            write(2, text, (size_t)n);
        }
    }
    void *frames[48];
    backtrace_symbols_fd(frames, backtrace(frames, 48), 2);
}
static void fault(int sig, siginfo_t *si, void *context) {
    (void)context;
    uintptr_t at = (uintptr_t)si->si_addr, base = (uintptr_t)g_mem_base;
    char text[512];
    int n = snprintf(text, sizeof text, "\n[crash] %s at %p%s", strsignal(sig), si->si_addr,
                     at - base < (1ull << 32) ? "" : " (outside the game's memory)\n");
    if (at - base < (1ull << 32)) n += snprintf(text + n, sizeof text - (size_t)n, " = guest %08X\n", (uint32_t)(at - base));
    n += snprintf(text + n, sizeof text - (size_t)n,
                  "[crash] in function %08X, last Windows call %s\n"
                  "[crash] at its last call: eax %08X ecx %08X edx %08X ebx %08X esp %08X ebp %08X esi %08X edi %08X\n",
                  g_cur_func, g_cur_import ? g_cur_import : "none", g_eax, g_ecx, g_edx, g_ebx, g_esp, g_ebp, g_esi, g_edi);
    write(2, text, (size_t)n);
    hp2_call_chain();
    _exit(139);
}
void hp2_crash_reports(void) {
    struct sigaction a;
    memset(&a, 0, sizeof a);
    a.sa_sigaction = fault, a.sa_flags = SA_SIGINFO | SA_RESETHAND;
    sigaction(SIGSEGV, &a, NULL), sigaction(SIGBUS, &a, NULL), sigaction(SIGILL, &a, NULL), sigaction(SIGFPE, &a, NULL);
    sigaction(SIGTRAP, &a, NULL), sigaction(SIGABRT, &a, NULL);
}
