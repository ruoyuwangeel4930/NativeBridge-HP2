/*
 * pad.c - the gamepad the game finds through DirectInput.
 *
 * Upstream's DirectInput has a mouse and a keyboard. This adds one joystick
 * which is always there, whatever is plugged in, because the game looks for
 * devices only once, at its start. A real gamepad and the touch controls both
 * arrive through hp2_pad_set.
 *
 * The game knows pads by name: Controllers/definitions.ini says what the
 * buttons and axes of each are called on its settings screen, defaults.ini
 * what they do until the player changes it. Ours is added to copies of both
 * in the save folder, which the game reads before its own.
 */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "win32hle.h"
#include "hp2.h"

#define NAME "Gamepad"
#define DI_OK 0u
#define DIERR_INVALIDPARAM   0x80070057u
#define DIERR_OBJECTNOTFOUND 0x80070002u
#define DIERR_UNSUPPORTED    0x80004001u
#define TYPE 0x0404u                                            /* DIDEVTYPE_JOYSTICK, DIDEVTYPEJOYSTICK_GAMEPAD */

static const uint32_t g_guid[4] = { 0x4E427269u, 0x11D36467u, 0x32504889u, 0x00444150u };
static const hp2_pad g_rest = { { 32767, 32767, 0, 32767, 32767, 0 }, 0, -1 };
static hp2_pad g_pad = { { 32767, 32767, 0, 32767, 32767, 0 }, 0, -1 };
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

void hp2_pad_set(const hp2_pad *p) {
    pthread_mutex_lock(&g_lock);
    g_pad = p ? *p : g_rest;
    pthread_mutex_unlock(&g_lock);
}

/* ---- what the game's own files have to say about it ---- */
static const char definition[] =
    "name = " NAME "\r\n"
    "button0 = kTxtXboxAbutton\r\n"
    "button1 = kTxtXboxBbutton\r\n"
    "button2 = kTxtXboxXbutton\r\n"
    "button3 = kTxtXboxYbutton\r\n"
    "button4 = kTxtNGCLButton\r\n"
    "button5 = kTxtNGCRButton\r\n"
    "button6 = kTxtXboxBACKbutton\r\n"
    "button7 = kTxtXboxSTARTbutton\r\n"
    "button8 = kTxtXboxLeftthumbstickbutton\r\n"
    "button9 = kTxtXboxRightthumbstickbutton\r\n"
    "\r\n"
    /* axis of the device, direction, value at rest, value at the end, label */
    "axis0 = 0,left,127,0,kTxtLeftJoystickLeft\r\n"
    "axis1 = 0,right,127,255,kTxtLeftJoystickRight\r\n"
    "axis2 = 1,up,127,0,kTxtLeftJoystickUp\r\n"
    "axis3 = 1,down,127,255,kTxtLeftJoystickDown\r\n"
    "axis4 = 3,left,127,0,kTxtRightJoystickLeft\r\n"
    "axis5 = 3,right,127,255,kTxtRightJoystickRight\r\n"
    "axis6 = 4,up,127,0,kTxtRightJoystickUp\r\n"
    "axis7 = 4,down,127,255,kTxtRightJoystickDown\r\n"
    "axis8 = 2,right,0,255,kTxtXboxLefttrigger\r\n"
    "axis9 = 5,right,0,255,kTxtXboxRighttrigger\r\n"
    "\r\n"
    "pov0 = 0,left,kTxtPOVLeft\r\n"
    "pov1 = 0,right,kTxtPOVRight\r\n"
    "pov2 = 0,up,kTxtPOVUp\r\n"
    "pov3 = 0,down,kTxtPOVDown\r\n";
static const char defaults[] =
    "name = " NAME "\r\n"
    "InputRight = axis 1\r\n"
    "InputLeft = axis 0\r\n"
    "InputGas = axis 9\r\n"
    "InputBrake = axis 8\r\n"
    "InputShiftUp = button 5\r\n"
    "InputShiftDown = button 4\r\n"
    "InputHandBrake = button 2\r\n"
    "InputLookBehind = button 0\r\n"
    "InputReset = button 6\r\n"
    "InputHorn = button 1\r\n"
    "InputCycleCamera = button 3\r\n"
    "InputCallBackUp = pov 0\r\n"
    "InputCallRoadBlock = pov 1\r\n"
    "InputCallCopter = pov 3\r\n"
    "InputLookLeft = axis 4\r\n"
    "InputLookRight = axis 5\r\n"
    "InputGear_Reverse = key SC_MINUS\r\n"
    "InputGear_Neutral = key SC_O\r\n"
    "InputGear_1 = key SC_1\r\n"
    "InputGear_2 = key SC_2\r\n"
    "InputGear_3 = key SC_3\r\n"
    "InputGear_4 = key SC_4\r\n"
    "InputGear_5 = key SC_5\r\n"
    "InputGear_6 = key SC_6\r\n";

