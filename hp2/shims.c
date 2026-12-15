/*
 * shims.c - the Windows calls the game imports that upstream's win32hle does
 * not answer. The wide-character ones stay out: what this program would do
 * with them is not known until it calls one, and upstream's permissive bind
 * names any import that is missing when it is first called.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "win32hle.h"
#include "hp2.h"

#define FIXED(name, value, argc) static void name(void) { RET(value, argc); }
FIXED(r0_0, 0, 0) FIXED(r0_1, 0, 1) FIXED(r0_2, 0, 2) FIXED(r0_3, 0, 3) FIXED(r0_4, 0, 4)
FIXED(r1_1, 1, 1) FIXED(r1_2, 1, 2) FIXED(r1_4, 1, 4)

/* (hwnd, path, csidl, create): every special folder is one of the game's own */
static void s_SHGetSpecialFolderPathA(void) {
    const char *dir = "C:\\Documents";
    strcpy(ASTR(1), dir);
    char host[1024];
    hle_host_path_for_write("C:\\Documents\\x", host, sizeof host, 0);      /* makes the directory */
    RET(1, 4);
}

/* kernel32 */
static void s_DebugBreak(void) { hle_fatal("the game called DebugBreak"); RETV(0); }

static void print_wide(uint32_t va) {
    for (; va && MEM16(va); va += 2) fputc(MEM16(va) < 128 ? MEM16(va) : '?', stderr);
}
static void s_OutputDebugStringW(void) {
    if (win32hle_trace) fputs("[debug] ", stderr), print_wide(A32(0)), fputc('\n', stderr);
    RETV(1);
}

/* user32 */
static void s_MessageBoxW(void) {                               /* (hwnd, text, title, type) */
    fputs("[MessageBox] ", stderr), print_wide(A32(2)), fputs(": ", stderr), print_wide(A32(1)), fputc('\n', stderr);
    hp2_call_chain();
    uint32_t b = A32(3) & 0xF;
    RET(b == 4 || b == 3 ? 6u : b == 5 ? 4u : 1u, 4);           /* IDYES, IDRETRY, IDOK */
}
/* (hwnd, index, value): the game has one window class; its cursor and brush
 * only have to read back. Indexes are -34..-8 and small positive offsets. */
static uint32_t g_class_long[64];
static void s_SetClassLongA(void) {
    uint32_t *at = &g_class_long[A32(1) & 63], was = *at;
    *at = A32(2);
    RET(was, 3);
}
static void s_GetClassLongA(void) { RET(g_class_long[A32(1) & 63], 2); }
static void s_GetDoubleClickTime(void) { RET(500, 0); }
static void s_GetCaretBlinkTime(void)  { RET(530, 0); }
static void s_GetKeyboardLayout(void)  { RET(0x04090409, 1); }
static void s_SystemParametersInfoA(void) {                     /* (action, param, out, winini) */
    RET(1, 4);
}
static void s_SendNotifyMessageA(void) {                        /* (hwnd, msg, wparam, lparam) */
    hle_send(A32(0), A32(1), A32(2), A32(3));
    RET(1, 4);
}

/* GDI: the program asks about the display and draws nothing with it, so one
 * device context stands for all, and upstream's gdidc.c (DCs, fonts and text on
 * SDL2_ttf) is not linked. The three hle_gdi_* are what upstream's user32.c and
 * gdi32.c call there. */
