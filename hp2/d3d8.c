/*
 * d3d8.c - Direct3D 8 for the translated game.
 *
 * The game holds 32-bit pointers to COM objects and reads their vtables
 * itself; the host's Direct3D (DXVK) hands out 64-bit ones. So each host
 * object the game sees has a small object in guest memory: a vtable of shims,
 * then the host's pointer. Most shims are written by gen_d3d8.py: they convert
 * interface pointers and pass the rest through, because every structure
 * without a pointer in it has the same layout on both sides.
 *
 * What is here is the rest: object identity, the creation parameters (a window
 * handle is 64 bits wide on the host), the mode list, Present, and locks. A
 * locked resource's memory is the host's, outside the guest's 4 GB, so the
 * game writes to a copy that is carried over at Unlock.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "d3d8_c.h"
#include "win32hle.h"
#include "hp2.h"

IDirect3D8 *(*hp2_direct3d_create)(uint32_t version);
void *hp2_window;
void (*hp2_before_present)(IDirect3DDevice8 *device);
void (*hp2_frame_hook)(void);
uint32_t hp2_frames;
int (*hp2_present_rect)(int32_t rect[4]);
static const hp2_mode g_default_modes[] = { { 1024, 768 }, { 640, 480 }, { 800, 600 }, { 1280, 960 }, { 0, 0 } };
const hp2_mode *hp2_modes = g_default_modes;

enum { D3D8 = 1, DEVICE, SWAPCHAIN, SURFACE, TEXTURE, CUBE, VOLUMETEX, VOLUME, VERTEXBUF, INDEXBUF, KINDS };

/* A lock's memory, kept with its object. */
typedef struct lock {
    struct lock *next;
    uint32_t sub;                           /* a texture's level, plus 32 times a cube's face */
    uint32_t va, cap;                       /* the game's copy */
    uint8_t *host;                          /* the host's memory while locked; a buffer's at its offset 0 */
    uint32_t row, rows, pitch, slices, slice_pitch;
    uint32_t held, lo, hi;                  /* buffers: nested locks, and the range they cover */
    uint32_t uses;
    int      read_only;
} lock_t;

typedef struct {
    uint32_t vtable, refs;                  /* the references the game holds */
    void    *host;
    lock_t  *locks;
    uint32_t kind, next, bytes;             /* next: in g_map's chain; bytes: a buffer's size */
    uint32_t stream_vb;                     /* uses the trailing padding on 64-bit hosts */
} obj_t;

#define OBJ(va) ((obj_t *)hle_ptr(va))
static void *host_of(uint32_t va) { return va ? OBJ(va)->host : NULL; }
static float as_float(uint32_t bits) { float f; memcpy(&f, &bits, 4); return f; }

/* A call the host refused: worth a line, the first few times (HP2_D3DFAIL: every time). */
static void failed(const char *name, uint32_t hr) {
    static struct { const char *name; int n; } seen[64];
    static int most;
    int i = 0;
    if (!most) most = getenv("HP2_D3DFAIL") ? 1 << 30 : 3;
    while (i < 64 && seen[i].name && seen[i].name != name) i++;
    if (i < 64) seen[i].name = name;
    if (i < 64 && seen[i].n++ < most)
        fprintf(stderr, "[d3d8] %s: %08X (%X, %X, %X, %X, %X, %X, %X), from %08X\n", name, hr,
                A32(1), A32(2), A32(3), A32(4), A32(5), A32(6), A32(7), MEM32(g_esp));
}

/* ---- identity ---- */
#define BUCKETS 4096u
static uint32_t g_map[BUCKETS], g_vtable[KINDS];
static uint32_t *bucket(const void *host) {
    uintptr_t h = (uintptr_t)host >> 4;
    return &g_map[(h ^ h >> 12) & (BUCKETS - 1)];
}

/* The guest object for a host one, with one more reference: the one the host's
 * method just gave. */
