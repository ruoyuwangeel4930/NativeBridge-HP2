#!/usr/bin/env bash
# Compile the actual frame recorder with deterministic clocks, rusage and a
# small JNI array sink. No Android device, guest data, process tracing or JVM.
set -euo pipefail
cd "$(dirname "$0")/../.."
sdk=${ANDROID_HOME:-${ANDROID_SDK_ROOT:-$HOME/Library/Android/sdk}}
ndk=${ANDROID_NDK_HOME:-$sdk/ndk/27.1.12297006}
case "$(uname -s)" in Darwin) host=darwin-x86_64 ;; Linux) host=linux-x86_64 ;; *) exit 1 ;; esac
pc=out/upstream/pcrecomp-main/runtime
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cp "$ndk/toolchains/llvm/prebuilt/$host/sysroot/usr/include/jni.h" "$work/"
cat >"$work/meter_test.c" <<'C'
#include <stdint.h>
#include <assert.h>
#include <stdio.h>
#include <time.h>
#include <sys/resource.h>
#ifndef RUSAGE_THREAD
#define RUSAGE_THREAD 1
#endif
static uint64_t wall=1000000, thread_cpu=50000;
static long voluntary=7, involuntary=5;
static int unavailable, core, core_reads, clock_reads, fraction_ns;
static int sample_core(void) {
    ++core_reads;
    return core;
}
static int tick(clockid_t id, struct timespec *ts) {
    ++clock_reads;
    uint64_t v=id==CLOCK_THREAD_CPUTIME_ID ? thread_cpu : wall;
    *ts=(struct timespec){v/1000000,1000*(v%1000000)};
    if (id==CLOCK_MONOTONIC) ts->tv_nsec+=fraction_ns;
    return 0;
}
static int usage_sample(int who,struct rusage *r) {
    assert(who==RUSAGE_THREAD);
    r->ru_nvcsw=voluntary;
    r->ru_nivcsw=involuntary;
    return unavailable ? -1 : 0;
}
#define clock_gettime tick
#define getrusage usage_sample
#define NB_GETCPU sample_core
#include "meter.c"

uint32_t g_cur_func;
unsigned nb_current_phase(void) {return 1;}
void nb_mix_stats(int64_t *v) {(void)v;}
void __real_hle_block_begin(void) {}
void __real_hle_block_end(void) {wall+=8;}

