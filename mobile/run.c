/* Runtime for the specific, locally translated full PC image. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <limits.h>
#include <errno.h>
#include <sys/stat.h>
#include "win32hle.h"
#include "pe_loader.h"
#include "hp2.h"
#include "renderdiag/vehicle.h"
int nb_wide_layout(const char *,const char *,uint32_t,uint32_t);
extern const win32hle_shim win32hle_advapi32[];
void nb_extra_register(void);
static void register_window_input(void);
#ifdef __ANDROID__
#include <android/log.h>
#include "data/audio_overlay.h"
#include "phone/input.h"
void nb_wide_size(hp2_mode *);
void nb_screen(int,int);
void __real_hle_set_screen_size(int,int);
void __wrap_hle_set_screen_size(int w, int h) {
    __real_hle_set_screen_size(w,h);
    nb_screen(w,h);
}
#define NOTE(...) __android_log_print(ANDROID_LOG_INFO,"NativeBridge",__VA_ARGS__)
#else
#define NOTE(...) fprintf(stderr, __VA_ARGS__)
#endif

int nb_run(const char *base, const char *save) {
    static const win32hle_shim *const modules[] = {
        win32hle_kernel32,win32hle_kernel32_ext,win32hle_kernel32_crt,win32hle_module,
        win32hle_gdi32,win32hle_user32,win32hle_winmm,win32hle_wsock32,
        win32hle_advapi32,win32hle_dsound,win32hle_dinput
    };
    char root[PATH_MAX], writes[PATH_MAX], path[PATH_MAX], guest[512];
    struct stat st;
    if (!base || !save || !realpath(base,root) || !realpath(save,writes) ||
        !strcmp(root,writes) || !strcmp(root,"/") || !strcmp(writes,"/") ||
        snprintf(path,sizeof path,"%s/NFSHP2.exe",root)>=(int)sizeof path ||
        lstat(path,&st) || !S_ISREG(st.st_mode) || st.st_size!=2940928 || chdir(root)) return 10;
    hle_mem_init();
    hle_set_drive('C',root);
    /* The drive layer keeps directories in the base tree and actual
       player files in the private overlay. Win32 SetCurrentDirectory
       needs the directory itself to exist on first launch. */
    static const char *const paths[]={"Documents","Documents/EA Games",
        "Documents/EA Games/Need For Speed Hot Pursuit 2"};
    for (unsigned i=0;i<sizeof paths/sizeof *paths;i++) {
        if ((mkdir(paths[i],0700) && errno!=EEXIST) ||
            lstat(paths[i],&st) || !S_ISDIR(st.st_mode)) return 14;
    }
    static hp2_mode modes[11]={{1600,720},{640,480},{800,600},{1024,768},{0,0}};
#ifdef __ANDROID__
    if (nb_cleanup_marker(writes)) NOTE("Unexpected music placeholder path, left intact (%d)",errno);
    nb_wide_size(modes);
#endif
    hp2_modes=modes;
    NOTE("Rendering %ux%u, full viewport with horizontal FOV correction\n",modes[0].width,modes[0].height);
    if (nb_wide_layout(root,writes,modes[0].width,modes[0].height)) return 15;
    hle_set_overlay(root,writes);
    hp2_pad_files(root,writes);
    hp2_timers_register();
    hp2_pad_register();
    for (size_t i=0; i<sizeof modules/sizeof *modules; i++) win32hle_register(modules[i]);
    hp2_shims_register();
    hp2_vertex_filter=vehicle_constants;
    hp2_d3d8_register();
    nb_extra_register();
    register_window_input();
    pe_image img;
    if (recomp_pe_map(path,&img)) return 11;
    if (img.base!=0x400000 || img.entry!=0x5c35b1 || !recomp_lookup(img.entry)) return 12;
    hle_guest_path(path,guest,sizeof guest);
    hle_module_add(guest,img.base,img.resource_rva,img.resource_size,1);
    hle_module_add("C:\\WINDOWS\\SYSTEM32\\D3D8.DLL",0x7e800000u,0,0,0);
    const char *key="Software\\EA Games\\Need For Speed Hot Pursuit 2";
    hle_reg_set_string(0x80000002u,key,"Install Dir","C:\\");
    hle_reg_set_string(0x80000002u,key,"Installed From","C:\\");
#ifdef __ANDROID__
    hle_set_command_line("\"C:\\NFSHP2.exe\" +nomovie");
#else
    hle_set_command_line("\"C:\\NFSHP2.exe\" +nomovie +nomusic");
#endif
    int missing=recomp_pe_bind(&img,hle_resolve);
    NOTE("[runtime] entry %08X, %u functions/aliases, %d missing imports\n",
         img.entry,recomp_dispatch_count,missing);
    if (missing) return 13;
    return (int)hle_call_guest(img.entry,0,NULL);
}

/* Window-local input compatibility. No desktop keyboard grab, hook or host DLL.
   Both the handle setter and the four outputs follow the guest cdecl ABI. */
static void pad_event(void) { RET(0,3); }
static void pad_handle(void) { RETV(0); }
static void pad_values(void) {
    for (unsigned i=0;i<4;i++) {
        uint32_t p=A32(i);
        if(p && p>=g_esp && p-g_esp<1024) MEM32(p)=0;
    }
    RETV(0);
}
static void register_window_input(void) {
    static const win32hle_shim items[]={
        {"_LowLevelKeyboardProc@12",pad_event},{"SetHookHandle",pad_handle},{"GetValues",pad_values},{NULL,NULL}
    };
    win32hle_register(items);
}
