/* Virtual-controller integration test. The phone's real callbacks come from
 * main.c and are compiled unchanged except for Java and log type aliases. */
#include <assert.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <SDL3/SDL.h>
#include "win32hle.h"
#include "input.h"
#include "event_loop.h"
#define JNIEXPORT
#define JNICALL
#define LOG(...) ((void)0)
typedef void JNIEnv;
typedef void *jclass;
typedef int jint;
typedef int64_t jlong;
#include "callbacks.inc"
#define CONTROLS(mask,steer,aspect) Java_dev_nativebridge_racer_MainActivity_controls(NULL,NULL,mask,steer,aspect)

static void enumerate(void) {
    memcpy(APTR(1),hle_ptr(A32(0)+4),16);
    RET(1,2);
}
/* Minimal guest fixture for Car Select. IDs are deliberately separate from
 * object pointers so a bogus focus assignment cannot look like success. */
static uint32_t widgets[CAR_COUNT];
static void resolve_focus(void) {
    uint32_t id=A32(0);
    assert(g_ecx==MEM32(UI_MANAGER) && id && id<=CAR_COUNT);
    RET(widgets[id-1],1);
}
static void set_focus(void) {
    MEM32(UI_FOCUS)=MEM32(g_ecx+4);
    RETV(0);
}
static unsigned cycles;
static void cycle_transmission(void) {
    assert(g_ecx==widgets[CAR_GEAR] && MEM32(UI_FOCUS)==CAR_GEAR+1);
    cycles++;
    RETV(0);
}
const recomp_dispatch_entry_t recomp_dispatch_table[]={
    {0x404000, enumerate},{UI_SET_FOCUS,set_focus},{UI_CYCLE,cycle_transmission},
    {UI_RESOLVE,resolve_focus}
};
const uint32_t recomp_dispatch_count=sizeof recomp_dispatch_table/sizeof *recomp_dispatch_table;

static void check_car_select(SDL_Joystick *j) {
    const uint32_t page=0x840000;
    assert(hle_vm_reserve(page,65536)==page);
    uint32_t screen=hle_va(hle_alloc(0x500)), list=hle_va(hle_alloc(4*CAR_COUNT));
    MEM32(screen)=CAR_SCREEN_VT;
    MEM32(screen+0xc)=list;
    MEM32(screen+0x10)=CAR_COUNT;
    const unsigned tabs[]={2,3,4,5,8,6,7}, fields[]={0x450,0x444,0x428,0x440};
    for (int i=0;i<CAR_COUNT;i++) {
        uint32_t w=widgets[i]=hle_va(hle_alloc(0x80)), slot=hle_va(hle_alloc(8));
        MEM32(list+4*i)=slot;
        MEM32(slot+4)=w;
        MEM32(w+4)=i+1;
        MEM32(w+0x38)=screen;
        MEM32(w+0x3c)=4;
        MEM32(w+0x44)=tabs[i];
        if (i<=CAR_INFO) MEM32(screen+fields[i])=w;
    }
    MEM32(UI_MANAGER)=screen;
    MEM32(UI_FOCUS)=CAR_MODEL+1;
    atomic_store(&first_frame,1);
    uint32_t saved=g_ecx, sp=g_esp;
    assert(SDL_SetJoystickVirtualButton(j,SDL_GAMEPAD_BUTTON_SOUTH,true));
    for (int i=0;i<10;i++) { SDL_UpdateJoysticks(); poll_input(); pump(); }
    assert(MEM32(UI_FOCUS)==CAR_GEAR+1 && !(hle_input_vk(0x0d)&128));
    assert(SDL_SetJoystickVirtualButton(j,SDL_GAMEPAD_BUTTON_SOUTH,false));
    SDL_UpdateJoysticks(); poll_input(); pump();
#define PRESS(k,expected,at) do { assert(menu_keys(k)==(expected)); \
    assert(menu_keys(k)==(expected)); assert(MEM32(UI_FOCUS)==(at)+1); assert(!menu_keys(0)); } while (0)
    PRESS(DOWN,0,CAR_GEAR);
    assert(cycles==1);
    PRESS(LEFT,0,CAR_GEAR);
    PRESS(UP,0,CAR_GEAR);
    PRESS(RIGHT,0,CAR_GEAR);
    assert(cycles==4);
    PRESS(ENTER,0,CAR_PAINT);
    PRESS(LEFT,UP,CAR_PAINT);
    PRESS(RIGHT,DOWN,CAR_PAINT);
    PRESS(ENTER,0,CAR_INFO);
    PRESS(ENTER,ENTER,CAR_INFO);
    PRESS(DOWN,0,CAR_BACK);
    PRESS(LEFT,0,CAR_EXIT);
    PRESS(UP,0,CAR_INFO);
    PRESS(RIGHT,0,CAR_RACE);
    PRESS(ENTER,ENTER,CAR_RACE);
    PRESS(ESC,0,CAR_PAINT);
    PRESS(ESC,0,CAR_GEAR);
    PRESS(ESC,0,CAR_MODEL);
    PRESS(UP,LEFT,CAR_MODEL);
    PRESS(ESC,ENTER,CAR_BACK);
    MEM32(UI_FOCUS)=CAR_MODEL+1;
    MEM32(widgets[CAR_GEAR]+0x3c)|=1;
    MEM32(widgets[CAR_PAINT]+0x3c)|=2;
    MEM32(widgets[CAR_INFO]+0x3c)|=0x1000;
    PRESS(ENTER,0,CAR_RACE);
    PRESS(ESC,0,CAR_MODEL);
    MEM32(screen)=0;
    PRESS(ENTER,ENTER,CAR_MODEL);
    assert(menu_keys(UP|RIGHT)==(UP|RIGHT) && menu_keys(UP)==UP && !menu_keys(0));
    assert(cycles==4 && g_ecx==saved && g_esp==sp);