#define THE_DC 0x00DC0001u
uint32_t hle_gdi_window_dc(void) { return THE_DC; }
void hle_gdi_release_dc(uint32_t hdc) { (void)hdc; }
uint32_t hle_gdi_make_dib(int w, int h, int bpp, uint8_t *bits, int topdown, const uint32_t *ctab, int ncolors, int is555) {
    (void)w, (void)h, (void)bpp, (void)bits, (void)topdown, (void)ctab, (void)ncolors, (void)is555;
    hle_fatal("the game makes a DIB: link gdidc.c");
    return 0;
}
static void s_GetWindowDC(void) { RET(THE_DC, 1); }
static void s_GetStockObject(void) { RET(0x00570000u + A32(0), 1); }
static void s_GetDeviceCaps(void) {                             /* (hdc, index) */
    uint32_t v = 0;
    switch (A32(1)) {
    case 8:  v = hp2_modes[0].width; break;                     /* HORZRES */
    case 10: v = hp2_modes[0].height; break;                    /* VERTRES */
    case 12: v = 32; break;                                     /* BITSPIXEL */
    case 14: v = 1; break;                                      /* PLANES */
    case 24: v = 0xFFFFFFFFu; break;                            /* NUMCOLORS: more than 256 */
    case 88: case 90: v = 96; break;                            /* LOGPIXELSX, Y */
    case 116: v = 60; break;                                    /* VREFRESH */
    }
    RET(v, 2);
}

/* gdi32: one linear ramp, kept so that it reads back */
static uint16_t g_ramp[3][256];
static int g_ramp_set;
static void s_GetDeviceGammaRamp(void) {                        /* (hdc, ramp) */
    if (!g_ramp_set)
        for (int c = 0; c < 3; c++)
            for (int i = 0; i < 256; i++) g_ramp[c][i] = (uint16_t)(i * 257);
    g_ramp_set = 1;
    memcpy(APTR(1), g_ramp, sizeof g_ramp);
    RET(1, 2);
}
static void s_SetDeviceGammaRamp(void) {
    memcpy(g_ramp, APTR(1), sizeof g_ramp);
    g_ramp_set = 1;
    RET(1, 2);
}

/* dsound.dll #6, DirectSoundCaptureCreate: no microphone */
static void s_DirectSoundCaptureCreate(void) {                  /* (guid, &out, outer) */
    if (A32(1)) MEM32(A32(1)) = 0;
    RET(0x88780078u, 3);                                        /* DSERR_NODRIVER */
}

static const win32hle_shim shims[] = {
    { "SHGetSpecialFolderPathA", s_SHGetSpecialFolderPathA },
    { "IsDebuggerPresent", r0_0 }, { "DebugBreak", s_DebugBreak }, { "OutputDebugStringW", s_OutputDebugStringW },
    { "ImmGetProperty", r0_2 }, { "ImmCreateContext", r0_0 }, { "ImmGetOpenStatus", r0_1 },
    { "ImmGetCompositionStringW", r0_4 }, { "ImmSimulateHotKey", r0_2 }, { "ImmGetConversionStatus", r0_3 },
    { "ImmGetCandidateListW", r0_4 },
    { "MessageBoxW", s_MessageBoxW }, { "ChangeDisplaySettingsA", r0_2 }, { "IsIconic", r0_1 }, { "UnregisterClassA", r1_2 },
    { "SetClassLongA", s_SetClassLongA }, { "GetClassLongA", s_GetClassLongA },
    { "SystemParametersInfoA", s_SystemParametersInfoA }, { "SendNotifyMessageA", s_SendNotifyMessageA },
    { "keybd_event", r0_4 }, { "GetDoubleClickTime", s_GetDoubleClickTime },
    { "GetCaretBlinkTime", s_GetCaretBlinkTime }, { "GetKeyboardLayout", s_GetKeyboardLayout },
    { "GetWindowDC", s_GetWindowDC }, { "ReleaseDC", r1_2 }, { "GetStockObject", s_GetStockObject },
    { "DeleteObject", r1_1 }, { "GetDeviceCaps", s_GetDeviceCaps },
    { "GetDeviceGammaRamp", s_GetDeviceGammaRamp }, { "SetDeviceGammaRamp", s_SetDeviceGammaRamp },
    { "dsound.dll#6", s_DirectSoundCaptureCreate },
    { 0, 0 } };

void hp2_shims_register(void) { win32hle_register(shims); }
