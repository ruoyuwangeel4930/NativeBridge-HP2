#include <assert.h>
#include <stdio.h>
#include "frame_stats.h"
#include "pace.h"
static int nb_rate(nb_history *h, uint64_t now) { return (int16_t)nb_reading(h,now); }
int main(void) {
    for (int hz=60;hz<=144;hz+=hz==120 ? 24 : 30) {
        nb_pacer p={0};
        int frames=0;
        for (int i=0;i<10*hz;i++) {
            int64_t ns=1000000000LL+(1000000000LL*i)/hz;
            nb_tick(&p,ns);
            nb_tick(&p,ns);
            if (p.credits) { --p.credits; ++frames; }
        }
        assert(frames==600);
        for (int j=0;j<10;j++) nb_tick(&p,p.last_ns+16630000);
        assert(p.credits==2);
        nb_tick(&p,p.last_ns+1000000000LL);
        assert(p.credits==1);
        nb_tick(&p,0);
        assert(!p.credits && !p.last_ns);
    }
    puts("60 Hz pacing passed for 60/90/120/144 Hz clocks, duplicate ticks and bounded catch-up.");
    nb_history h={0};
    uint64_t now=50000000;
    for (int fps=30;fps<=120;fps+=30) {
        nb_reset(&h);
        assert(nb_rate(&h,now)==-1);
        nb_push(&h,now,(nb_sample){0});
        for (int i=1;i<4500;i++) {
            now+=1000000/fps;
            nb_push(&h,now,(nb_sample){.id=i});
        }
        assert(h.count==NB_HISTORY && h.samples[h.head].id==4500-NB_HISTORY);
        assert(nb_rate(&h,now+4000)==fps);
        assert(nb_rate(&h,now+250000)<fps);
        assert(nb_rate(&h,now+1000000)==0);
        now+=100000;
        nb_push(&h,now,(nb_sample){0});
        assert(nb_rate(&h,now)<fps);
    }
    nb_reset(&h);
    nb_push(&h,now+50000000,(nb_sample){0});
    assert(h.count==0 && nb_rate(&h,now+50000000)==-1);
    now+=50000000;
    nb_push(&h,now+=16667,(nb_sample){0});
    assert(nb_reading(&h,now)==60);
    assert(nb_reading(&h,now+32000)==(32<<16|31));
    nb_push(&h,now+=82105,(nb_sample){0});
    assert(nb_reading(&h,now)==(82<<16|12));
    for (int i=1;i<=119;++i) {
        nb_push(&h,now+=16667,(nb_sample){0});
        assert(nb_reading(&h,now)==(82<<16|60));
    }
    nb_push(&h,now+=16667,(nb_sample){0});
    assert(nb_reading(&h,now)==60);
    assert(nb_reading(&h,now+10000000)==(9999<<16));
    puts("Frame counter passed 30/60/90/120 FPS, wrap, 82 ms hitch, retention, stall and resume.");
}
