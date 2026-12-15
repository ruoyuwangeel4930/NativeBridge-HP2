/* Shared by the phone event loop and its host-side tests. */
#pragma once
#include <stdint.h>
#include "hp2.h"

enum { FIT_16 = 0, FIT_20 = 1, FILL = 2 };
static inline unsigned phone_state(unsigned mask, int steer, unsigned aspect) {
    return (mask & 255u) | ((unsigned)(steer < 0 ? 1 : steer > 0 ? 2 : 0) << 8)
         | ((aspect <= FILL ? aspect : FILL) << 10);
}

static inline uint32_t dimensions(int w, int h) {
    return w > 0 && h > 0 && w <= 65535 && h <= 65535 ? ((uint32_t)w << 16) | (uint32_t)h : 0;
}

/* Select the render target itself. Fixed modes take the largest exact
 * integer multiple of their ratio that fits, with one texel per pixel. */
static inline uint32_t render_size(uint32_t pixels, unsigned aspect) {
    unsigned width=pixels>>16, height=pixels&65535;
    if (!height || width<=height) return 0;
    if (aspect==FILL) return pixels;
    unsigned n=aspect==FIT_16 ? 16 : 20;
    unsigned k=width/n < height/9 ? width/n : height/9;
    return dimensions(n*k,9*k);
}

/* Use the same rectangle for Present and touch. If Android resizes the
 * surface after launch, fit the original projection uniformly until reset. */
static inline int viewport(uint32_t pixels, uint32_t scene, int32_t r[4]) {
    int width=pixels>>16, height=pixels&65535;
    int w=scene>>16, h=scene&65535;
    if (!width || !height || !w || !h) return 0;
    if (w>width || h>height || (width-w>=20 && height-h>=20)) {
        if ((int64_t)width*h <= (int64_t)height*w) {
            h=(int)(((int64_t)width*h+w/2)/w);
            w=width;
        } else {
            w=(int)(((int64_t)height*w+h/2)/h);
            h=height;
        }
        if (!w || !h) return 0;
    }
    r[0]=(width-w)/2;
    r[1]=(height-h)/2;
    r[2]=r[0]+w;
    r[3]=r[1]+h;
    return 1;
}

/* The original game reads index zero at launch. Keep all other choices
 * unique, including phones that are exactly 16:9 or 20:9. */
enum { MODE_CAPACITY=11 };
static inline uint32_t phone_modes(hp2_mode list[MODE_CAPACITY], uint32_t panel, uint32_t pref) {
    uint32_t choices[]={panel,dimensions(640,480),dimensions(800,600),dimensions(1024,768),
        dimensions(1280,960),dimensions(1280,720),dimensions(1920,1080),
        dimensions(2394,1083), /* 42:19, the same ratio as 2688 x 1216 */
        render_size(panel,FIT_16),render_size(panel,FIT_20)};
    _Static_assert(sizeof choices/sizeof choices[0]+1<=MODE_CAPACITY,
                   "leave a terminator in the D3D mode list");
    unsigned count=0, active=0;
    if (pref<=FILL) pref=render_size(panel,pref);
    for (unsigned i=0;i<sizeof choices/sizeof choices[0];i++) {
        unsigned w=choices[i]>>16,h=choices[i]&65535u;
        if (!w || !h || w>(panel>>16) || h>(panel&65535u)) continue;
        unsigned j=0;
        while (j<count && (list[j].width!=w || list[j].height!=h)) j++;
        if (j<count) continue;
        if (choices[i]==pref) active=count;
        list[count++]=(hp2_mode){w,h};
    }
    list[count]=(hp2_mode){0,0};
    hp2_mode first=list[active];
    for (unsigned i=active;i>0;i--) list[i]=list[i-1];
    list[0]=first;
    return dimensions(first.width,first.height);
}

/* Ignore touches starting in a black bar. During a drag, clamp to the viewport
 * so lifting a finger outside the picture cannot leave the button held. */
static inline int guest_point(uint32_t pixels, uint32_t guest, uint32_t scene,
                              float x, float y, int drag, int *gx, int *gy) {
    int32_t r[4];
    if (!(x >= 0 && x <= 1 && y >= 0 && y <= 1) || !(guest>>16) || !(guest&65535) || !viewport(pixels, scene, r)) return 0;
    int w = (int)(pixels >> 16), h = (int)(pixels & 65535);
    int px = x >= 1 ? w-1 : (int)(x*w);
    int py = y >= 1 ? h-1 : (int)(y*h);
    if (!drag && (px < r[0] || px >= r[2] || py < r[1] || py >= r[3])) return 0;
    if (px < r[0]) px = r[0];
    if (py < r[1]) py = r[1];
    if (px >= r[2]) px = r[2]-1;
    if (py >= r[3]) py = r[3]-1;
    *gx = (int)((int64_t)(px-r[0]) * (guest >> 16) / (r[2]-r[0]));
    *gy = (int)((int64_t)(py-r[1]) * (guest & 65535) / (r[3]-r[1]));
    return 1;
}

static inline uint16_t stick(int16_t x) {
    /* HP2 applies the editable dead zone after normalizing each half-axis.
     * Do not apply a second, fixed dead zone in front of that slider. */
    return (uint16_t)(32767 + x + (x>0 || x==-32768));
}
static inline uint16_t trigger(int16_t x) {
    return x <= 0 ? 0 : (uint16_t)((uint32_t)x*65535u/32767u);
}
static inline int hat_angle(int x, int y) {
    static const int degrees[3][3] = { {315, 0, 45}, {270, -1, 90}, {225, 180, 135} };
    return degrees[y+1][x+1];
}
static inline hp2_pad neutral(void) {
    return (hp2_pad){{32767,32767,0,32767,32767,0},0,-1};
}
