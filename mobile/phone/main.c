/* The Java view publishes an atomic button snapshot. SDL's thread owns the
 * window and the hardware controller. Only the game's frame and message-pump
 * callbacks touch the Win32 input state, with the machine lock held. */
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <android/log.h>
#include <jni.h>
#include <pthread.h>
#include <stdatomic.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "win32hle.h"
#include "input.h"
#include "event_loop.h"

extern struct IDirect3D8 *Direct3DCreate8(uint32_t);
extern int nb_extract(const char *base, char *root, size_t length);
extern int nb_run(const char *gameBase, const char *saveBase);
extern void nb_mix_finish(void);
#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "NativeBridge", __VA_ARGS__)

static _Atomic unsigned touch = FILL<<10, touch_pressed, pixels, guest_pixels, render_pixels;
static _Atomic int paused, failed, first_frame;
static _Atomic unsigned menu_down, menu_pressed;
static _Atomic uint64_t cursor;
static _Atomic unsigned click_start;
static _Atomic unsigned action_taps;
static _Atomic unsigned zone_percent;
static _Atomic unsigned selection=FILL, has_controller, phase, hover, arrow;
enum { MENU, DRIVING, BINDING };
static SDL_Window *window;
static SDL_Gamepad *controller;
static SDL_FingerID finger;
static int tracking, focused = 1;
static const char *base;
static char game[2048], saves[2048];
static char startup_notice[512];

JNIEXPORT void JNICALL Java_dev_nativebridge_racer_MainActivity_controls(
        JNIEnv *env, jclass cls, jint buttons, jint steer, jint aspect) {
    (void)env; (void)cls;
    unsigned next = phone_state((unsigned)buttons, steer, (unsigned)aspect);
    atomic_store(&selection,(unsigned)aspect);
    unsigned last = atomic_exchange(&touch,next);
    atomic_fetch_or(&touch_pressed,next & ~last & 255u);
    if (atomic_load(&phase)==DRIVING) atomic_fetch_or(&action_taps,next & ~last & 0x37);
}

/* The GUI and the driving code share a per-profile table. Called only
 * on new bindings and an explicit Reset to Defaults, never on profile load. */
void nb_zone_defaults(volatile uint32_t *table) {
    static const uint32_t values[][4]={
        {0,127,255,26}, {0,127,0,26}, {5,0,255,13}, {2,0,255,13}
    };
    for (unsigned i=0;i<4;i++) {
        unsigned slot=32;
        for (unsigned j=0;j<32;j++) {
            volatile uint32_t *row=table+4*j;
            if (row[0]==values[i][0] && row[1]==values[i][1] && row[2]==values[i][2]) {
                slot=j;
                break;
            }
            if (slot==32 && (row[0]==UINT32_MAX || (!row[0] && !row[1] && !row[2]))) slot=j;
        }
        if (slot<32) for (unsigned j=0;j<4;j++) table[slot*4+j]=values[i][j];
    }
}

/* Report the last four thresholds actually looked up by Dead Zone. */
void nb_zone_read(unsigned axis,unsigned end,unsigned raw) {
    unsigned shift;
    if (axis==0) shift=end ? 0 : 7;
    else if (axis==5) shift=14;
    else if (axis==2) shift=21;
    else return;
    unsigned value=raw<=255 ? (raw*100+127)/255 : 127;
    unsigned old=atomic_load(&zone_percent);
    atomic_store(&zone_percent,(old&~(127u<<shift)) | (value<<shift));
}

unsigned nb_driving_actions(void) {
    unsigned taps=atomic_exchange(&action_taps,0);
    return atomic_load(&phase)==DRIVING && !atomic_load(&has_controller)
        ? (atomic_load(&touch)|taps)&0x337u : 0;

}

JNIEXPORT jlong JNICALL Java_dev_nativebridge_racer_MainActivity_uiState(JNIEnv *env,jclass cls) {
    (void)env; (void)cls;
    return (jlong)(((uint64_t)atomic_load(&arrow)<<32) | (atomic_load(&zone_percent)<<3) |
                   (atomic_load(&phase)<<1) | atomic_load(&has_controller));
}