/* Copy the game's file to the save folder with one more joystick at its end.
 * The game reads "joystick 0", "joystick 1", ... until a number is missing. */
static void add_section(const char *game, const char *save, const char *file, const char *section) {
    char from[1200], to[1200];
    snprintf(from, sizeof from, "%s/Controllers/%s", game, file);
    snprintf(to, sizeof to, "%s/Controllers", save);
    mkdir(to, 0755);
    snprintf(to, sizeof to, "%s/Controllers/%s", save, file);
    FILE *f = fopen(from, "rb");
    if (!f) { perror(from); return; }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    rewind(f);
    char *text = (char *)calloc(1, (size_t)n + 1);
    if (!text || fread(text, 1, (size_t)n, f) != (size_t)n) { fprintf(stderr, "[pad] cannot read %s\n", from); fclose(f), free(text); return; }
    fclose(f);
    int last = -1, number;
    for (const char *p = text; (p = strstr(p, "[joystick ")); p++)
        if (sscanf(p, "[joystick %d]", &number) == 1 && number > last) last = number;
    if ((f = fopen(to, "wb"))) {
        fwrite(text, 1, (size_t)n, f);
        fprintf(f, "\r\n[joystick %d]\r\n%s", last + 1, section);
        fclose(f);
    } else {
        perror(to);
    }
    free(text);
}
void hp2_pad_files(const char *game, const char *save) {
    add_section(game, save, "definitions.ini", definition);
    add_section(game, save, "defaults.ini", defaults);
}

/* ---- IDirectInputDevice2A ---- */
static void put_instance(uint32_t p) {                          /* DIDEVICEINSTANCEA; its size is set */
    uint32_t size = MEM32(p);
    memset(hle_ptr(p + 4), 0, size - 4);
    memcpy(hle_ptr(p + 4), g_guid, 16), memcpy(hle_ptr(p + 20), g_guid, 16);
    MEM32(p + 36) = TYPE;
    strcpy((char *)hle_ptr(p + 40), NAME), strcpy((char *)hle_ptr(p + 300), NAME);
}
static void dv_GetCapabilities(void) {                          /* (this, DIDEVCAPS *) */
    uint32_t c = A32(1), size = MEM32(c);
    memset(hle_ptr(c + 4), 0, size - 4);
    MEM32(c + 4) = 1;                                           /* DIDC_ATTACHED */
    MEM32(c + 8) = TYPE;
    MEM32(c + 12) = 6, MEM32(c + 16) = HP2_PAD_BUTTONS, MEM32(c + 20) = 1;       /* axes, buttons, hats */
    RET(DI_OK, 2);
}
static void dv_GetProperty(void) {                              /* (this, property, DIPROPDWORD *) */
    if (A32(1) != 2) RET(DIERR_UNSUPPORTED, 3);
    MEM32(A32(2) + 16) = 0;                                     /* DIPROP_AXISMODE: absolute */
    RET(DI_OK, 3);
}
static void dv_GetDeviceState(void) {                           /* (this, size, DIJOYSTATE *) */
    uint32_t size = A32(1), p = A32(2);
    if (!p || size < 80) RET(DIERR_INVALIDPARAM, 3);
    pthread_mutex_lock(&g_lock);
    hp2_pad s = g_pad;
    pthread_mutex_unlock(&g_lock);
    memset(hle_ptr(p), 0, size);
    for (uint32_t i = 0; i < 6; i++) MEM32(p + i * 4) = s.axis[i];
    MEM32(p + 32) = s.hat < 0 ? 0xFFFFFFFFu : (uint32_t)s.hat * 100;
    for (uint32_t i = 1; i < 4; i++) MEM32(p + 32 + i * 4) = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < 32; i++) MEM8(p + 48 + i) = s.buttons >> i & 1 ? 0x80 : 0;
    RET(DI_OK, 3);
}
/* (this, DIDEVICEOBJECTINSTANCEA *, offset, how): the game asks which offsets
 * of DIJOYSTATE there is something behind */
static void dv_GetObjectInfo(void) {
    uint32_t p = A32(1), at = A32(2), type;
    if (at < 24 && at % 4 == 0) type = 2;                       /* DIDFT_ABSAXIS */
    else if (at == 32) type = 0x10;                             /* DIDFT_POV */
    else if (at >= 48 && at < 48 + HP2_PAD_BUTTONS) type = 4;   /* DIDFT_PSHBUTTON */
    else RET(DIERR_OBJECTNOTFOUND, 4);
    uint32_t size = MEM32(p);
    memset(hle_ptr(p + 4), 0, size - 4);
    MEM32(p + 20) = at, MEM32(p + 24) = type;
    RET(DI_OK, 4);
}
static void dv_GetDeviceInfo(void) { put_instance(A32(1)); RET(DI_OK, 2); }
static void dv_ok1(void) { RET(DI_OK, 1); }
static void dv_ok2(void) { RET(DI_OK, 2); }
static void dv_ok3(void) { RET(DI_OK, 3); }
static void dv_ok4(void) { RET(DI_OK, 4); }
static void dv_no2(void) { RET(DIERR_UNSUPPORTED, 2); }
static void dv_no3(void) { RET(DIERR_UNSUPPORTED, 3); }
static void dv_no5(void) { RET(DIERR_UNSUPPORTED, 5); }