static uint32_t wrap(void *host, uint32_t kind) {
    if (!host) return 0;
    uint32_t *head = bucket(host);
    for (uint32_t va = *head; va; va = OBJ(va)->next)
        if (OBJ(va)->host == host && OBJ(va)->kind == kind) { OBJ(va)->refs++; return va; }
    obj_t *o = (obj_t *)hle_alloc(sizeof *o);
    o->vtable = g_vtable[kind], o->refs = 1, o->host = host, o->kind = kind, o->next = *head;
    if (kind == VERTEXBUF) {
        D3DVERTEXBUFFER_DESC d;
        if (SUCCEEDED(((IDirect3DVertexBuffer8 *)host)->lpVtbl->GetDesc(host, &d))) {
            o->bytes = d.Size;
            o->stream_vb = d.Pool == D3DPOOL_DEFAULT && d.Usage == (D3DUSAGE_DYNAMIC | D3DUSAGE_WRITEONLY);
        }
    } else if (kind == INDEXBUF) {
        D3DINDEXBUFFER_DESC d;
        if (SUCCEEDED(((IDirect3DIndexBuffer8 *)host)->lpVtbl->GetDesc(host, &d))) o->bytes = d.Size;
    }
    return *head = hle_va(o);
}
static uint32_t wrap_IDirect3D8(IDirect3D8 *p)                         { return wrap(p, D3D8); }
static uint32_t wrap_IDirect3DDevice8(IDirect3DDevice8 *p)             { return wrap(p, DEVICE); }
static uint32_t wrap_IDirect3DSurface8(IDirect3DSurface8 *p)           { return wrap(p, SURFACE); }
static uint32_t wrap_IDirect3DTexture8(IDirect3DTexture8 *p)           { return wrap(p, TEXTURE); }
static uint32_t wrap_IDirect3DCubeTexture8(IDirect3DCubeTexture8 *p)   { return wrap(p, CUBE); }
static uint32_t wrap_IDirect3DVolumeTexture8(IDirect3DVolumeTexture8 *p) { return wrap(p, VOLUMETEX); }
static uint32_t wrap_IDirect3DVolume8(IDirect3DVolume8 *p)             { return wrap(p, VOLUME); }
static uint32_t wrap_IDirect3DVertexBuffer8(IDirect3DVertexBuffer8 *p) { return wrap(p, VERTEXBUF); }
static uint32_t wrap_IDirect3DIndexBuffer8(IDirect3DIndexBuffer8 *p)   { return wrap(p, INDEXBUF); }
static uint32_t wrap_IDirect3DBaseTexture8(IDirect3DBaseTexture8 *p) {
    if (!p) return 0;
    D3DRESOURCETYPE t = p->lpVtbl->GetType(p);
    return wrap(p, t == D3DRTYPE_CUBETEXTURE ? CUBE : t == D3DRTYPE_VOLUMETEXTURE ? VOLUMETEX : TEXTURE);
}

/* QueryInterface and GetContainer name what they want by its id. */
static uint32_t wrap_by_id(void *p, const GUID *id, uint32_t self_kind) {
    static const struct { const GUID *id; uint32_t kind; } ids[] = {
        { &IID_IDirect3D8, D3D8 }, { &IID_IDirect3DDevice8, DEVICE }, { &IID_IDirect3DSwapChain8, SWAPCHAIN },
        { &IID_IDirect3DSurface8, SURFACE }, { &IID_IDirect3DTexture8, TEXTURE }, { &IID_IDirect3DCubeTexture8, CUBE },
        { &IID_IDirect3DVolumeTexture8, VOLUMETEX }, { &IID_IDirect3DVolume8, VOLUME },
        { &IID_IDirect3DVertexBuffer8, VERTEXBUF }, { &IID_IDirect3DIndexBuffer8, INDEXBUF } };
    if (!p) return 0;
    if (!memcmp(id, &IID_IDirect3DBaseTexture8, sizeof *id)) return wrap_IDirect3DBaseTexture8(p);
    for (size_t i = 0; i < sizeof ids / sizeof *ids; i++)
        if (!memcmp(id, ids[i].id, sizeof *id)) return wrap(p, ids[i].kind);
    return wrap(p, self_kind);                                  /* IUnknown, IDirect3DResource8 */
}

static void drop_locks(obj_t *o) {
    for (lock_t *l = o->locks, *n; l; l = n) {
        n = l->next;
        if (l->va) hle_free(hle_ptr(l->va));
        free(l);
    }
    o->locks = NULL;
}
static void object_QueryInterface(void) {                       /* (this, iid, &out) */
    obj_t *o = OBJ(A32(0));
    void *p = NULL;
    const GUID *id = (const GUID *)APTR(1);
    HRESULT hr = ((IUnknown *)o->host)->lpVtbl->QueryInterface(o->host, id, &p);
    if (A32(2)) MEM32(A32(2)) = SUCCEEDED(hr) ? wrap_by_id(p, id, o->kind) : 0;
    RET(hr, 3);
}
static void object_AddRef(void) {
    obj_t *o = OBJ(A32(0));
    o->refs++;
    RET(((IUnknown *)o->host)->lpVtbl->AddRef(o->host), 1);
}
static void object_Release(void) {
    uint32_t va = A32(0);
    obj_t *o = OBJ(va);
    ULONG left = ((IUnknown *)o->host)->lpVtbl->Release(o->host);
    if (--o->refs == 0) {                                       /* the game cannot reach it any more */
        uint32_t *at = bucket(o->host);
        while (*at && *at != va) at = &OBJ(*at)->next;
        if (*at) *at = o->next;
        drop_locks(o);
        hle_free(o);
    }
    RET(left, 1);
}
static void object_GetContainer(void) {                         /* (this, iid, &out): surfaces and volumes */
    obj_t *o = OBJ(A32(0));
    void *p = NULL;
    const GUID *id = (const GUID *)APTR(1);
    HRESULT hr = o->kind == VOLUME ? ((IDirect3DVolume8 *)o->host)->lpVtbl->GetContainer(o->host, id, &p)
                                   : ((IDirect3DSurface8 *)o->host)->lpVtbl->GetContainer(o->host, id, &p);
    if (A32(2)) MEM32(A32(2)) = SUCCEEDED(hr) ? wrap_by_id(p, id, TEXTURE) : 0;
    RET(hr, 3);
}