unsigned nb_current_phase(void) {
    return atomic_load_explicit(&phase,memory_order_relaxed);
}
unsigned nb_input_phase(unsigned next) {
    unsigned prev=atomic_exchange(&phase,next);
    if (prev!=next) {
        atomic_store(&action_taps,0);
        LOG("Input phase %u -> %u",prev,next);
        atomic_store(&arrow,0);
        atomic_store(&hover,0);
        atomic_store(&menu_pressed,0);
        atomic_store(&menu_down,0);
        hp2_pad_set(NULL);
    }
    return prev;
}

void nb_screen(int w, int h) {
    unsigned size = dimensions(w,h);
    if (size && atomic_exchange(&guest_pixels,size)!=size) LOG("Guest screen %dx%d",w,h);
}
static void screen_size(void) {
    int w,h;
    if (SDL_GetWindowSizeInPixels(window,&w,&h) && dimensions(w,h)) {
        atomic_store(&pixels,dimensions(w,h));
        LOG("drawable %dx%d",w,h);
    }
}
_Noreturn void nb_phone_fail(const char *why);
void nb_wide_size(hp2_mode *modes) {
    uint32_t panel=0;
    // SDL may still be publishing portrait dimensions during rotation.
    for (int i=0;i<150 && !panel;i++) {
        panel=render_size(atomic_load(&pixels),FILL);
        if (!panel) SDL_Delay(20);
    }
    if (!panel) nb_phone_fail("Could not read the display size. Reopen the game in landscape mode.");
    uint32_t size=phone_modes(modes,panel,atomic_load(&selection));
    atomic_store(&render_pixels,size);
    LOG("Render %ux%u",modes[0].width,modes[0].height);
}
static int destination(int32_t r[4]) {
    unsigned surface=atomic_load(&pixels), scene=atomic_load(&render_pixels);
    return surface!=scene && viewport(surface,scene,r);
}

