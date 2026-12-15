#!/bin/bash
# Test metadata and counters only. No game asset or audio device is used.
set -euo pipefail
cd "$(dirname "$0")/../.."
d=$(mktemp -d)
trap 'rm -rf "$d"' EXIT
python3.11 -B mobile/mixdiag/adapt.py "$d"
mkdir "$d/android"
cat > "$d/android/log.h" <<'END'
#include <stdarg.h>
#define ANDROID_LOG_INFO 4
static unsigned nlogs;
static int __android_log_print(int p,const char *tag,const char *fmt,...) {
   (void)p; (void)tag; (void)fmt;
   ++nlogs;
   return 0;
}
END
sed -n '/^static int nb_music_name/,/^}/p' "$d/kernel32_ext.c" > "$d/name.h"
cat > "$d/check.c" <<'END'
#include <stdint.h>
#include <assert.h>
#include <string.h>
#include <strings.h>
static unsigned now;
static uint64_t SDL_GetTicks(void){return now;}
#include "counters.h"
#include "stream.h"
#include "name.h"
int main(void){
    assert(nb_music_name("/data/GAME/audio/music/Track0.asf"));
    assert(nb_music_name("TRACK22.ASF"));
    assert(!nb_music_name("/data/saves/Track167.asf"));
    assert(!nb_music_name("/data/audio/music.ini"));
    assert(!nb_music_name("track1.asf.bak"));
    const uint8_t vals[8]={0,0,1,0,0,4,0,3};
    nb_mix_count(2,vals,8);
    nb_mix_count(0,vals,2);
    assert(nb_pcm==10 && nb_nonzero==3 && nb_voices==0 && nlogs==0);
    nb_mix_read(1,0);
    nb_mix_read(0,128);
    assert(nb_input==128 && nb_opens==1 && nlogs==1);
    now=4999; nb_mix_read(0,4);
    assert(nb_input==132 && nlogs==1);
    now=5000; nb_mix_report();
    assert(nlogs==2);
    int16_t fade[1024];
    for (int i=0;i<512;i++) fade[2*i]=32767,fade[2*i+1]=-32768;
    nb_mix_fade(fade,512);
    assert(fade[0]==32767 && fade[1023]==-32768);
    nb_mix_finish();
    nb_mix_fade(fade,256);
    nb_mix_fade(fade+512,256);
    for (int i=1;i<512;i++) {
        assert(fade[2*i]<=fade[2*i-2] && fade[2*i]>=0);
        assert(fade[2*i+1]>=fade[2*i-1] && fade[2*i+1]<=0);
    }
    assert(fade[878]>0 && fade[880]==0 && fade[1023]==0);
    int64_t stats[7];
    nb_mix_stats(stats);
    assert(stats[4]==10 && stats[5]==3 && stats[6]==1);
    nb_ring s={0};
    for (int i=0;i<40000;i++) assert(nb_stream_gain(&s,1,44100)==1.f);
    for (int i=0;i<80;i++) {
        unsigned pos=i*512%17640;
        nb_refill(&s,17640*4,4*((pos+3072)%17640),512*4,4,pos,44100);
        for (int j=0;j<512;j++) assert(nb_stream_gain(&s,1,44100)==1.f);
    }
    /* Stop after a write spanning the end, advance five whole revolutions. */
    nb_refill(&s,17640*4,17400*4,512*4,4,14000,44100);
    assert(s.left==3912);
    for (int i=0;i<5*17640;i++) {
        float last=s.gain, cur=nb_stream_gain(&s,1,44100);
        assert(cur<=last && cur>=0 && last-cur<.003f);
        if (i>=3912) assert(cur==0);
    }
    nb_refill(&s,17640*4,16000,4096,4,100,44100);
    for (int i=0;i<512;i++) {
        float last=s.gain, cur=nb_stream_gain(&s,1,44100);
        assert(cur>=last && cur<=1.f && cur-last<.003f);
    }
    assert(s.gain==1.f);
    nb_refill(&s,17640*4,0,17640*4,4,0,44100);
    assert(!s.refills && nb_stream_gain(&s,1,44100)==1.f);
}
END
clang -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -I"$d" -Imobile/mixdiag "$d/check.c" -o "$d/check"
"$d/check"
echo "Audio telemetry synthetic checks passed."
