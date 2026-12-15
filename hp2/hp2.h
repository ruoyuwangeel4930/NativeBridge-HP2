/*
 * hp2.h - what the parts of the host share.
 *
 * game.c maps the program and runs it; shims.c answers the Windows calls
 * upstream does not; d3d8.c carries Direct3D 8 across from 32-bit guest
 * objects to a 64-bit host. What differs between the phone and a test on the
 * Mac is set through the variables below.
 */
#ifndef HP2_H
#define HP2_H
#include <stdint.h>

/* ---- game.c ---- */
/* Map the program at dir/exe, with dir as the guest's drive C:, bind it and
 * run it to its end. save is where files the game writes go (NULL: dir). */
int hp2_run(const char *dir, const char *exe, const char *save, const char *args);

/* ---- crash.c ---- */
void hp2_crash_reports(void);
void hp2_call_chain(void);                 /* the guest functions now running, to standard error */

/* ---- d3d8.c ---- */
struct IDirect3D8;
struct IDirect3DDevice8;
/* Direct3DCreate8 of the host: DXVK's, or null8.c's. */
extern struct IDirect3D8 *(*hp2_direct3d_create)(uint32_t version);
/* The window its swap chain draws to, as the host's HWND. */
extern void *hp2_window;
/* The display modes the game may choose from, ended by a zero width. */
typedef struct { uint32_t width, height; } hp2_mode;
extern const hp2_mode *hp2_modes;
/* Before the device presents a finished picture, and after: on the game's
 * thread, with the machine lock held. */
extern void (*hp2_before_present)(struct IDirect3DDevice8 *device);
extern void (*hp2_frame_hook)(void);
extern uint32_t hp2_frames;
/* Which rectangle of the window the picture goes to; NULL: all of it. */
extern int (*hp2_present_rect)(int32_t rect[4]);
/* Optional register filter. Returned data is consumed synchronously. */
extern const void *(*hp2_vertex_filter)(unsigned reg, unsigned count, const void *data, float tmp[4]);
void hp2_d3d8_register(void);

/* ---- null8.c ---- */
struct IDirect3D8 *hp2_null_create(uint32_t version);
extern uint32_t hp2_null_draws, hp2_null_vertices;

/* ---- pad.c ---- */
/* The one gamepad the game sees. Axes: left stick x and y, left trigger,
 * right stick x and y, right trigger; 0..65535, a stick at rest is 32767 and
 * a trigger 0. hat: degrees from straight up, or -1. */
enum { HP2_PAD_A, HP2_PAD_B, HP2_PAD_X, HP2_PAD_Y, HP2_PAD_LB, HP2_PAD_RB, HP2_PAD_BACK, HP2_PAD_START, HP2_PAD_LS,
       HP2_PAD_RS, HP2_PAD_BUTTONS };
typedef struct { uint16_t axis[6]; uint32_t buttons; int32_t hat; } hp2_pad;
void hp2_pad_set(const hp2_pad *);          /* NULL: at rest */
void hp2_pad_files(const char *game, const char *save);
void hp2_pad_register(void);

/* ---- shims.c, timers.c ---- */
void hp2_shims_register(void);
void hp2_timers_register(void);
#endif