/* ---- locks ---- */
static lock_t *lock_of(obj_t *o, uint32_t sub) {
    for (lock_t *l = o->locks; l; l = l->next)
        if (l->sub == sub) return l;
    lock_t *l = (lock_t *)calloc(1, sizeof *l);
    l->sub = sub, l->next = o->locks, o->locks = l;
    return l;
}
static void lock_room(lock_t *l, uint32_t n) {
    if (l->va && l->cap >= n) return;
    if (l->va) hle_free(hle_ptr(l->va));
    l->va = hle_va(hle_alloc(n)), l->cap = n;
}

/* A buffer's copy covers all of it and stays: everything the game writes goes
 * through it, so it always holds what the host's buffer does and Lock has
 * nothing to fetch. Unlock carries the locked range over. */
static void buffer_lock(void) {                                 /* (this, offset, size, &data, flags) */
    obj_t *o = OBJ(A32(0));
    uint32_t at = A32(1), n = A32(2), flags = A32(4);
    BYTE *p = NULL;
    HRESULT hr;
    if (o->kind == VERTEXBUF) {
        IDirect3DVertexBuffer8 *vb = o->host;
        /* Only the host allocation changes. The guest still edits the same
         * persistent mirror, and Unlock copies every byte of this range,
         * even if the game only edited a few vertices. Let DXVK keep the
         * old slice alive for in-flight draws instead of draining the CS. */
        int rename = o->stream_vb && !flags && !at && n && n == o->bytes &&
                     (!o->locks || !o->locks->held);
        int retry = 0;
#ifdef HP2_VB_METER
        uint64_t start = nb_vb_begin();
#endif
        hr = vb->lpVtbl->Lock(vb, at, n, &p, rename ? D3DLOCK_DISCARD : flags);
        if (rename && FAILED(hr)) {
            o->stream_vb = 0;
            p = NULL;
            retry = 1;
            hr = vb->lpVtbl->Lock(vb, at, n, &p, flags);
        }
#ifdef HP2_VB_METER
        int discarded = rename && !retry && SUCCEEDED(hr) && p;
        nb_vb_end(start, discarded, retry, discarded ? n : 0);
#else
        (void)retry;
#endif
    } else {
        hr = ((IDirect3DIndexBuffer8 *)o->host)->lpVtbl->Lock(o->host, at, n, &p, flags);
    }
    if (FAILED(hr) || !p) {
        failed("buffer Lock", hr);
        if (A32(3)) MEM32(A32(3)) = 0;
        RET(hr, 5);
    }
    lock_t *l = lock_of(o, 0);
    lock_room(l, o->bytes);
    uint32_t end = n && n <= o->bytes - at ? at + n : o->bytes;
    if (!l->held++) l->lo = at, l->hi = end, l->read_only = 1;
    if (at < l->lo) l->lo = at;
    if (end > l->hi) l->hi = end;
    if (!(flags & D3DLOCK_READONLY)) l->read_only = 0;
    l->host = p - at;
    MEM32(A32(3)) = l->va + at;
    RET(hr, 5);
}
static void buffer_unlock(void) {
    obj_t *o = OBJ(A32(0));
    lock_t *l = lock_of(o, 0);
    if (l->held) {
        if (!l->read_only) memcpy(l->host + l->lo, (uint8_t *)hle_ptr(l->va) + l->lo, l->hi - l->lo);
        l->held--;
    }
    RET(o->kind == VERTEXBUF ? ((IDirect3DVertexBuffer8 *)o->host)->lpVtbl->Unlock(o->host)
                             : ((IDirect3DIndexBuffer8 *)o->host)->lpVtbl->Unlock(o->host), 1);
}
static void IDirect3DVertexBuffer8_Lock_g(void)   { buffer_lock(); }
static void IDirect3DVertexBuffer8_Unlock_g(void) { buffer_unlock(); }
static void IDirect3DIndexBuffer8_Lock_g(void)    { buffer_lock(); }
static void IDirect3DIndexBuffer8_Unlock_g(void)  { buffer_unlock(); }

