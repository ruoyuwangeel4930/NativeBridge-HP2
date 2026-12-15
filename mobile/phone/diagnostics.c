/* Keep Android's own native crash handler intact. Record only guest addresses and
   frame counts in an app-private, bounded file. Replay the previous trace at launch. */
#include <stdio.h>
#include <stdarg.h>
#include <unistd.h>
#include <fcntl.h>
#include <string.h>
#include <stdatomic.h>
#include <android/log.h>
#include "win32hle.h"
#include "hp2.h"
static int fd=-1;
static _Atomic unsigned missing;
void nb_trace_open(const char *base) {
    int dir=open(base,O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
    if (dir<0) return;
    fd=openat(dir,"arm-trace.txt",O_CREAT|O_RDWR|O_CLOEXEC|O_NOFOLLOW,0600);
    close(dir);
    if (fd<0) return;
    char prev[1025];
    ssize_t size=read(fd,prev,sizeof prev-1);
    if (size>0) {
        prev[size]=0;
        __android_log_print(ANDROID_LOG_INFO,"NativeBridge","Previous run %s",prev);
    }
    if (ftruncate(fd,0)) {close(fd);fd=-1;}
}
void nb_trace_frame(void) {
    if (hp2_frames!=1 && hp2_frames%600) return;
    char buf[128];
    uint32_t i=(g_icall_trace_idx-1u)&(ICALL_TRACE_SIZE-1);
    int n=snprintf(buf,sizeof buf,"frame=%u guest=%08X call=%08X>%08X gaps=%u\n",
        hp2_frames,g_cur_func,g_icall_from[i],g_icall_trace[i],atomic_load(&missing));
    if (n>0 && n<(int)sizeof buf && fd>=0) {
        memset(buf+n,' ',sizeof buf-n);
        (void)pwrite(fd,buf,sizeof buf,0);
    }
    __android_log_print(ANDROID_LOG_INFO,"NativeBridge","Frame %u, unresolved calls %u",hp2_frames,atomic_load(&missing));
}
int __wrap_fprintf(FILE *stream,const char *fmt,...) {
    va_list ap;
    va_start(ap,fmt);
    int result;
    if (stream==stderr && (!strncmp(fmt,"ICALL: unresolved VA ",21) ||
                          !strncmp(fmt,"ITAIL: unresolved VA ",21))) {
        char buf[112];
        result=vsnprintf(buf,sizeof buf,fmt,ap);
        unsigned seq=atomic_fetch_add(&missing,1);
        if (seq<8 && result>0 && result<(int)sizeof buf) {
            __android_log_print(ANDROID_LOG_WARN,"NativeBridge","%s",buf);
            if (fd>=0) {
                memset(buf+result,' ',sizeof buf-result);
                (void)pwrite(fd,buf,sizeof buf,128+seq*sizeof buf);
            }
        }
    } else result=vfprintf(stream,fmt,ap);
    va_end(ap);
    return result;
}