#undef PRESS
    atomic_store(&first_frame,0);
    hle_vm_release(page,65536);
    puts("Car Select: focus order, held A, axis routing, actions, disabled items and other screens passed");
}
static uint32_t method(uint32_t object, int i) {
    uint32_t address=MEM32(MEM32(object)+4*i);
    assert(hle_name(address));
    return address;
}

static void check_event_loop(void) {
    nb_event_init();
    assert(!SDL_EventEnabled(SDL_EVENT_POLL_SENTINEL));
    SDL_Event batch[NB_EVENT_BATCH];
    SDL_FlushEvents(SDL_EVENT_FIRST,SDL_EVENT_LAST);
    Uint32 type=SDL_RegisterEvents(1);
    assert(type);
    enum { TOTAL=2*NB_EVENT_BATCH+3 };
    for (int i=0;i<TOTAL;i++) {
        SDL_Event e={.type=type};
        e.user.code=i;
        assert(SDL_PushEvent(&e));
    }
    for (int i=0;i<TOTAL;) {
        int n=nb_events(batch);
        assert(n==(TOTAL-i>NB_EVENT_BATCH ? NB_EVENT_BATCH : TOTAL-i));
        for (int j=0;j<n;j++,i++)
            assert(batch[j].type==type && batch[j].user.code==i);
    }
    Uint64 start=SDL_GetTicksNS();
    assert(!nb_events(batch));
    assert(SDL_GetTicksNS()-start >= 7*SDL_NS_PER_MS);
    puts("Event loop passed sentinel disable, bounded FIFO drain and idle timeout");
}

