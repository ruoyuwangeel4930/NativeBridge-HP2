/*
 * game.c - map the demo's program, bind it and run it.
 *
 * upstream's host.c does the same for every module it has; this registers only
 * the ones this program imports from, so that OLE, DirectDraw, Bink and Miles
 * are not linked.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "win32hle.h"
#include "pe_loader.h"
#include "hp2.h"

extern const win32hle_shim win32hle_advapi32[];

int hp2_run(const char *dir, const char *exe, const char *save, const char *args) {
    static const win32hle_shim *const modules[] = {
        win32hle_kernel32, win32hle_kernel32_ext, win32hle_kernel32_crt, win32hle_module, win32hle_gdi32,
        win32hle_user32, win32hle_winmm, win32hle_wsock32, win32hle_advapi32, win32hle_dsound, win32hle_dinput };
    char path[2048], guest[512], line[1024], *where = realpath(dir, NULL), *writes = save ? realpath(save, NULL) : NULL;
    pe_image img;

    if (!where || chdir(where)) { perror(dir); return 1; }      /* the game opens its files relative to its folder */
    hle_mem_init();
    hle_set_drive('C', where);
    if (writes) hle_set_overlay(where, writes), hp2_pad_files(where, writes);
    hp2_timers_register(), hp2_pad_register();                  /* before upstream's: the first of a name counts */
    for (size_t i = 0; i < sizeof modules / sizeof *modules; i++) win32hle_register(modules[i]);
    hp2_shims_register();
    hp2_d3d8_register();

    snprintf(path, sizeof path, "%s/%s", where, exe);
    if (recomp_pe_map(path, &img)) return 1;
    hle_guest_path(path, guest, sizeof guest);
    hle_module_add(guest, img.base, img.resource_rva, img.resource_size, 1);
    hle_module_add("C:\\WINDOWS\\SYSTEM32\\D3D8.DLL", 0x7E800000u, 0, 0, 0);     /* the game looks whether it is there */
    snprintf(line, sizeof line, "\"%s\" %s", guest, args ? args : "");
    hle_set_command_line(line);
    int missing = recomp_pe_bind(&img, hle_resolve_or_stub);
    fprintf(stderr, "[hp2] %s mapped at %08X, entry %08X, %d imports unbound\n", guest, img.base, img.entry, missing);
    return (int)hle_call_guest(img.entry, 0, NULL);
}