static void activity(const char *method, const char *error) {
    JNIEnv *env = SDL_GetAndroidJNIEnv();
    if (!env || (*env)->PushLocalFrame(env,8)<0) return;
    jobject a = SDL_GetAndroidActivity();
    if (a && !(*env)->ExceptionCheck(env)) {
        jclass cls = (*env)->GetObjectClass(env,a);
        jmethodID fn = cls ? (*env)->GetMethodID(env,cls,method,
                                                       error ? "(Ljava/lang/String;)V" : "()V") : NULL;
        if (fn && error) {
            jstring msg = (*env)->NewStringUTF(env,error);
            if (msg) (*env)->CallVoidMethod(env,a,fn,msg);
        } else if (fn) (*env)->CallVoidMethod(env,a,fn);
    }
    if ((*env)->ExceptionCheck(env)) {
        (*env)->ExceptionDescribe(env);
        (*env)->ExceptionClear(env);
    }
    (*env)->PopLocalFrame(env,NULL);
}
void nb_resolution(uint32_t w,uint32_t h,int leaving) {
    LOG("Graphics selection %ux%u leaving=%d",w,h,leaving);
    if (leaving) { activity("graphicsClosed",NULL); return; }
    for (const hp2_mode *m=hp2_modes; m->width; m++) {
        if (w!=m->width || h!=m->height) continue;
        char message[32];
        snprintf(message,sizeof message,"%u",dimensions(w,h)==atomic_load(&render_pixels)
                 ? 0u : dimensions(w,h));
        activity("resolutionChanged",message);
        return;
    }
}
static void fail(const char *why) {
    if (!atomic_exchange(&failed,1)) {
        LOG("Stopped: %s",why);
        hp2_pad_set(NULL);
        activity("reportError",why);
    }
}
_Noreturn void nb_phone_fail(const char *why) {
    fail(why);
    /* The Java error dialog owns termination. Do not return into partial
     * guest state or unload native libraries while another thread uses them. */
    for (;;) sleep(60);
}
void hp2_call_chain(void) {
    LOG("guest=%08X import=%s frames=%u",g_cur_func,g_cur_import ? g_cur_import : "?",hp2_frames);
    /* The host's MessageBoxW shim calls this with its stdcall arguments
     * still in place. A fatal startup dialog may be followed by ExitProcess(0).
     * Copy the message now but let the application decide whether to exit. */
    if (hp2_frames < 3 && g_cur_import && !strcmp(g_cur_import,"MessageBoxW") && A32(1)) {
        const uint16_t *body=APTR(1);
        size_t i=0;
        for (; i+1<sizeof startup_notice && body[i]; i++)
            startup_notice[i]=body[i]<128 ? (char)body[i] : '?';
        startup_notice[i]=0;
    }
}
_Noreturn void nb_translation_stop(uint32_t va) {
    char msg[240];
    LOG("translation stopped at %08X (guest=%08X, frames=%u)",va,g_cur_func,hp2_frames);
    snprintf(msg,sizeof msg,"Untranslated instruction 0x%08X\nFunction 0x%08X, %u frames submitted.",va,g_cur_func,hp2_frames);
    nb_phone_fail(msg);
}
static void exit_hook(int code) {
    if (hp2_frames < 3 && (startup_notice[0] || !hp2_frames)) {
        char detail[768];
        snprintf(detail,sizeof detail,"Startup failed with exit code %d.\n%s\nFunction 0x%08X, %u frames submitted.",
                 code,startup_notice[0] ? startup_notice : "The game exited before submitting its first frame.",g_cur_func,hp2_frames);
        nb_phone_fail(detail);
    }
    if (code) {
        char msg[200];
        snprintf(msg,sizeof msg,"The game exited with code %d.\nFunction 0x%08X, %u frames submitted.",code,g_cur_func,hp2_frames);
        nb_phone_fail(msg);
    }
    LOG("Normal guest exit");
    nb_mix_finish();
    /* Give Android the window before the guest's _exit tears down the
     * Vulkan producer. SDL's quit event ends the process on destruction.
     * Only this retiring worker waits, never the Java or SDL thread. */
    activity("gameFinished",NULL);
    SDL_Delay(900);
}
static struct IDirect3D8 *open_d3d(uint32_t version) {
    struct IDirect3D8 *d3d=Direct3DCreate8(version);
    if (!d3d) nb_phone_fail("DXVK could not create a Direct3D 8 device. Check Vulkan driver compatibility.");
    return d3d;
}
static void drop_input(void) {
    atomic_fetch_and(&touch,3u<<10);
    atomic_store(&touch_pressed,0);
    atomic_store(&action_taps,0);
    atomic_store(&menu_down,0);
    atomic_store(&menu_pressed,0);
    atomic_store(&cursor,0);
    atomic_store(&click_start,0);
    atomic_store(&arrow,0);
    atomic_store(&hover,0);
    hp2_pad_set(NULL);
}
static bool SDLCALL lifecycle(void *ctx, SDL_Event *event) {
    (void)ctx;
    /* Android can block inside SDL_PumpEvents until resume. Catch the event
     * before that point so rendering cannot keep running behind the activity. */
    if (event->type == SDL_EVENT_WILL_ENTER_BACKGROUND) {
        atomic_store(&paused,1);
        drop_input();
    } else if (event->type == SDL_EVENT_DID_ENTER_FOREGROUND) {
        atomic_store(&paused,0);
    }
    return true;
}
static void wait_foreground(void) {
    if (!atomic_load(&paused) && !atomic_load(&failed)) return;
    hle_block_begin();
    while (atomic_load(&paused) || atomic_load(&failed)) SDL_Delay(24);
    hle_block_end();
}
static void on_present(struct IDirect3DDevice8 *d) { (void)d; wait_foreground(); }

/* A short tap must survive until at least one poll. Windows mouse clicks
 * first position the cursor so a menu can update its highlighted item. */