int main(void) {
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI,"0");
    assert(SDL_Init(SDL_INIT_GAMEPAD|SDL_INIT_EVENTS));
    check_event_loop();
    SDL_VirtualJoystickDesc v;
    SDL_INIT_INTERFACE(&v);
    v.type=SDL_JOYSTICK_TYPE_GAMEPAD;
    v.naxes=SDL_GAMEPAD_AXIS_COUNT;
    v.nbuttons=SDL_GAMEPAD_BUTTON_COUNT;
    v.name="NativeBridge virtual pad";
    SDL_JoystickID id=SDL_AttachVirtualJoystick(&v);
    assert(id);
    controller=SDL_OpenGamepad(id);
    assert(controller);
    SDL_Joystick *j=SDL_GetGamepadJoystick(controller);
    assert(j);
    hle_mem_init();
    hp2_pad_register();
    win32hle_register(win32hle_dinput);
    mach_enter();
    uint32_t out=hle_va(hle_alloc(4)),guid=hle_va(hle_alloc(16)),state=hle_va(hle_alloc(80));
    assert(out && guid && state);
    uint32_t factory=hle_resolve("DirectInputCreateA");
    assert(factory && !hle_call_guest(factory,4,(uint32_t[]){0,0x700,out,0}));
    uint32_t input=MEM32(out);
    assert(!hle_call_guest(method(input,4),5,(uint32_t[]){input,4,0x404000,guid,1}));
    assert(!hle_call_guest(method(input,3),4,(uint32_t[]){input,guid,out,0}));
    uint32_t pad=MEM32(out);
    assert(!hle_call_guest(method(pad,7),1,&pad));
    uint32_t read=method(pad,9);
