#include "input.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
int main(void) {
    int32_t r[4]; int x,y;
    unsigned s=dimensions(2688,1216), g=dimensions(800,600);
    unsigned a16=render_size(s,FIT_16), a20=render_size(s,FIT_20);
    assert(!render_size(0,FILL) && !render_size(dimensions(1216,2688),FILL));
    assert(!viewport(0,s,r) && !viewport(s,0,r));
    assert(a16==dimensions(2160,1215) && a20==dimensions(2680,1206));
    assert(viewport(s,a16,r) && r[0]==264 && r[1]==0 && r[2]==2424 && r[3]==1215);
    assert(viewport(s,a20,r) && r[0]==4 && r[1]==5 && r[2]==2684 && r[3]==1211);
    assert(render_size(s,FILL)==s && viewport(s,s,r) && r[0]==0 && r[1]==0 && r[2]==2688 && r[3]==1216);
    assert(viewport(dimensions(1344,608),s,r) && r[2]==1344 && r[3]==608);
    hp2_mode modes[MODE_CAPACITY];
    unsigned compact=dimensions(2394,1083);
    assert(phone_modes(modes,s,compact)==compact && modes[1].width==2688);
    assert(modes[MODE_CAPACITY-1].width==0);
    assert(viewport(s,compact,r) && !r[0] && !r[1] && r[2]==2688 && r[3]==1216);
    assert(guest_point(s,compact,compact,.5f,.5f,0,&x,&y) && x==1197 && y==541);
    assert(phone_modes(modes,dimensions(2400,1080),compact)==dimensions(2400,1080));
    assert(phone_modes(modes,compact,compact)==compact);
    for (int i=1;modes[i].width;i++)
        assert(dimensions(modes[i].width,modes[i].height)!=compact);
    assert(phone_modes(modes,s,g)==g && modes[1].width==2688 && modes[2].width==640);
    assert(phone_modes(modes,s,dimensions(999,555))==s);
    assert(phone_modes(modes,dimensions(1920,1080),FIT_16)==dimensions(1920,1080));
    for (int i=0;modes[i].width;i++) for (int j=0;j<i;j++)
        assert(modes[j].width!=modes[i].width || modes[j].height!=modes[i].height);
    assert(viewport(s,g,r) && r[0]==533 && r[2]==2154 && r[3]==1216);
    assert(!guest_point(s,g,g,.15f,.5f,0,&x,&y));
    assert(guest_point(s,g,g,.5f,.5f,0,&x,&y) && x==400 && y==300);
    assert(!guest_point(s,g,a16,0,0,0,&x,&y));
    assert(!guest_point(s,g,a20,1,.5f,0,&x,&y));
    assert(guest_point(s,g,a16,0,0,1,&x,&y) && x==0 && y==0);
    assert(guest_point(s,g,s,1,1,0,&x,&y) && x==799 && y==599);
    assert(!guest_point(s,g,s,NAN,0,1,&x,&y));
    for (unsigned a=0;a<3;a++) {
        unsigned scene=render_size(s,a);
        assert(guest_point(s,g,scene,.5f,.5f,0,&x,&y) && x==400 && y==300);
        for (int w=1280;w<=3840;w+=29) {
            unsigned panel=dimensions(w,1001), mode=render_size(panel,a);
            assert(viewport(panel,mode,r));
            assert(dimensions(r[2]-r[0],r[3]-r[1])==mode);
            if (a==FILL) assert(mode==panel);
            else assert(9*(r[2]-r[0])==(a==FIT_16?16:20)*(r[3]-r[1]));
        }
        for (unsigned i=0;i<256;i++) for (int direction=-1;direction<=1;direction++) {
            unsigned state=phone_state(i,direction,a);
            assert((state>>10)==a && (state&255u)==i);
            assert(((state>>8)&3)==(direction<0?1:direction>0?2:0));
        }
    }
    assert(stick(-32768)==0 && stick(32767)==65535 && stick(0)==32767);
    assert(trigger(0)==0 && trigger(32767)==65535 && trigger(-1)==0);
    for (int i=-32767;i<32768;i++) {
        assert(stick(i)>=stick(i-1));
        assert(trigger(i)>=trigger(i-1));
    }
    assert(hat_angle(0,0)==-1 && hat_angle(-1,-1)==315 && hat_angle(0,1)==180);
    assert(HP2_PAD_A==0 && HP2_PAD_B==1 && HP2_PAD_LB==4 && HP2_PAD_RB==5);
    puts("3 viewports, touch inverse and bounds, 2304 touch + pad states, all stick and trigger values passed");
}