enum { ENTER=1, ESC=2, LEFT=4, RIGHT=8, UP=16, DOWN=32 };
#include "car_select.h"
static void pump(void) {
    static const uint8_t codes[] = {0x0d,0x1b,0x25,0x27,0x26,0x28};
    static unsigned old;
    static int pressed, mx, my;
    static uint64_t release_at;
    wait_foreground();
    unsigned keys=menu_keys(atomic_load(&menu_down) | atomic_exchange(&menu_pressed,0));
    for (int i=0;i<6;i++) if ((keys^old)&(1u<<i))
        hle_input_key(!!(keys&(1u<<i)),codes[i],0);
    old=keys;
    uint64_t pointer=atomic_load(&cursor);
    uint32_t start=atomic_exchange(&click_start,0);
    uint32_t move=atomic_exchange(&hover,0);
    if (move && !pressed && !start && !pointer) {
        move--;
        hle_input_mouse(0x200,(int)(move>>16),(int)(move&65535));
    }
    if (start || (pointer>>32)) {
        uint32_t pos=start ? start-1u : (uint32_t)pointer;
        int x=(int)(pos>>16),y=(int)(pos&65535u);
        if (!pressed || x!=mx || y!=my) hle_input_mouse(0x200,x,y);
        mx=x; my=y;
        if (!pressed) {
            hle_input_mouse(0x201,mx,my);
            release_at=SDL_GetTicks()+60;
            pressed=1;
        }
    }
    if (pressed && !(pointer>>32) && SDL_GetTicks()>=release_at) {
        hle_input_mouse(0x202,mx,my);
        pressed=0;
    }
}
void nb_trace_open(const char*);
void nb_trace_frame(void);
static void frame(void) {
    nb_trace_frame();
    if (!atomic_exchange(&first_frame,1)) {
        LOG("First Present returned");
        activity("gameReady",NULL);
    }
    pump();
}

static void menu_touch(const SDL_TouchFingerEvent *e) {
    atomic_store(&arrow,0);
    atomic_store(&hover,0);
    int x,y;
    if (e->type == SDL_EVENT_FINGER_DOWN) {
        if (tracking || !guest_point(atomic_load(&pixels),atomic_load(&guest_pixels),
                atomic_load(&render_pixels),e->x,e->y,0,&x,&y)) return;
        finger=e->fingerID; tracking=1;
        unsigned pos=((unsigned)x<<16)|(unsigned)y;
        atomic_store(&click_start,pos+1);
        atomic_store(&cursor,(UINT64_C(1)<<32)|pos);
    } else if (tracking && finger==e->fingerID) {
        if (e->type==SDL_EVENT_FINGER_MOTION) {
            if (guest_point(atomic_load(&pixels),atomic_load(&guest_pixels),
                    atomic_load(&render_pixels),e->x,e->y,1,&x,&y))
                atomic_store(&cursor,(UINT64_C(1)<<32)|((unsigned)x<<16)|(unsigned)y);
        } else {
            tracking=0;
            atomic_store(&cursor,0);
            if (e->type==SDL_EVENT_FINGER_CANCELED) atomic_store(&click_start,0);
        }
    }
}
static void select_controller(void) {
    if (controller && SDL_GamepadConnected(controller)) { atomic_store(&has_controller,1); return; }
    if (controller) { SDL_CloseGamepad(controller); controller=NULL; }
    int count=0;
    SDL_JoystickID *ids=SDL_GetGamepads(&count);
    for (int i=0;ids && i<count && !controller;i++) controller=SDL_OpenGamepad(ids[i]);
    SDL_free(ids);
    LOG("controller %s",controller ? "connected" : "absent");
    atomic_store(&has_controller,controller!=NULL);
    atomic_store(&arrow,0);
    atomic_store(&hover,0);
}
static unsigned keyboard;
static unsigned menu_key(SDL_Scancode k) {
    switch (k) {
        case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: return ENTER;
        case SDL_SCANCODE_ESCAPE: case SDL_SCANCODE_AC_BACK: return ESC;
        case SDL_SCANCODE_UP: return UP;
        case SDL_SCANCODE_DOWN: return DOWN;
        case SDL_SCANCODE_LEFT: return LEFT;
        case SDL_SCANCODE_RIGHT: return RIGHT;
        default: return 0;
    }
}
/* Right stick is an absolute Windows cursor after integrating its velocity.
 * Give taps and focus navigation priority. Coordinates outside the game
 * (e.g. the side bars of 800x600) never receive a click. */