static const win32hle_shim device[] = {
    { "Pad::QueryInterface", hle_com_QueryInterface }, { "Pad::AddRef", hle_com_AddRef },
    { "Pad::Release", hle_com_Release }, { "Pad::GetCapabilities", dv_GetCapabilities },
    { "Pad::EnumObjects", dv_ok4 }, { "Pad::GetProperty", dv_GetProperty }, { "Pad::SetProperty", dv_ok3 },
    { "Pad::Acquire", dv_ok1 }, { "Pad::Unacquire", dv_ok1 }, { "Pad::GetDeviceState", dv_GetDeviceState },
    { "Pad::GetDeviceData", dv_no5 }, { "Pad::SetDataFormat", dv_ok2 }, { "Pad::SetEventNotification", dv_ok2 },
    { "Pad::SetCooperativeLevel", dv_ok3 }, { "Pad::GetObjectInfo", dv_GetObjectInfo },
    { "Pad::GetDeviceInfo", dv_GetDeviceInfo }, { "Pad::RunControlPanel", dv_ok3 }, { "Pad::Initialize", dv_ok4 },
    /* IDirectInputDevice2A: force feedback (none), Poll, SendDeviceData */
    { "Pad::CreateEffect", dv_no5 }, { "Pad::EnumEffects", dv_ok4 }, { "Pad::GetEffectInfo", dv_no3 },
    { "Pad::GetForceFeedbackState", dv_no2 }, { "Pad::SendForceFeedbackCommand", dv_no2 },
    { "Pad::EnumCreatedEffectObjects", dv_ok4 }, { "Pad::Escape", dv_no2 }, { "Pad::Poll", dv_ok1 },
    { "Pad::SendDeviceData", dv_no5 }, { NULL, NULL } };

/* ---- IDirectInputA: upstream's, with two methods of ours in its table ---- */
static uint32_t g_vt_device, g_create, g_enumerate;             /* our device's table; upstream's two methods */

static void di_CreateDevice(void) {                             /* (this, guid, &device, outer) */
    if (!memcmp(APTR(1), g_guid, 16)) {
        MEM32(A32(2)) = hle_com_new(g_vt_device, 8);
        RET(DI_OK, 4);
    }
    uint32_t args[4] = { A32(0), A32(1), A32(2), A32(3) };
    RET(hle_call_guest(g_create, 4, args), 4);
}
static void di_EnumDevices(void) {                              /* (this, type, callback, context, flags) */
    uint32_t args[5] = { A32(0), A32(1), A32(2), A32(3), A32(4) }, type = A32(1) & 0xFF;
    uint32_t result = type == 4 ? DI_OK : hle_call_guest(g_enumerate, 5, args);
    if (type == 0 || type == 4) {                               /* every device, or joysticks */
        uint32_t mark = hle_scratch_mark(), p = hle_scratch(0x244);
        MEM32(p) = 0x244;
        put_instance(p);
        uint32_t call[2] = { p, args[3] };
        hle_call_guest(args[2], 2, call);
        hle_scratch_release(mark);
    }
    RET(result, 5);
}
static void s_DirectInputCreateA(void) {                        /* (instance, version, &out, outer) */
    static const win32hle_shim ours[] = {
        { "Pad::CreateDevice", di_CreateDevice }, { "Pad::EnumDevices", di_EnumDevices }, { NULL, NULL } };
    uint32_t out = A32(2);
    win32hle_dinput[0].fn();                                    /* upstream's, which pops the arguments */
    uint32_t vt = MEM32(MEM32(out));                            /* one table for every IDirectInputA */
    if (g_vt_device) return;
    uint32_t two = hle_com_vtable(ours);
    g_vt_device = hle_com_vtable(device);
    g_create = MEM32(vt + 12), g_enumerate = MEM32(vt + 16);
    MEM32(vt + 12) = MEM32(two), MEM32(vt + 16) = MEM32(two + 4);
}

static const win32hle_shim shims[] = { { "DirectInputCreateA", s_DirectInputCreateA }, { NULL, NULL } };
void hp2_pad_register(void) {
    if (strcmp(win32hle_dinput[0].name, "DirectInputCreateA")) hle_fatal("upstream's DirectInput table has changed");
    win32hle_register(shims);
}
