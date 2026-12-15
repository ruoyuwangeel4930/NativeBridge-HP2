"""Generate local HLE probes for the private Android build. No audio or paths logged."""
import sys
from pathlib import Path


HLE = Path(__file__).resolve().parents[2] / 'out/upstream/pcrecomp-main/runtime/win32hle'
HERE = Path(__file__).resolve().parent


def adapt(out, unit, edits):
    text = (HLE / unit).read_text()
    for old, new in edits:
        if text.count(old) != 1:
            raise ValueError(f'Unexpected {unit}: {old}')
        text = text.replace(old, new, 1)
    (out / unit).write_text(text)


def main(out):
    if out.resolve() == HLE.resolve():
        raise ValueError('Supply a separate output directory')
    out.mkdir(parents=True, exist_ok=True)
    # Time the render thread's Win32 file opens and reads, including early
    # returns and path resolution. Never retain names or buffer contents.
    io=[]
    for fn in ('k_CreateFileA','k_ReadFile','k_OpenFile','k__lopen','k__lread'):
        decl=f'static void {fn}(void)'
        io.append((decl+' {',f'''extern uint64_t nb_io_begin(void);
extern void nb_io_end(uint64_t);
static void {fn}_inner(void);
{decl} {{
    uint64_t stamp=nb_io_begin();
    {fn}_inner();
    nb_io_end(stamp);
}}
static void {fn}_inner(void) {{'''))
    adapt(out, 'kernel32_ext.c', io+[
        ('typedef struct { int fd; } hfile;', '''
typedef struct { int fd, music; } hfile;
extern void nb_mix_read(unsigned open, unsigned bytes);

/* Only count the soundtrack files. Keep this flag on the handle, not the
   descriptor number, which the OS may reuse for non-music files. */
static int nb_music_name(const char *path) {
    const char *base = strrchr(path, '/');
    base = base ? base+1 : path;
    if (strncasecmp(base,"track",5)) return 0;
    base += 5;
    if (*base < '0' || *base > '9') return 0;
    ++base;
    if (*base >= '0' && *base <= '9') ++base;
    return !strcasecmp(base,".asf");
}
static void nb_music_read(uint32_t h, unsigned bytes) {
    hfile *f = (hfile *)hle_handle_obj(h, HLE_H_FILE);
    if (f && f->music && bytes) nb_mix_read(0,bytes);
}'''),
        ('static uint32_t new_file(int fd) {', 'static uint32_t new_file(int fd, const char *path) {'),
        ('    f->fd = fd;', '    f->fd = fd; f->music = nb_music_name(path);'),
        ('    if (!h) { close(fd); free(f); return INVALID_HANDLE; }',
         '    if (!h) { close(fd); free(f); return INVALID_HANDLE; }\n    if (f->music) nb_mix_read(1,0);'),
        ('RET(new_file(fd), 7);', 'RET(new_file(fd, path), 7);'),
        ('return new_file(fd);', 'return new_file(fd, path);'),
        ('    if (pr) *pr = got;', '    if (pr) *pr = got;\n    nb_music_read(A32(0),got);'),
        ('    ssize_t r = read(fd, APTR(1), A32(2));',
         '    ssize_t r = read(fd, APTR(1), A32(2));\n    if (r > 0) nb_music_read(A32(0),(unsigned)r);'),
    ])
    adapt(out, 'dsound.c', [
        ('#define OUT_RATE 44100', '#define OUT_RATE 44100\n' + (HERE / 'counters.h').read_text()
         + '\n' + (HERE / 'stream.h').read_text()),
        ('    int playing, looping, primary;', '    int playing, looping, primary;\n    nb_ring refill;'),
        ('    if (!b->playing) b->mixed = 0;', '    if (!b->playing) { b->mixed = 0; b->refill=(nb_ring){0}; }'),
        ('    b->pos = (double)((A32(1)', '    b->refill=(nb_ring){0};\n    b->pos = (double)((A32(1)'),
        ('            acc[2 * f] += l * b->gl;', '''            if (b->looping && b->refill.refills>=8) {
                float gain=nb_stream_gain(&b->refill,step,b->rate);
                l*=gain;
                r*=gain;
            }
            acc[2 * f] += l * b->gl;'''),
        ('    int frames = len / 4;', '    unsigned voices = 0;\n    int frames = len / 4;'),
        ('        uint32_t nframes = b->bytes / (uint32_t)b->block;',
         '        ++voices;\n        uint32_t nframes = b->bytes / (uint32_t)b->block;'),
        ('    }\n}\n\n#ifdef __EMSCRIPTEN__',
         '    }\n    nb_mix_fade(out,frames);\n    nb_mix_count(voices, stream, 4u*(unsigned)frames);\n}\n\n#ifdef __EMSCRIPTEN__'),
        ('if (b->looping) { b->pos -= nframes;',
         'if (b->looping) { atomic_fetch_add_explicit(&nb_wraps,1,memory_order_relaxed); b->pos -= nframes;'),
        ('static void b_Unlock(void) { RET(DS_OK, 5); }',
         '''static void b_Unlock(void) {
    dsbuf *b=buf_of(A32(0));
    if (b && !b->primary) {
        uint32_t offset=A32(1)-hle_va(b->data);
        uint64_t size=(uint64_t)A32(2)+A32(4);
        pthread_mutex_lock(&g_mix);
        if (b->playing && b->looping && size<=b->bytes)
            nb_refill(&b->refill,b->bytes,offset,(uint32_t)size,b->block,b->pos,b->rate);
        pthread_mutex_unlock(&g_mix);
        atomic_fetch_add_explicit(&nb_writes,1,memory_order_relaxed);
    }
    RET(DS_OK, 5);
}'''),
        ('    if (b->bytes) play %= b->bytes;',
         '    nb_mix_report();\n    if (b->bytes) play %= b->bytes;'),
        ('    b->playing = 1, b->looping = (A32(3) & DSBPLAY_LOOPING) != 0;',
         '    b->playing = 1, b->looping = (A32(3) & DSBPLAY_LOOPING) != 0;\n'
         '    if (!b->primary) atomic_fetch_add_explicit(&nb_plays, 1, memory_order_relaxed);'),
        ('    SDL_PauseAudioDevice(g_dev, 0);',
         '    SDL_PauseAudioDevice(g_dev, 0);\n'
         '    __android_log_print(ANDROID_LOG_INFO, "NativeBridge", "mixer driver=%s rate=%d channels=%u", '
         'SDL_GetCurrentAudioDriver(), have.freq, (unsigned)have.channels);'),
    ])


if __name__ == '__main__':
    main(Path(sys.argv[1]))