/* A format's unit of storage: bw x bh texels in n bytes. */
static void unit_of(uint32_t f, uint32_t *bw, uint32_t *bh, uint32_t *n) {
    *bw = *bh = 1;
    switch (f) {
    case D3DFMT_DXT1: *bw = *bh = 4, *n = 8; return;
    case D3DFMT_DXT2: case D3DFMT_DXT3: case D3DFMT_DXT4: case D3DFMT_DXT5: *bw = *bh = 4, *n = 16; return;
    case D3DFMT_UYVY: case D3DFMT_YUY2: *bw = 2, *n = 4; return;
    case D3DFMT_R8G8B8: *n = 3; return;
    case D3DFMT_R3G3B2: case D3DFMT_A8: case D3DFMT_P8: case D3DFMT_L8: case D3DFMT_A4L4: *n = 1; return;
    case D3DFMT_R5G6B5: case D3DFMT_X1R5G5B5: case D3DFMT_A1R5G5B5: case D3DFMT_A4R4G4B4: case D3DFMT_A8R3G3B2:
    case D3DFMT_X4R4G4B4: case D3DFMT_A8P8: case D3DFMT_A8L8: case D3DFMT_V8U8: case D3DFMT_L6V5U5:
    case D3DFMT_D16_LOCKABLE: case D3DFMT_D16: case D3DFMT_D15S1: *n = 2; return;
    default: *n = 4; return;
    }
}
static void carry(lock_t *l, int to_host) {
    uint8_t *copy = (uint8_t *)hle_ptr(l->va);
    for (uint32_t z = 0; z < l->slices; z++)
        for (uint32_t y = 0; y < l->rows; y++) {
            size_t at = (size_t)z * l->slice_pitch + (size_t)y * l->pitch;
            if (to_host) memcpy(l->host + at, copy + at, l->row); else memcpy(copy + at, l->host + at, l->row);
        }
}
/* An image's copy has the host's pitch. It is fetched at each Lock (the image
 * may have been drawn to or copied into since), and its memory is kept only
 * for an image that is locked again and again. */
static uint32_t image_lock(obj_t *o, uint32_t sub, uint32_t format, uint32_t w, uint32_t h, uint32_t d,
                           void *bits, uint32_t pitch, uint32_t slice_pitch, uint32_t flags) {
    uint32_t bw, bh, n;
    unit_of(format, &bw, &bh, &n);
    lock_t *l = lock_of(o, sub);
    l->host = (uint8_t *)bits, l->pitch = pitch, l->slices = d ? d : 1;
    l->row = (w + bw - 1) / bw * n, l->rows = (h + bh - 1) / bh;
    l->slice_pitch = slice_pitch ? slice_pitch : pitch * l->rows;
    l->read_only = (flags & D3DLOCK_READONLY) != 0;
    l->uses++;
    lock_room(l, l->slice_pitch * l->slices);
    if (!(flags & D3DLOCK_DISCARD)) carry(l, 0);
    return l->va;
}
static void image_unlock(obj_t *o, uint32_t sub) {
    lock_t *l = lock_of(o, sub);
    if (!l->host) return;
    if (!l->read_only) carry(l, 1);
    l->host = NULL;
    if (l->uses < 4) hle_free(hle_ptr(l->va)), l->va = l->cap = 0;
}
static void rect_lock(obj_t *o, uint32_t sub, const D3DSURFACE_DESC *s, const RECT *r, const D3DLOCKED_RECT *lk,
                      uint32_t flags, uint32_t out) {
    uint32_t w = r ? (uint32_t)(r->right - r->left) : s->Width, h = r ? (uint32_t)(r->bottom - r->top) : s->Height;
    uint32_t va = image_lock(o, sub, s->Format, w, h, 1, lk->pBits, (uint32_t)lk->Pitch, 0, flags);
    MEM32(out) = (uint32_t)lk->Pitch, MEM32(out + 4) = va;
}

