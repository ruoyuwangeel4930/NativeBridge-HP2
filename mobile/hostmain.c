/* Local ARM64 CPU/Direct3D-call smoke test, no real screen or speaker. */
#include <stdio.h>
#include <unistd.h>
#include <stdlib.h>
#include <pthread.h>
#include <sys/resource.h>
#include "hp2.h"
#include "win32hle.h"
int nb_run(const char *,const char *);
static const char *dir,*save;
static unsigned stop, scripted;
static uint64_t started;
static int key_down;
static void status(const char *reason);
static void test_input(void) {
    if (!scripted || hp2_frames<25) return;
    uint64_t now=hle_mono_ns()/1000000;
    if (!started) started=now;
    uint64_t elapsed=now-started;
    unsigned phase=elapsed/900;
    int key=phase<34 && (elapsed%900)>=295 && (elapsed%900)<425;
    if (key!=key_down) {
        key_down=key;
        if (key) status("Enter press");
        hle_input_key(key,13,0x1c);
    }
    if (elapsed>=20000 && elapsed<38000) {
        static const int clicks[][2]={{740,562},{703,525},{659,568},{729,465},{570,548},{410,548}};
        static int down=0,which=-1;
        unsigned pos=(elapsed-20000)/1300%6;
        int h=(int)hp2_modes[0].height;
        int x=(int)hp2_modes[0].width/2+(clicks[pos][0]-400)*h/600;
        int y=clicks[pos][1]*h/600;
        if((int)pos!=which){ which=(int)pos; hle_input_mouse(0x200,x,y); }
        int held=(elapsed-20000)%1300>=175 && (elapsed-20000)%1300<315;
        if(held!=down){
            down=held;
            hle_input_mouse(held?0x201:0x202,x,y);
            if (held) fprintf(stderr,"[host] clicked %d %d frame=%u\n",x,y,hp2_frames);
        }
    }
    if (elapsed>38000) {
        /* Exercise the four user bindings in the active guest. */
        static const uint32_t keys[]={1,33,1,2,18,2,1};
        unsigned index=(unsigned)((elapsed-38000)/1400);
        if(index>=sizeof keys/sizeof *keys)index=6;

        hp2_pad pad={{32767,32767,0,32767,32767,0},keys[index],-1};
        hp2_pad_set(&pad);
    }
}
static void status(const char *reason) {
    fprintf(stderr,"[host] %s frames=%u draws=%u vertices=%u func=%08x import=%s\n",
           reason,hp2_frames,hp2_null_draws,hp2_null_vertices,g_cur_func,g_cur_import?g_cur_import:"-");
}
static void tick(void) {
    test_input();
    if (scripted) { hle_block_begin(); usleep(15000); hle_block_end(); }
    if (hp2_frames==1 || hp2_frames%300==0) status("present");
    if (hp2_frames>=stop) { status("limit"); _exit(0); }
}
static void done(int code) { status(code ? "error exit" : "exit"); }
_Noreturn void nb_translation_stop(uint32_t va) {
    fprintf(stderr,"[host] unsupported instruction or missing body at %08x\n",va);
    status("stopped");
    hp2_call_chain(); _exit(117);
}
static void *worker(void *unused) {
    int rc=nb_run(dir,save);
    fprintf(stderr,"[host] returned %d\n",rc); status("returned");
    _exit(rc?rc:88);
}
int main(int argc,char **argv) {
    if(argc!=4) return 64;
    scripted=getenv("NB_SCRIPT")!=NULL;
    dir=argv[1]; save=argv[2]; stop=(unsigned)atoi(argv[3]);
    struct rlimit lim={0,0}; setrlimit(RLIMIT_CORE,&lim);
    lim.rlim_cur=lim.rlim_max=64<<20; setrlimit(RLIMIT_FSIZE,&lim);
    hp2_crash_reports();
    hp2_direct3d_create=hp2_null_create;
    hp2_frame_hook=tick; hle_on_exit=done;
    win32hle_trace=getenv("NB_TRACE")!=NULL;
    pthread_t t; pthread_attr_t attr;
    pthread_attr_init(&attr);
    if(pthread_attr_setstacksize(&attr,256u<<20)||pthread_create(&t,&attr,worker,NULL)) return 70;
    for(int i=0;i<(scripted?85:20);i++) { sleep(1); if(i==0||i%4==3)status("watch"); }
    status("timeout"); _exit(124);
}
