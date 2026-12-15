"""Create offline-only copies of POSIX HLE translation units. No upstream changes."""
from pathlib import Path
import sys
src=Path(__file__).resolve().parents[1]/'out/upstream/pcrecomp-main/runtime/win32hle'
dest=Path(sys.argv[1])
dest.mkdir(exist_ok=True,parents=True)
def write(name, edits):
    s=(src/name).read_text()
    for a,b in edits:
        if s.count(a)!=1: raise SystemExit('Unexpected upstream '+name+' at '+a)
        s=s.replace(a,b)
    (dest/name).write_text(s)
# Use the network-unavailable implementation already in this source.
write('wsock32.c',[('#ifdef _WIN32','#if 1 /* offline */')])
# No host drive, no unanchored '..', no host paths for unmapped drives.
write('hle_path.c', [
    ("return i == 'z' - 'a' ? \"\" : NULL;",'return NULL;'),
    ('    const char *anchor = NULL;', '''    const char *anchor = drive_root(2);
    if (!anchor || strlen(anchor) + 2 >= n) return 0;
    if (!getcwd(out,n) || !at_or_under(out,anchor)) snprintf(out, n, "%s", anchor);'''),
    ('        if (!root) return 0;', '''        if (!root) { out[0] = 0; return 0; }'''),
])
write('module.c', [('    "kernel32", "user32",','    "win2khook", "kernel32", "user32",')])

# Stop polling idle worker events every 200 us. Keep hooks, timed waits,
# multi-object waits and all non-event handles on the upstream path.
write('kernel32.c', [
    ('typedef struct { int manual, signaled; } hevent;',
     (Path(__file__).parent/'wait/event.h').read_text()),
    ('hle_handle_set_closer(HLE_H_EVENT, free_obj)',
     'hle_handle_set_closer(HLE_H_EVENT, nb_close_event)'),
    ('if (e) e->signaled = 1; }', 'if (e) nb_signal_event(e); }'),
    ('if (e) e->signaled = 1; RET(', 'if (e) nb_signal_event(e); RET('),
    ('        hle_block_begin();\n        usleep(timeout == 0 ? 0 : 200);',
     '''        if (n == 1 && !all && timeout == INFINITE && !hle_wait_hook) {
            hevent *e = hle_handle_obj(h[0], HLE_H_EVENT);
            if (e) {
                nb_park_event(e);
                return WAIT_OBJECT_0;
            }
        }
        hle_block_begin();
        usleep(timeout == 0 ? 0 : 200);'''),
])

# hle_yield and its block helpers are in the same translation unit, so
# --wrap misses these internal handovers (inlined in the release build).
write('host_lite.c', [
    ('    hle_dbg_yields++;', '''    hle_dbg_yields++;
#ifdef __ANDROID__
    extern uint64_t nb_yield_begin(void);
    extern void nb_yield_end(uint64_t);
    uint64_t stamp = nb_yield_begin();
#endif'''),
    ('    hle_block_end();\n}', '''    hle_block_end();
#ifdef __ANDROID__
    nb_yield_end(stamp);
#endif
}'''),
])