static void IDirect3DSurface8_LockRect_g(void) {                /* (this, &locked, rect, flags) */
    obj_t *o = OBJ(A32(0));
    IDirect3DSurface8 *s = (IDirect3DSurface8 *)o->host;
    D3DLOCKED_RECT lk = { 0, NULL };
    D3DSURFACE_DESC d;
    HRESULT hr = s->lpVtbl->LockRect(s, &lk, (const RECT *)APTR(2), A32(3));
    if (FAILED(hr)) { failed("IDirect3DSurface8::LockRect", hr); RET(hr, 4); }
    s->lpVtbl->GetDesc(s, &d);
    rect_lock(o, 0, &d, (const RECT *)APTR(2), &lk, A32(3), A32(1));
    RET(hr, 4);
}
static void IDirect3DSurface8_UnlockRect_g(void) {
    obj_t *o = OBJ(A32(0));
    image_unlock(o, 0);
    RET(((IDirect3DSurface8 *)o->host)->lpVtbl->UnlockRect(o->host), 1);
}
static void IDirect3DTexture8_LockRect_g(void) {                /* (this, level, &locked, rect, flags) */
    obj_t *o = OBJ(A32(0));
    IDirect3DTexture8 *t = (IDirect3DTexture8 *)o->host;
    D3DLOCKED_RECT lk = { 0, NULL };
    D3DSURFACE_DESC d;
    HRESULT hr = t->lpVtbl->LockRect(t, A32(1), &lk, (const RECT *)APTR(3), A32(4));
    if (FAILED(hr)) { failed("IDirect3DTexture8::LockRect", hr); RET(hr, 5); }
    t->lpVtbl->GetLevelDesc(t, A32(1), &d);
    rect_lock(o, A32(1), &d, (const RECT *)APTR(3), &lk, A32(4), A32(2));
    RET(hr, 5);
}
static void IDirect3DTexture8_UnlockRect_g(void) {              /* (this, level) */
    obj_t *o = OBJ(A32(0));
    image_unlock(o, A32(1));
    RET(((IDirect3DTexture8 *)o->host)->lpVtbl->UnlockRect(o->host, A32(1)), 2);
}
static void IDirect3DCubeTexture8_LockRect_g(void) {            /* (this, face, level, &locked, rect, flags) */
    obj_t *o = OBJ(A32(0));
    IDirect3DCubeTexture8 *t = (IDirect3DCubeTexture8 *)o->host;
    D3DLOCKED_RECT lk = { 0, NULL };
    D3DSURFACE_DESC d;
    HRESULT hr = t->lpVtbl->LockRect(t, (D3DCUBEMAP_FACES)A32(1), A32(2), &lk, (const RECT *)APTR(4), A32(5));
    if (FAILED(hr)) { failed("IDirect3DCubeTexture8::LockRect", hr); RET(hr, 6); }
    t->lpVtbl->GetLevelDesc(t, A32(2), &d);
    rect_lock(o, A32(1) * 32 + A32(2), &d, (const RECT *)APTR(4), &lk, A32(5), A32(3));
    RET(hr, 6);
}
static void IDirect3DCubeTexture8_UnlockRect_g(void) {          /* (this, face, level) */
    obj_t *o = OBJ(A32(0));
    image_unlock(o, A32(1) * 32 + A32(2));
    RET(((IDirect3DCubeTexture8 *)o->host)->lpVtbl->UnlockRect(o->host, (D3DCUBEMAP_FACES)A32(1), A32(2)), 3);
}
static void box_lock(obj_t *o, uint32_t sub, const D3DVOLUME_DESC *v, const D3DBOX *b, const D3DLOCKED_BOX *lk,
                     uint32_t flags, uint32_t out) {
    uint32_t va = image_lock(o, sub, v->Format, b ? b->Right - b->Left : v->Width, b ? b->Bottom - b->Top : v->Height,
                             b ? b->Back - b->Front : v->Depth, lk->pBits, (uint32_t)lk->RowPitch,
                             (uint32_t)lk->SlicePitch, flags);
    MEM32(out) = (uint32_t)lk->RowPitch, MEM32(out + 4) = (uint32_t)lk->SlicePitch, MEM32(out + 8) = va;
}
static void IDirect3DVolume8_LockBox_g(void) {                  /* (this, &locked, box, flags) */
    obj_t *o = OBJ(A32(0));
    IDirect3DVolume8 *v = (IDirect3DVolume8 *)o->host;
    D3DLOCKED_BOX lk = { 0, 0, NULL };
    D3DVOLUME_DESC d;
    HRESULT hr = v->lpVtbl->LockBox(v, &lk, (const D3DBOX *)APTR(2), A32(3));
    if (FAILED(hr)) { failed("IDirect3DVolume8::LockBox", hr); RET(hr, 4); }
    v->lpVtbl->GetDesc(v, &d);
    box_lock(o, 0, &d, (const D3DBOX *)APTR(2), &lk, A32(3), A32(1));
    RET(hr, 4);
}
static void IDirect3DVolume8_UnlockBox_g(void) {
    obj_t *o = OBJ(A32(0));
    image_unlock(o, 0);
    RET(((IDirect3DVolume8 *)o->host)->lpVtbl->UnlockBox(o->host), 1);
}
static void IDirect3DVolumeTexture8_LockBox_g(void) {           /* (this, level, &locked, box, flags) */
    obj_t *o = OBJ(A32(0));
    IDirect3DVolumeTexture8 *t = (IDirect3DVolumeTexture8 *)o->host;
    D3DLOCKED_BOX lk = { 0, 0, NULL };
    D3DVOLUME_DESC d;
    HRESULT hr = t->lpVtbl->LockBox(t, A32(1), &lk, (const D3DBOX *)APTR(3), A32(4));
    if (FAILED(hr)) { failed("IDirect3DVolumeTexture8::LockBox", hr); RET(hr, 5); }
    t->lpVtbl->GetLevelDesc(t, A32(1), &d);
    box_lock(o, A32(1), &d, (const D3DBOX *)APTR(3), &lk, A32(4), A32(2));
    RET(hr, 5);
}
static void IDirect3DVolumeTexture8_UnlockBox_g(void) {         /* (this, level) */
    obj_t *o = OBJ(A32(0));
    image_unlock(o, A32(1));
    RET(((IDirect3DVolumeTexture8 *)o->host)->lpVtbl->UnlockBox(o->host, A32(1)), 2);
}

