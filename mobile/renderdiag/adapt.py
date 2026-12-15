#!/usr/bin/env python3
"""Align a generated mobile D3D8 adapter with DXVK 2.6.1's LockImage."""
import sys
from pathlib import Path


def adapt(src):
    def replace(old, new):
        nonlocal src
        if src.count(old) != 1:
            raise ValueError("Check D3D8 source around " + old.splitlines()[0])
        src = src.replace(old, new, 1)

    replace('/* A format\'s unit of storage:', '''_Static_assert(sizeof(RECT) == 16 && sizeof(D3DBOX) == 24, "guest lock bounds");
_Static_assert(sizeof(D3DSURFACE_DESC) == 32 && sizeof(D3DVOLUME_DESC) == 32, "guest descriptors");
_Static_assert(offsetof(D3DLOCKED_RECT, pBits) == 8 && offsetof(D3DLOCKED_BOX, pBits) == 8,
               "native 64-bit lock pointers");

/* A format's unit of storage:''')
    replace('void *bits, uint32_t pitch, uint32_t slice_pitch, uint32_t flags) {',
            '''void *bits, uint32_t pitch, uint32_t slice_pitch, uint32_t flags,
                           uint32_t pool, uint32_t usage, uint32_t x, uint32_t y, int whole) {''')
    replace('    unit_of(format, &bw, &bh, &n);', '''    unit_of(format, &bw, &bh, &n);
    /* Match D3D9DeviceEx::LockImage. A guest DISCARD may be ignored by
     * DXVK. In that case the initial contents must survive a partial edit. */
    uint32_t requested = flags;
    if (!whole || pool != D3DPOOL_DEFAULT || (flags & D3DLOCK_NOOVERWRITE))
        flags &= ~D3DLOCK_DISCARD;
    if (usage & D3DUSAGE_WRITEONLY) flags &= ~D3DLOCK_READONLY;
#ifdef __ANDROID__
    /* Log the first example of each lock type. Only metadata, no pixels. */
    static uint64_t lock_types[48];
    static unsigned count;
    uint64_t key = ((uint64_t)format << 32) | (pool << 24) | (whole << 20) | requested;
    unsigned i = 0;
    while (i < count && lock_types[i] != key) i++;
    if (i == count && count < 48) {
        lock_types[count++] = key;
        __android_log_print(ANDROID_LOG_INFO, "NativeBridge",
            "D3D lock fmt=%08x %ux%u pitch=%u pool=%u flags=%x->%x whole=%d frame=%u",
            format, w, h, pitch, pool, requested, flags, whole, hp2_frames);
    }
#else
    (void)requested;
#endif
    /* CalcImageLockOffset rounds the start down to a block boundary.
     * Include every block touched by an unaligned managed subrectangle. */
    w += x % bw;
    h += y % bh;''')
    replace('lk->pBits, (uint32_t)lk->Pitch, 0, flags);',
            '''lk->pBits, (uint32_t)lk->Pitch, 0, flags,
                             s->Pool, s->Usage, r ? r->left : 0, r ? r->top : 0,
                             !r || (!r->left && !r->top && w == s->Width && h == s->Height));''')
    replace('(uint32_t)lk->SlicePitch, flags);',
            '''(uint32_t)lk->SlicePitch, flags, v->Pool, v->Usage,
                             b ? b->Left : 0, b ? b->Top : 0,
                             !b || (!b->Left && !b->Top && !b->Front &&
                                 b->Right == v->Width && b->Bottom == v->Height && b->Back == v->Depth));''')
    # Android discards the C runtime's stderr in this app. Keep the same
    # per-method limit as the existing diagnostic, and omit guest pointers.
    replace('        fprintf(stderr, "[d3d8] %s:', '''#ifdef __ANDROID__
        __android_log_print(ANDROID_LOG_WARN, "NativeBridge", "D3D %s hr=%08x frame=%u", name, hr, hp2_frames);
#else
        fprintf(stderr, "[d3d8] %s:''')
    replace('A32(7), MEM32(g_esp));', 'A32(7), MEM32(g_esp));\n#endif')
    return src


if __name__ == "__main__":
    path = Path(sys.argv[1])
    if path.resolve() == Path("hp2/d3d8.c").resolve():
        raise SystemExit("Pass the generated adapter, not the shared source")
    path.write_text(adapt(path.read_text()))
