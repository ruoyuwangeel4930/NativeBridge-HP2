#include <assert.h>
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#define RECOMP_GENERATED_CODE
#include "recomp_types.h"
#include "recomp_funcs.h"
uint32_t g_eax,g_ebx,g_ecx,g_edx,g_esi,g_edi,g_ebp,g_esp,g_cur_func;
double g_stbuf[X87_RING], *g_stp=g_stbuf+64;
int64_t g_sti64buf[X87_RING],*g_sti64p=g_sti64buf+64;
static uint32_t memory[0x200000];
ptrdiff_t g_mem_base=(ptrdiff_t)memory;
extern uint32_t nb_wide_width,nb_wide_height;
void sub_0040C250(void) { g_eax=0x2000;g_esp+=8; }
void sub_0040C750(void) { g_esp+=8; }
void sub_0054D650(void) { g_esp+=8; }
void sub_005573F0(void) { g_esp+=4;g_eax=32; }
#include "projection.inc"
extern int nb_wide_layout(const char *,const char *,uint32_t,uint32_t);
int main(int argc,char **argv) {
 if (argc==5) return nb_wide_layout(argv[1],argv[2],atoi(argv[3]),atoi(argv[4]));
 MEMF(0x663950)=3.1415927410125732f; MEMF(0x658538)=.0055555556900799274f;
 MEMF(0x658694)=.5f; MEMF(0x6584E8)=-1;
 const int sizes[][2]={{800,600},{2160,1215},{2680,1206},{2688,1216},{2394,1083},{2340,1080},{2560,1440}};
 for (unsigned i=0;i<sizeof sizes/sizeof sizes[0];++i) {
  for (int inclusive=0;inclusive<=1;inclusive++) {
   int w=sizes[i][0],h=sizes[i][1];
   nb_wide_width=w;nb_wide_height=h;
   const uint32_t v=0x3000,cam=0x2000;
   g_ecx=0x1000;g_esp=0x10000;
   MEMF(cam+0x20)=90;MEMF(cam+0x34)=4.f/3;MEMF(cam+0x38)=1;MEMF(cam+0x3c)=30000;
   MEM32(v+0x14)=w+inclusive;MEM32(v+0x18)=h+inclusive;MEMF(v+0x11c)=1;MEMF(v+0x120)=1;
   MEMF(v+0x154)=MEMF(v+0x158)=MEMF(v+0x15c)=MEMF(v+0x160)=1;
   MEM32(g_esp+4)=v;MEMF(g_esp+8)=1;MEMF(g_esp+12)=5;
   sub_0040D620();
   float px=MEMF(v+0x34)*w,py=MEMF(v+0x48)*h;
   printf("%dx%d lens %.6f, m00 %.6f m11 %.6f pixel scales %.5f %.5f\n",w,h,MEMF(v+0x10c),MEMF(v+0x34),MEMF(v+0x48),px,py);
   assert(fabs(px-py)<.005 && fabs(MEMF(v+0x48)-4./3.)<.000001);
   assert(g_esp==0x10010 && MEMF(v+0x114)==6 && MEMF(v+0x118)==30005);
   for(int k=0;k<4;++k){
     g_esp=0x10000;
     MEM32(g_esp+4)=0x4000;MEM32(g_esp+8)=0x6000;MEM32(g_esp+12)=1;
     MEM32(0x4300)=1;MEM32(0x4304)=MEM32(0x6010)=w+(k==1);MEM32(0x4308)=MEM32(0x6014)=h+(k==2);
     MEM32(0x6000)=0;MEM32(0x6004)=32;MEM32(0x6008)=k==3?0:24;
     sub_0053F280();assert(g_esp==0x10004 && ((g_eax&255)==(k==0)));
   }
  }
 }
}
void recomp_x87_recentre(void){assert(0);}