/* ---- modes and devices ---- */
static const uint32_t g_formats[] = { D3DFMT_X8R8G8B8, D3DFMT_R5G6B5 };
static uint32_t mode_count(void) {
    uint32_t n = 0;
    while (hp2_modes[n].width) n++;
    return n;
}
static void put_mode(uint32_t out, uint32_t w, uint32_t h, uint32_t format) {
    MEM32(out) = w, MEM32(out + 4) = h, MEM32(out + 8) = 60, MEM32(out + 12) = format;
}
static void IDirect3D8_GetAdapterModeCount_g(void) {            /* (this, adapter) */
    RET(mode_count() * 2, 2);
}
static void IDirect3D8_EnumAdapterModes_g(void) {               /* (this, adapter, mode, &out) */
    uint32_t n = mode_count(), i = A32(2);
    if (i >= n * 2) RET(D3DERR_INVALIDCALL, 4);
    put_mode(A32(3), hp2_modes[i % n].width, hp2_modes[i % n].height, g_formats[i / n]);
    RET(D3D_OK, 4);
}
/* What the display shows: the desktop, or a full-screen device's mode. A
 * display has no alpha, so a back buffer's format loses its own. */
static struct { uint32_t width, height, format; } g_display;
static void display(uint32_t out) {
    if (g_display.width) put_mode(out, g_display.width, g_display.height, g_display.format);
    else put_mode(out, hp2_modes[0].width, hp2_modes[0].height, D3DFMT_X8R8G8B8);
}
static void IDirect3D8_GetAdapterDisplayMode_g(void) { display(A32(2)); RET(D3D_OK, 3); }       /* (this, adapter, &out) */
static void IDirect3D8_CheckDeviceType_g(void) {                /* (this, adapter, type, display, back buffer, windowed) */
    IDirect3D8 *d = (IDirect3D8 *)host_of(A32(0));
    RET(d->lpVtbl->CheckDeviceType(d, A32(1), (D3DDEVTYPE)A32(2), (D3DFORMAT)A32(3), (D3DFORMAT)A32(4), TRUE), 6);
}
static void IDirect3D8_GetAdapterIdentifier_g(void) {           /* (this, adapter, flags, &out) */
    /* 1068 bytes to a 32-bit program, 4 more of padding to this one */
    IDirect3D8 *d = (IDirect3D8 *)host_of(A32(0));
    D3DADAPTER_IDENTIFIER8 id;
    memset(&id, 0, sizeof id);
    HRESULT hr = d->lpVtbl->GetAdapterIdentifier(d, A32(1), A32(2), &id);
    if (SUCCEEDED(hr)) memcpy(APTR(3), &id, offsetof(D3DADAPTER_IDENTIFIER8, WHQLLevel) + 4);
    RET(hr, 4);
}

static struct { uint32_t adapter, type, focus, behaviour; } g_made;

/* D3DPRESENT_PARAMETERS: 13 words to the game, a wider window handle here. The
 * game's full screen is the host's window, whatever its size, so to the host
 * every swap chain is windowed. */