static int menu_pointer(const hp2_pad *p,unsigned nav,int click) {
    static float x,y;
    static uint64_t last;
    uint64_t now=SDL_GetTicks(), dt=now-last;
    last=now;
    if (dt>32) dt=16;
    int dx=(int)p->axis[3]-32767,dy=(int)p->axis[4]-32767;
    if (abs(dx)<4800) dx=0;
    if (abs(dy)<4800) dy=0;
    unsigned surface=atomic_load(&pixels),scene=atomic_load(&render_pixels);
    int32_t r[4];
    if (tracking || nav || !viewport(surface,scene,r)) {
        atomic_store(&arrow,0);
        atomic_store(&hover,0);
        return 0;
    }
    if (!atomic_load(&arrow)) {
        if (!dx && !dy) return 0;
        x=(r[0]+r[2])/2.f; y=(r[1]+r[3])/2.f;
    } else if (!dx && !dy && !click) return 1;
    float scale=(float)(r[3]-r[1])*(float)dt/(32768.f*850.f);
    x+=dx*scale; y+=dy*scale;
    if (x<r[0]) x=r[0];
    if (y<r[1]) y=r[1];
    if (x>=r[2]) x=r[2]-1;
    if (y>=r[3]) y=r[3]-1;
    int gx,gy;
    if (!guest_point(surface,atomic_load(&guest_pixels),scene,
                     x/(surface>>16),y/(surface&65535u),1,&gx,&gy)) return 0;
    unsigned pos=((unsigned)gx<<16)|(unsigned)gy;
    atomic_store(&arrow,(((unsigned)x<<16)|(unsigned)y)+1);
    atomic_store(&hover,pos+1);
    if (click) atomic_store(&click_start,pos+1);
    return 1;
}
static void poll_input(void) {
    static const SDL_GamepadButton map[HP2_PAD_BUTTONS] = {
        SDL_GAMEPAD_BUTTON_SOUTH,SDL_GAMEPAD_BUTTON_EAST,SDL_GAMEPAD_BUTTON_WEST,SDL_GAMEPAD_BUTTON_NORTH,
        SDL_GAMEPAD_BUTTON_LEFT_SHOULDER,SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER,
        SDL_GAMEPAD_BUTTON_BACK,SDL_GAMEPAD_BUTTON_START,SDL_GAMEPAD_BUTTON_LEFT_STICK,SDL_GAMEPAD_BUTTON_RIGHT_STICK
    };
    if (!focused || atomic_load(&paused) || atomic_load(&failed)) return;
    hp2_pad p=neutral();
    unsigned nav=0,keys=keyboard;
    if (controller && SDL_GamepadConnected(controller)) {
        for (int i=0;i<HP2_PAD_BUTTONS;i++)
            if (SDL_GetGamepadButton(controller,map[i])) p.buttons|=1u<<i;
        p.axis[0]=stick(SDL_GetGamepadAxis(controller,SDL_GAMEPAD_AXIS_LEFTX));
        p.axis[1]=stick(SDL_GetGamepadAxis(controller,SDL_GAMEPAD_AXIS_LEFTY));
        p.axis[2]=trigger(SDL_GetGamepadAxis(controller,SDL_GAMEPAD_AXIS_LEFT_TRIGGER));
        p.axis[3]=stick(SDL_GetGamepadAxis(controller,SDL_GAMEPAD_AXIS_RIGHTX));
        p.axis[4]=stick(SDL_GetGamepadAxis(controller,SDL_GAMEPAD_AXIS_RIGHTY));
        p.axis[5]=trigger(SDL_GetGamepadAxis(controller,SDL_GAMEPAD_AXIS_RIGHT_TRIGGER));
        int x=(int)SDL_GetGamepadButton(controller,SDL_GAMEPAD_BUTTON_DPAD_RIGHT)
             -(int)SDL_GetGamepadButton(controller,SDL_GAMEPAD_BUTTON_DPAD_LEFT);
        int y=(int)SDL_GetGamepadButton(controller,SDL_GAMEPAD_BUTTON_DPAD_DOWN)
             -(int)SDL_GetGamepadButton(controller,SDL_GAMEPAD_BUTTON_DPAD_UP);
        p.hat=hat_angle(x,y);
        nav = (x>0 ? RIGHT : x<0 ? LEFT : 0) | (y>0 ? DOWN : y<0 ? UP : 0);
    }
    unsigned virtual_pad=atomic_load(&touch)|atomic_exchange(&touch_pressed,0);
    if (atomic_load(&has_controller)) virtual_pad=0;
    static unsigned previous, suppress, suppressed_keys, last_buttons;
    static int wait_for_axes;
    unsigned context=atomic_load(&phase);
    if (previous!=context) {
        previous=context;
        suppress=p.buttons;
        suppressed_keys=keys;
        wait_for_axes=context!=DRIVING;
    }
    /* A held to open the binding dialog must never bind itself. */
    suppress&=p.buttons;
    suppressed_keys&=keys;
    p.buttons&=~suppress;
    keys&=~suppressed_keys;
    if (wait_for_axes) {
        wait_for_axes=p.hat>=0 || abs((int)p.axis[0]-32767)>14000 ||
            abs((int)p.axis[1]-32767)>14000 || abs((int)p.axis[3]-32767)>14000 ||
            abs((int)p.axis[4]-32767)>14000 || p.axis[2]>12000 || p.axis[5]>12000;
        if (wait_for_axes) {
            unsigned buttons=p.buttons;
            p=neutral(); p.buttons=buttons; nav=0;
        }
    }
    unsigned buttons=p.buttons;
    if (context==MENU) {
        if (p.axis[0]<16000) nav|=LEFT;
        if (p.axis[0]>49535) nav|=RIGHT;
        if (p.axis[1]<16000) nav|=UP;
        if (p.axis[1]>49535) nav|=DOWN;
        int pointer=menu_pointer(&p,nav|keys,buttons & ~last_buttons & 1u);
        if ((!pointer && (buttons&1u)) || (buttons&(1u<<HP2_PAD_START))) keys|=ENTER;
        if (buttons & (2u|(1u<<HP2_PAD_BACK))) keys|=ESC;
        if (virtual_pad & (1u<<HP2_PAD_START)) keys|=ENTER;
        if (virtual_pad & (1u<<HP2_PAD_BACK)) keys|=ESC;
        keys|=nav;
        p=neutral(); /* no duplicate joystick action alongside the keyboard */
    } else if (context==DRIVING) {
        if ((buttons|virtual_pad)&(1u<<HP2_PAD_START)) keys|=ESC;
    } else if (virtual_pad&(1u<<HP2_PAD_BACK)) {
        keys|=ESC;
    }
    last_buttons=buttons;
    hp2_pad_set(&p);
    unsigned last=atomic_exchange(&menu_down,keys);
    atomic_fetch_or(&menu_pressed,keys & ~last);
}
static void event(const SDL_Event *e) {
    switch (e->type) {
    case SDL_EVENT_QUIT: case SDL_EVENT_TERMINATING:
        /* Closing this single-activity process also stops guest-side threads.
         * SDL_Quit would otherwise race live Direct3D presentation. */
        _exit(0);
    case SDL_EVENT_WINDOW_FOCUS_LOST: case SDL_EVENT_WILL_ENTER_BACKGROUND:
        focused=tracking=0; keyboard=0; drop_input(); break;
    case SDL_EVENT_WINDOW_FOCUS_GAINED: case SDL_EVENT_DID_ENTER_FOREGROUND:
        focused=1; screen_size(); break;
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED: case SDL_EVENT_WINDOW_RESIZED:
        screen_size(); break;
    case SDL_EVENT_GAMEPAD_ADDED: case SDL_EVENT_GAMEPAD_REMOVED:
        select_controller(); break;
    case SDL_EVENT_FINGER_DOWN: case SDL_EVENT_FINGER_UP:
    case SDL_EVENT_FINGER_MOTION: case SDL_EVENT_FINGER_CANCELED:
        if (focused) menu_touch(&e->tfinger);
        break;
    case SDL_EVENT_KEY_DOWN: case SDL_EVENT_KEY_UP:
        if (e->key.down) keyboard|=menu_key(e->key.scancode);
        else keyboard&=~menu_key(e->key.scancode);
        break;
    }
}
static void *play(void *unused) {
    (void)unused;
    int result=nb_extract(base,game,sizeof game);
    if (result) {
        char detail[200];
        snprintf(detail,sizeof detail,"Game data extraction failed (%d). Check free space and the APK.",result);
        nb_phone_fail(detail);
    }
    while (atomic_load(&paused)) SDL_Delay(24);
    LOG("Starting guest");
    int code=nb_run(game,saves);
    exit_hook(code);
    _exit(0);
}
static int start(void) {
    base=SDL_GetAndroidInternalStoragePath();
    if (!base || !*base || snprintf(saves,sizeof saves,"%s/saves",base)>=(int)sizeof saves
          || (mkdir(saves,0700) && errno!=EEXIST)) {
        fail("Could not create a private save directory."); return 0;
    }
    nb_trace_open(base);
    const char *cache=SDL_GetAndroidCachePath();
    if (cache) setenv("DXVK_STATE_CACHE_PATH",cache,1);
    setenv("DXVK_LOG_PATH","none",1);
    setenv("DXVK_WSI_DRIVER","SDL3",1);
    /* D3D8 windowed mode normally requests immediate presentation. Use
     * FIFO so the game and compositor share the display clock. */
    setenv("DXVK_CONFIG","d3d9.cachedDynamicBuffers = True;d3d9.presentInterval = 1",1);
    SDL_SetHint(SDL_HINT_ANDROID_BLOCK_ON_PAUSE,"1");
    SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON,"1");
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS,"0");
    SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS,"0");
    SDL_SetHint(SDL_HINT_ANDROID_LOW_LATENCY_AUDIO,"1");
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER,"aaudio,openslES");
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
        LOG("SDL video %s",SDL_GetError()); fail("Could not initialize SDL video."); return 0;
    }
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) LOG("Audio unavailable %s",SDL_GetError());
    if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) LOG("Controller unavailable %s",SDL_GetError());
    nb_event_init();
    SDL_AddEventWatch(lifecycle,NULL);
    window=SDL_CreateWindow("Hot Pursuit 2",1280,720,SDL_WINDOW_VULKAN | SDL_WINDOW_FULLSCREEN);
    if (!window) {
        LOG("SDL Vulkan window %s",SDL_GetError()); fail("Could not create the Vulkan window."); return 0;
    }
    screen_size();
    select_controller();
    const char *audio=SDL_GetCurrentAudioDriver();
    LOG("Video %s, audio %s",SDL_GetCurrentVideoDriver(),audio ? audio : "unavailable");
    hp2_window=window;
    hp2_direct3d_create=open_d3d;
    hp2_present_rect=destination;
    hp2_before_present=on_present;
    hp2_frame_hook=frame;
    hle_set_pump_hook(pump);
    hle_on_exit=exit_hook;
    pthread_t thread;
    pthread_attr_t attr;
    if (pthread_attr_init(&attr)) { fail("Could not initialize the game thread."); return 0; }
    int rc=pthread_attr_setstacksize(&attr,256u<<20);
    if (!rc) rc=pthread_create(&thread,&attr,play,NULL);
    pthread_attr_destroy(&attr);
    if (rc) { LOG("pthread_create error %d",rc); fail("Could not allocate the game thread stack."); return 0; }
    pthread_detach(thread);
    return 1;
}
int main(int argc,char **argv) {
    (void)argc; (void)argv;
    int running=start();
    for (;;) {
        if (!running && !window) { SDL_Delay(100); continue; }
        SDL_Event batch[NB_EVENT_BATCH];
        int count=nb_events(batch);
        for (int i=0;i<count;i++) event(&batch[i]);
        poll_input();
    }
}
