/* Host-only IAT test. No translated program, window, device or guest entry. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "win32hle.h"
#include "pe_loader.h"
#include "hp2.h"

extern const win32hle_shim win32hle_advapi32[];
#ifdef WITH_EXTRA
extern void nb_extra_register(void);
#endif
const uint32_t recomp_dispatch_count = 0;
const recomp_dispatch_entry_t recomp_dispatch_table[] = { { 0, NULL } };
void hp2_call_chain(void) { abort(); }

static const char *source[4096];
static void mark(const char *s) {
    static int first;
    int end = hle_shim_total();
    if (end < first || end > (int)(sizeof source / sizeof source[0])) abort();
    while (first < end) source[first++] = s;
}
static const char *provider(const char *name) {
    for (int i = 0; i < hle_shim_total(); ++i)
        if (!strcmp(hle_shim_name_at(i), name)) return source[i];
    return "missing";
}
#define REGISTER(name) do { win32hle_register(win32hle_##name); mark(#name); } while (0)

int main(int argc, char **argv) {
    unsigned base, span, entry, count;
    if (argc != 2 || scanf("%u%u%u%u", &base, &span, &entry, &count) != 4 ||
            count > 8192 || !count) return 1;
    hle_mem_init();
    hp2_timers_register(); mark("timers");
    hp2_pad_register(); mark("pad");
    REGISTER(kernel32);
    REGISTER(kernel32_ext);
    REGISTER(kernel32_crt);
    REGISTER(module);
    REGISTER(gdi32);
    REGISTER(user32);
    REGISTER(winmm);
    REGISTER(wsock32);
    REGISTER(advapi32);
    REGISTER(dsound);
    REGISTER(dinput);
    hp2_shims_register(); mark("shims");
    hp2_d3d8_register(); mark("d3d8");
#ifdef WITH_EXTRA
    nb_extra_register(); mark("extra");
#endif
    const int size = hle_shim_total();
    pe_image img;
    if (recomp_pe_map(argv[1], &img) || img.base != base || img.span != span ||
            img.entry != entry || img.span < 4 || img.base + (uint64_t)img.span > UINT64_C(1)<<32) return 2;
    const int missing = recomp_pe_bind(&img, hle_resolve);
    if (hle_shim_total() != size) return 3;
    int zero = 0;
    for (unsigned i = 0; i < count; ++i) {
        unsigned rva;
        char name[256];
        if (scanf("%u%255s", &rva, name) != 2 || rva > img.span-4) return 4;
        uint32_t loaded;
        memcpy(&loaded, hle_ptr(img.base + rva), sizeof loaded);
        if (loaded != hle_resolve(name)) return 5;
        if (loaded) {
            if (!hle_name(loaded) || strcmp(name, hle_name(loaded)) ||
                    !recomp_lookup_import(loaded)) return 6;
        } else ++zero;
        printf("%u\t%s\t%s\n", rva, name, provider(name));
    }
    if (zero != missing || hle_shim_total() != size) return 7;
    return 0;
}