static void host_params(D3DPRESENT_PARAMETERS *p, uint32_t va) {
    memset(p, 0, sizeof *p);
    p->BackBufferWidth = MEM32(va), p->BackBufferHeight = MEM32(va + 4);
    p->BackBufferFormat = (D3DFORMAT)MEM32(va + 8), p->BackBufferCount = MEM32(va + 12);
    p->MultiSampleType = (D3DMULTISAMPLE_TYPE)MEM32(va + 16), p->SwapEffect = (D3DSWAPEFFECT)MEM32(va + 20);
    p->hDeviceWindow = hp2_window, p->Windowed = TRUE;
    p->EnableAutoDepthStencil = (WINBOOL)MEM32(va + 32), p->AutoDepthStencilFormat = (D3DFORMAT)MEM32(va + 36);
    p->Flags = MEM32(va + 40);
    if (!p->BackBufferWidth) p->BackBufferWidth = hp2_modes[0].width;
    if (!p->BackBufferHeight) p->BackBufferHeight = hp2_modes[0].height;
    if (p->BackBufferFormat == D3DFMT_UNKNOWN) p->BackBufferFormat = D3DFMT_X8R8G8B8;
    if (!p->BackBufferCount) p->BackBufferCount = 1;
    fprintf(stderr, "[d3d8] %ux%u format %u, %u back buffer(s), %s, swap effect %u, depth %u format %u, flags %X, "
            "interval %X\n", p->BackBufferWidth, p->BackBufferHeight, (unsigned)p->BackBufferFormat,
            p->BackBufferCount, MEM32(va + 28) ? "window" : "full screen", (unsigned)p->SwapEffect,
            (unsigned)p->EnableAutoDepthStencil, (unsigned)p->AutoDepthStencilFormat, (unsigned)p->Flags, MEM32(va + 48));
}
static void made(const D3DPRESENT_PARAMETERS *p, uint32_t va) {
    MEM32(va) = p->BackBufferWidth, MEM32(va + 4) = p->BackBufferHeight;
    MEM32(va + 8) = p->BackBufferFormat, MEM32(va + 12) = p->BackBufferCount;
    if (MEM32(va + 28)) {                                       /* a window leaves the desktop as it is */
        g_display.width = 0;
    } else {
        g_display.width = p->BackBufferWidth, g_display.height = p->BackBufferHeight;
        g_display.format = p->BackBufferFormat == D3DFMT_A8R8G8B8 ? D3DFMT_X8R8G8B8
                         : p->BackBufferFormat == D3DFMT_A1R5G5B5 ? D3DFMT_X1R5G5B5 : p->BackBufferFormat;
    }
    hle_set_screen_size((int)p->BackBufferWidth, (int)p->BackBufferHeight);
}
static void IDirect3D8_CreateDevice_g(void) {                   /* (this, adapter, type, focus, behaviour, &params, &out) */
    IDirect3D8 *d = (IDirect3D8 *)host_of(A32(0));
    uint32_t params = A32(5), out = A32(6);
    D3DPRESENT_PARAMETERS p;
    IDirect3DDevice8 *dev = NULL;
    host_params(&p, params);
    HRESULT hr = d->lpVtbl->CreateDevice(d, A32(1), (D3DDEVTYPE)A32(2), hp2_window, A32(4), &p, &dev);
    if (FAILED(hr)) { failed("IDirect3D8::CreateDevice", hr); MEM32(out) = 0; RET(hr, 7); }
    g_made.adapter = A32(1), g_made.type = A32(2), g_made.focus = A32(3), g_made.behaviour = A32(4);
    made(&p, params);
    MEM32(out) = wrap(dev, DEVICE);
    RET(hr, 7);
}
static void IDirect3DDevice8_Reset_g(void) {                    /* (this, &params) */
    IDirect3DDevice8 *dev = (IDirect3DDevice8 *)host_of(A32(0));
    D3DPRESENT_PARAMETERS p;
    host_params(&p, A32(1));
    HRESULT hr = dev->lpVtbl->Reset(dev, &p);
    if (FAILED(hr)) { failed("IDirect3DDevice8::Reset", hr); RET(hr, 2); }
    made(&p, A32(1));
    RET(hr, 2);
}
static void IDirect3DDevice8_CreateAdditionalSwapChain_g(void) { /* (this, &params, &out) */
    IDirect3DDevice8 *dev = (IDirect3DDevice8 *)host_of(A32(0));
    D3DPRESENT_PARAMETERS p;
    IDirect3DSwapChain8 *s = NULL;
    host_params(&p, A32(1));
    HRESULT hr = dev->lpVtbl->CreateAdditionalSwapChain(dev, &p, &s);
    if (FAILED(hr)) failed("IDirect3DDevice8::CreateAdditionalSwapChain", hr);
    MEM32(A32(2)) = SUCCEEDED(hr) ? wrap(s, SWAPCHAIN) : 0;
    RET(hr, 3);
}
static void IDirect3DDevice8_GetCreationParameters_g(void) {    /* (this, &out) */
    uint32_t out = A32(1);
    MEM32(out) = g_made.adapter, MEM32(out + 4) = g_made.type, MEM32(out + 8) = g_made.focus;
    MEM32(out + 12) = g_made.behaviour;
    RET(D3D_OK, 2);
}
static void IDirect3DDevice8_GetDisplayMode_g(void) { display(A32(1)); RET(D3D_OK, 2); }         /* (this, &out) */