#define READ() assert(!hle_call_guest(read,3,(uint32_t[]){pad,80,state}))
    const SDL_GamepadButton b[]={SDL_GAMEPAD_BUTTON_SOUTH,SDL_GAMEPAD_BUTTON_EAST,
                                 SDL_GAMEPAD_BUTTON_LEFT_SHOULDER,SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER};
    const unsigned index[]={0,1,4,5};
    atomic_store(&pixels,dimensions(2688,1216));
    atomic_store(&render_pixels,dimensions(800,600));
    nb_screen(800,600);
    select_controller();
    assert(atomic_load(&has_controller));
    check_car_select(j);
    uint32_t zones[128]={0};
    nb_zone_defaults(zones);
    assert(zones[3]==26 && zones[7]==26 && zones[11]==13 && zones[15]==13 && zones[16]==0);
    zones[3]=10;
    zones[16]=3; zones[17]=127; zones[18]=255; zones[19]=44;
    nb_zone_defaults(zones);
    assert(zones[3]==26 && zones[19]==44);
    for (int i=0;i<4;i++) nb_zone_read(zones[4*i],zones[4*i+2],zones[4*i+3]);
    assert(atomic_load(&zone_percent)==(10|(10<<7)|(5<<14)|(5<<21)));
    assert(SDL_SetJoystickVirtualButton(j,b[0],true));
    SDL_UpdateJoysticks(); poll_input(); pump();
    assert(hle_input_vk(0x0d)&128);
    nb_input_phase(BINDING);
    poll_input(); pump(); READ();
    assert(!MEM8(state+48) && !(hle_input_vk(0x0d)&128));
    assert(SDL_SetJoystickVirtualButton(j,b[0],false));
    SDL_UpdateJoysticks(); poll_input();
    assert(SDL_SetJoystickVirtualButton(j,b[1],true));
    SDL_UpdateJoysticks(); poll_input(); pump(); READ();
    assert(MEM8(state+49)==128 && !(hle_input_vk(0x1b)&128));
    nb_input_phase(MENU);
    poll_input(); pump();
    assert(!(hle_input_vk(0x1b)&128));
    assert(SDL_SetJoystickVirtualButton(j,b[1],false));
    SDL_UpdateJoysticks(); poll_input(); pump();
    assert(SDL_SetJoystickVirtualButton(j,b[1],true));
    SDL_UpdateJoysticks(); poll_input(); pump();
    assert(hle_input_vk(0x1b)&128);
    assert(SDL_SetJoystickVirtualButton(j,b[1],false));
    SDL_UpdateJoysticks(); poll_input(); pump();
    assert(SDL_SetJoystickVirtualAxis(j,SDL_GAMEPAD_AXIS_RIGHTX,32767));
    SDL_Delay(10); SDL_UpdateJoysticks(); poll_input(); pump();
    assert((atomic_load(&arrow)>>16)>1344);
    assert(SDL_SetJoystickVirtualAxis(j,SDL_GAMEPAD_AXIS_RIGHTX,0));
    assert(SDL_SetJoystickVirtualAxis(j,SDL_GAMEPAD_AXIS_LEFTX,-32768));
    SDL_UpdateJoysticks(); poll_input(); pump();
    assert(!atomic_load(&arrow) && (hle_input_vk(0x25)&128));
    nb_input_phase(DRIVING); poll_input(); pump();
    assert(!(hle_input_vk(0x25)&128));
    assert(SDL_SetJoystickVirtualAxis(j,SDL_GAMEPAD_AXIS_LEFT_TRIGGER,32767));
    assert(SDL_SetJoystickVirtualAxis(j,SDL_GAMEPAD_AXIS_RIGHT_TRIGGER,0));
    SDL_UpdateJoysticks(); poll_input(); READ();
    assert(MEM32(state+8)==65535 && MEM32(state+20)>30000 && MEM32(state+20)<35000);
    for (int mask=0;mask<16;mask++) {
        for (int i=0;i<4;i++) assert(SDL_SetJoystickVirtualButton(j,b[i],(mask>>i)&1));
        SDL_UpdateJoysticks();
        for (int t=0;t<16;t++) {
            unsigned buttons=0;
            for (int i=0;i<4;i++) buttons |= ((t>>i)&1)<<index[i];
            CONTROLS(buttons,t==15?1:0,FIT_20);
            poll_input();
            READ();
            for (int i=0;i<4;i++) assert(MEM8(state+48+index[i])==((mask>>i)&1 ? 128 : 0));
            assert(MEM32(state)==0 && !nb_driving_actions());
        }
    }
    SDL_Event loss = { .type = SDL_EVENT_WILL_ENTER_BACKGROUND };
    lifecycle(NULL,&loss);
    READ();
    assert(MEM32(state)==32767 && !MEM32(state+48) && !MEM32(state+52));
    assert(SDL_DetachVirtualJoystick(id));
    SDL_UpdateJoysticks();
    select_controller();
    assert(!controller || SDL_GetGamepadID(controller)!=id);
    loss.type=SDL_EVENT_DID_ENTER_FOREGROUND;
    lifecycle(NULL,&loss);
    atomic_store(&pixels,dimensions(2688,1216));
    atomic_store(&render_pixels,render_size(atomic_load(&pixels), FIT_16));
    int32_t rect[4];
    assert(destination(rect) && rect[0]==264 && rect[2]==2424);
    nb_screen(800,600);
    assert(!atomic_load(&has_controller));
    CONTROLS(1|16,-1,2);
    poll_input(); READ();
    assert(!MEM32(state+48) && MEM32(state)==32767);
    assert(nb_driving_actions()==(1|16|256));
    CONTROLS(0,0,2);
    assert(!nb_driving_actions());
    nb_input_phase(MENU); poll_input();
    CONTROLS(1<<HP2_PAD_START,0,FIT_16);
    poll_input(); pump();
    assert(hle_input_vk(0x0d)&128);
    CONTROLS(0,0,FIT_16);
    poll_input(); pump();
    assert(!(hle_input_vk(0x0d)&128));
    SDL_TouchFingerEvent f={.type=SDL_EVENT_FINGER_DOWN,.fingerID=42,.x=.5f,.y=.5f};
    menu_touch(&f); pump();
    int x,y;
    hle_input_position(&x,&y);
    assert(x==400 && y==300 && hle_input_vk(1)&128);
    f.type=SDL_EVENT_FINGER_UP;
    menu_touch(&f); SDL_Delay(65); pump(); assert(!(hle_input_vk(1)&128));
    mach_leave();
    SDL_Quit();
    puts("SDL3 + DirectInput: 256 combinations, RT/LT, dead zones, menu, cursor, binding, gameplay, focus and disconnect passed");
}
void hp2_call_chain(void) { abort(); }
const hp2_mode *hp2_modes = (const hp2_mode[]){{800,600},{0,0}};