static jint rows[NB_HISTORY*NB_FIELDS];
static int size;
static jintArray JNICALL allocate(JNIEnv *env,jsize n) {
    (void)env;
    size=n;
    return (jintArray)rows;
}
static void JNICALL copy(JNIEnv *env,jintArray arr,jsize first,jsize n,const jint *data) {
    (void)env;
    assert(arr==(jintArray)rows && !first && n==size && n<=NB_HISTORY*NB_FIELDS);
    memcpy(rows,data,n*sizeof(*data));
}
static const struct JNINativeInterface api={.NewIntArray=allocate,.SetIntArrayRegion=copy};
static JNIEnv env=&api;
static void read_rows(void) {
    assert(Java_dev_nativebridge_racer_MainActivity_frameHistory(&env,NULL)==(jintArray)rows);
}
#define ENABLE(v) Java_dev_nativebridge_racer_MainActivity_frameRate(&env,NULL,v)
int main(void) {
    assert(!nb_yield_begin());
    assert(!nb_vb_begin());
    nb_vb_end(0,1,0,1024);
    nb_first_draw();nb_present_begin();
    assert(!core_reads && !clock_reads);
    ENABLE(1);
    nb_meter_frame(1,0);
    uint64_t vb=nb_vb_begin();wall+=250;nb_vb_end(vb,1,0,8192);
    vb=nb_vb_begin();wall+=400;nb_vb_end(vb,0,1,4096);
    vb=nb_vb_begin();wall+=100;nb_vb_end(vb,0,0,2048);
    nb_vb_end(0,1,0,16384);
    wall+=1250;thread_cpu+=1200;
    core=0;
    nb_first_draw();
    uint64_t y=nb_yield_begin();
    wall+=800;nb_yield_end(y);
    y=nb_yield_begin();wall+=300;nb_yield_end(y);
    wall+=7000;thread_cpu+=6000;
    core=7;
    __wrap_hle_block_begin();nb_present_begin();
    wall+=2400;thread_cpu+=400;
    nb_present_end();__wrap_hle_block_end();
    voluntary+=4;involuntary+=2;
    nb_meter_frame(2,639);
    read_rows();
    const jint expected[]={2,12508,2400,8,0,7600,639,2000,0,0,0,0,0,1012,
                           1,1100,2,800,4,2,1200,10100,7200,
                           3,1,1,750,400,8192,0,7};
    assert(size==31 && sizeof expected==sizeof(nb_sample) && core_reads==2);
    assert(!memcmp(rows,expected,sizeof expected));
    wall+=16667;unavailable=1;nb_meter_frame(3,0);
    read_rows();
    assert(size==2*NB_FIELDS && rows[NB_FIELDS+7]==-1 && rows[NB_FIELDS+15]==0);
    for (int j=18;j<23;j++) assert(rows[NB_FIELDS+j]==-1);
    for (int j=23;j<29;j++) assert(rows[NB_FIELDS+j]==0);
    assert(rows[NB_FIELDS+29]==-1 && rows[NB_FIELDS+30]==-1 && core_reads==2);
    unavailable=0;
    core=-1;
    vb=nb_vb_begin();fraction_ns=600;nb_vb_end(vb,1,0,1024);
    vb=nb_vb_begin();wall+=1;fraction_ns=200;nb_vb_end(vb,1,0,4096);
    nb_first_draw();nb_present_begin();nb_present_end();
    wall+=16666;fraction_ns=0;nb_meter_frame(4,2);
    read_rows();
    const jint small[]={2,2,0,1,0,5120,-1,-1};
    assert(size==3*NB_FIELDS && core_reads==4);
    assert(!memcmp(rows+2*NB_FIELDS+23,small,sizeof small));
    for (int i=5;i<4200;i++) { wall+=16667; nb_meter_frame(i,0); }
    read_rows();
    assert(size==NB_HISTORY*NB_FIELDS && rows[0]==4200-NB_HISTORY && rows[size-NB_FIELDS]==4199);
    ENABLE(0);nb_meter_frame(4200,0);
    read_rows();
    assert(size==0 && !nb_yield_begin() && !nb_vb_begin());
    puts("Meter passed 31-field JNI export, VB timing and retries, core IDs, CPU times, yields, rusage failure, wrap and reset");
}
C
clang -std=gnu11 -O2 -fsanitize=address,undefined -fno-sanitize-recover=all \
    -DRECOMP_X87_RING -I"$pc/recomp32" -I"$pc/win32hle" -Imobile/phone \
    -I"$work" "$work/meter_test.c" -pthread -o "$work/test"
"$work/test"
python3.11 -B - <<'PY'
import re
from pathlib import Path
src=Path('mobile/app/src/dev/nativebridge/racer/MainActivity.java').read_text()
h=Path('mobile/phone/frame_stats.h').read_text()
cols=re.search(r'int32_t id,(.*?);',h,re.S).group(1)
fields=['id']+[x.strip() for x in cols.split(',')]
assert f'NB_FIELDS={len(fields)}' in h and f'final int stride = {len(fields)};' in src
assert 'final int fields = render ? stride : detailed ? 23 : 14;' in src
assert 'boolean detailed = render || "nb-frames-detail".equals(query);' in src
assert 'boolean render = "nb-frames-render".equals(query);' in src
assert '"NB_FRAME '+','.join(fields[:14])+'"' in src
assert 'detailed ? ",'+','.join(fields[14:23])+'"' in src
assert 'render ? ",'+','.join(fields[23:])+'"' in src
print('Java headers for 14/23/31 fields agree with native column order and array stride')
PY