/* Present waits for the display: other guest threads may run meanwhile. */
static void present(int chain) {                                /* (this, source, destination, window, region) */
    void *host = host_of(A32(0));
    int32_t rect[4];
    const RECT *to = hp2_present_rect && hp2_present_rect(rect) ? (const RECT *)rect : NULL;
    if (hp2_before_present && !chain) hp2_before_present((IDirect3DDevice8 *)host);
    hle_block_begin();
    HRESULT hr = chain ? ((IDirect3DSwapChain8 *)host)->lpVtbl->Present(host, NULL, to, NULL, NULL)
                       : ((IDirect3DDevice8 *)host)->lpVtbl->Present(host, NULL, to, NULL, NULL);
    hle_block_end();
    if (FAILED(hr)) failed("Present", hr);
    hp2_frames++;
    if (hp2_frame_hook) hp2_frame_hook();
    RET(hr, 5);
}
static void IDirect3DDevice8_Present_g(void)    { present(0); }
static void IDirect3DSwapChain8_Present_g(void) { present(1); }

/* The pointer is the host's business: a phone has none. */
static int g_cursor_shown;
static void IDirect3DDevice8_SetCursorProperties_g(void) { RET(D3D_OK, 4); }
static void IDirect3DDevice8_SetCursorPosition_g(void)   { RETV(4); }
static void IDirect3DDevice8_ShowCursor_g(void) {
    int was = g_cursor_shown;
    g_cursor_shown = A32(1) != 0;
    RET(was, 2);
}

const void *(*hp2_vertex_filter)(unsigned, unsigned, const void *, float[4]);
static void IDirect3DDevice8_SetVertexShaderConstant_g(void) {
    IDirect3DDevice8 *self = (IDirect3DDevice8 *)host_of(A32(0));
    unsigned reg = A32(1), count = A32(3);
    const void *data = APTR(2);
    float tmp[4];
    if (hp2_vertex_filter) data = hp2_vertex_filter(reg, count, data, tmp);
    HRESULT hr = self->lpVtbl->SetVertexShaderConstant(self, reg, data, count);
    if (FAILED(hr)) failed("IDirect3DDevice8::SetVertexShaderConstant", hr);
    RET(hr, 4);
}

#include "d3d8_thunks.inc"

static void s_Direct3DCreate8(void) {                           /* (version) */
    IDirect3D8 *d = hp2_direct3d_create ? hp2_direct3d_create(A32(0)) : NULL;
    if (!d) fprintf(stderr, "[d3d8] no Direct3D here\n");
    RET(wrap(d, D3D8), 1);
}

void hp2_d3d8_register(void) {
    static const win32hle_shim entry[] = { { "Direct3DCreate8", s_Direct3DCreate8 }, { 0, 0 } };
    win32hle_register(entry);
    g_vtable[D3D8] = hle_com_vtable(IDirect3D8_shims);
    g_vtable[DEVICE] = hle_com_vtable(IDirect3DDevice8_shims);
    g_vtable[SWAPCHAIN] = hle_com_vtable(IDirect3DSwapChain8_shims);
    g_vtable[SURFACE] = hle_com_vtable(IDirect3DSurface8_shims);
    g_vtable[TEXTURE] = hle_com_vtable(IDirect3DTexture8_shims);
    g_vtable[CUBE] = hle_com_vtable(IDirect3DCubeTexture8_shims);
    g_vtable[VOLUMETEX] = hle_com_vtable(IDirect3DVolumeTexture8_shims);
    g_vtable[VOLUME] = hle_com_vtable(IDirect3DVolume8_shims);
    g_vtable[VERTEXBUF] = hle_com_vtable(IDirect3DVertexBuffer8_shims);
    g_vtable[INDEXBUF] = hle_com_vtable(IDirect3DIndexBuffer8_shims);
}
