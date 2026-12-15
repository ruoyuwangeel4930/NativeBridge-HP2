/*
 * The part of SDL2 that upstream's dsound.c uses, on SDL3: upstream's file is
 * compiled unchanged, and the phone carries one SDL. An SDL2 audio device is a
 * callback that fills a buffer; here that is an SDL3 stream that asks for data.
 */
#ifndef HP2_SDL2_ON_3_H
#define HP2_SDL2_ON_3_H
#include <SDL3/SDL.h>
#include <stdlib.h>

#define AUDIO_S16SYS SDL_AUDIO_S16
typedef void (*hp2_audio_callback)(void *userdata, Uint8 *stream, int len);
typedef struct {
    int freq;
    SDL_AudioFormat format;
    Uint8 channels, silence;
    Uint16 samples, padding;
    Uint32 size;
    hp2_audio_callback callback;
    void *userdata;
} hp2_audio_spec;

static hp2_audio_callback hp2_cb;
static void *hp2_cb_user;
static SDL_AudioStream *hp2_stream;
static void SDLCALL hp2_feed(void *user, SDL_AudioStream *s, int more, int total) {
    Uint8 part[4096];                                           /* 1024 stereo frames, as the SDL2 device asked */
    (void)user, (void)total;
    while (more > 0) {
        hp2_cb(hp2_cb_user, part, (int)sizeof part);
        SDL_PutAudioStreamData(s, part, (int)sizeof part);
        more -= (int)sizeof part;
    }
}
static SDL_AudioDeviceID hp2_open_audio(const hp2_audio_spec *want, hp2_audio_spec *have) {
    SDL_AudioSpec spec = { want->format, want->channels, want->freq };
    hp2_cb = want->callback, hp2_cb_user = want->userdata;
    *have = *want;
    hp2_stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, hp2_feed, NULL);
    return hp2_stream ? SDL_GetAudioStreamDevice(hp2_stream) : 0;
}

/* SDL2's spelling, from here on (SDL3's header already has its own inline uses). */
#define SDL_AudioSpec hp2_audio_spec
#define SDL_OpenAudioDevice(name, capture, want, have, changes) hp2_open_audio(want, have)
#define SDL_PauseAudioDevice(dev, on) ((on) ? SDL_PauseAudioStreamDevice(hp2_stream) : SDL_ResumeAudioStreamDevice(hp2_stream))
#define SDL_InitSubSystem(f) (SDL_InitSubSystem(f) ? 0 : -1)    /* true there, 0 here */
#define SDL_setenv(n, v, o) setenv(n, v, o)
#endif
