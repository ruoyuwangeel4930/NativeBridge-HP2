/*
 * null8.c - a Direct3D 8 that draws nothing.
 *
 * For running the game where there is no Vulkan (a test on the Mac): objects
 * exist, resources have memory that can be locked, state reads back, and the
 * draws are only counted. Methods not written here succeed and do nothing
 * (d3d8_null.inc, from gen_d3d8.py).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "d3d8_c.h"
#include "hp2.h"

uint32_t hp2_null_draws, hp2_null_vertices;

/* Every object is one of these; the vtable says which interface. */
typedef struct node {
    void *vtbl;
    uint32_t refs;
    struct node *device, *parent;               /* parent: the texture a surface belongs to, which counts for it */
    struct node *subs;                          /* a texture's surfaces, faces first */
    uint32_t type, format, usage, pool, w, h, d, levels, faces, bytes, fvf, handles;
    uint8_t *mem;
} node;
#define N(p) ((node *)(p))

static void null_call(const char *name) {
    static int trace = -1;
    if (trace < 0) trace = getenv("HP2_NULLTRACE") != NULL;
    if (trace) fprintf(stderr, "[null8] %s\n", name);
}
static struct {
    node *back, *depth, *target, *target_depth;
    D3DMATRIX transform[512];
    D3DVIEWPORT8 viewport;
    DWORD render[256], stage[8][32], shader;
} g;

#include "d3d8_null.inc"

static uint32_t image_bytes(uint32_t f, uint32_t w, uint32_t h, uint32_t *pitch) {
    if (f == D3DFMT_DXT1 || (f >= D3DFMT_DXT2 && (f & 0xFFFFFF) == (D3DFMT_DXT1 & 0xFFFFFF))) {
        *pitch = (w + 3) / 4 * (f == D3DFMT_DXT1 ? 8 : 16);
        return *pitch * ((h + 3) / 4);
    }
    uint32_t n = 4;
    if (f == D3DFMT_R8G8B8) n = 3;
    if ((f >= D3DFMT_R5G6B5 && f <= D3DFMT_A4R4G4B4) || f == D3DFMT_A8R3G3B2 || f == D3DFMT_X4R4G4B4 || f == D3DFMT_A8P8 ||
        f == D3DFMT_A8L8 || f == D3DFMT_V8U8 || f == D3DFMT_L6V5U5 || f == D3DFMT_D16 || f == D3DFMT_D16_LOCKABLE) n = 2;
    if (f == D3DFMT_R3G3B2 || f == D3DFMT_A8 || f == D3DFMT_P8 || f == D3DFMT_L8 || f == D3DFMT_A4L4) n = 1;
    *pitch = (w * n + 3) & ~3u;
    return *pitch * h;
}
static node *make(void *vtbl, node *device) {
    node *n = (node *)calloc(1, sizeof *n);
    n->vtbl = vtbl, n->refs = 1, n->device = device;
    return n;
}
static ULONG up(void *p) {
    node *n = N(p);
    return n->parent ? up(n->parent) : ++n->refs;
}
static ULONG down(void *p) {
    node *n = N(p);
    if (n->parent) return down(n->parent);
    if (--n->refs) return n->refs;
    if (n->type) {
        for (uint32_t i = 0; n->subs && i < n->levels * n->faces; i++) free(n->subs[i].mem);
        free(n->subs), free(n->mem), free(n);
    }
    return 0;
}
static HRESULT same(void *p, REFIID id, void **out) { (void)id; up(p); *out = p; return D3D_OK; }
static HRESULT device_of(void *p, IDirect3DDevice8 **out) {
    node *n = N(p);
    while (n->parent) n = n->parent;
    up(n->device);
    *out = (IDirect3DDevice8 *)n->device;
    return D3D_OK;
}
#define IDENTITY(I) \
    static HRESULT n_##I##_QueryInterface(I *self, REFIID riid, void **out) { return same(self, riid, out); } \
    static ULONG n_##I##_AddRef(I *self) { return up(self); } \
    static ULONG n_##I##_Release(I *self) { return down(self); }
#define OWNED(I) IDENTITY(I) \
    static HRESULT n_##I##_GetDevice(I *self, IDirect3DDevice8 **out) { return device_of(self, out); }
IDENTITY(IDirect3D8) IDENTITY(IDirect3DDevice8) IDENTITY(IDirect3DSwapChain8)
OWNED(IDirect3DSurface8) OWNED(IDirect3DVolume8) OWNED(IDirect3DTexture8) OWNED(IDirect3DCubeTexture8)
OWNED(IDirect3DVolumeTexture8) OWNED(IDirect3DVertexBuffer8) OWNED(IDirect3DIndexBuffer8)
#define TYPED(I) static D3DRESOURCETYPE n_##I##_GetType(I *self) { return (D3DRESOURCETYPE)N(self)->type; }
TYPED(IDirect3DTexture8) TYPED(IDirect3DCubeTexture8) TYPED(IDirect3DVolumeTexture8) TYPED(IDirect3DVertexBuffer8)
TYPED(IDirect3DIndexBuffer8)

/* ---- images ---- */
static node *image(node *dev, void *vtbl, uint32_t type, uint32_t f, uint32_t w, uint32_t h, uint32_t usage, uint32_t pool) {
    node *n = make(vtbl, dev);
    uint32_t pitch;
    n->type = type, n->format = f, n->w = w, n->h = h, n->d = 1, n->usage = usage, n->pool = pool, n->levels = n->faces = 1;
    n->bytes = image_bytes(f, w, h, &pitch);
    return n;
}
static void surface_desc(const node *n, D3DSURFACE_DESC *d) {
    d->Format = (D3DFORMAT)n->format, d->Type = D3DRTYPE_SURFACE, d->Usage = n->usage, d->Pool = (D3DPOOL)n->pool;
    d->Size = n->bytes, d->MultiSampleType = D3DMULTISAMPLE_NONE, d->Width = n->w, d->Height = n->h;
}
static HRESULT lock_image(node *n, D3DLOCKED_RECT *out, const RECT *r) {
    uint32_t pitch, unit;
    image_bytes(n->format, n->w, n->h, &pitch);
    if (!n->mem) n->mem = (uint8_t *)calloc(1, n->bytes + 16);
    out->Pitch = (INT)pitch, out->pBits = n->mem;
    if (r) {
        int blocks = (n->format & 0xFFFFFF) == (D3DFMT_DXT1 & 0xFFFFFF);
        image_bytes(n->format, blocks ? 4 : 4, 1, &unit);                   /* four texels, or one block */
        out->pBits = n->mem + (uint32_t)(blocks ? r->top / 4 : r->top) * pitch + (uint32_t)r->left * unit / 4;
    }
    return D3D_OK;
}
static node *texture(node *dev, void *vtbl, uint32_t type, uint32_t faces, uint32_t w, uint32_t h, uint32_t d,
                     uint32_t levels, uint32_t usage, uint32_t f, uint32_t pool) {
    node *t = make(vtbl, dev);
    uint32_t most = 1, pitch;
    while ((w | h | d) >> most) most++;
    t->levels = levels ? levels : most, t->faces = faces, t->type = type, t->format = f, t->usage = usage, t->pool = pool;
    t->w = w, t->h = h, t->d = d;
    t->subs = (node *)calloc(t->levels * faces, sizeof *t->subs);
    for (uint32_t i = 0; i < t->levels * faces; i++) {
        node *s = &t->subs[i];
        uint32_t l = i % t->levels;
        s->vtbl = type == D3DRTYPE_VOLUMETEXTURE ? (void *)&n_IDirect3DVolume8_vtbl : (void *)&n_IDirect3DSurface8_vtbl;
        s->refs = 1, s->device = dev, s->parent = t, s->format = f, s->usage = usage, s->pool = pool;
        s->w = w >> l ? w >> l : 1, s->h = h >> l ? h >> l : 1, s->d = d >> l ? d >> l : 1;
        s->bytes = image_bytes(f, s->w, s->h, &pitch) * s->d;
    }
    return t;
}
static HRESULT n_IDirect3DSurface8_GetDesc(IDirect3DSurface8 *self, D3DSURFACE_DESC *out) { surface_desc(N(self), out); return D3D_OK; }
static HRESULT n_IDirect3DSurface8_LockRect(IDirect3DSurface8 *self, D3DLOCKED_RECT *out, const RECT *r, DWORD flags) {
    (void)flags;
    return lock_image(N(self), out, r);
}
static HRESULT n_IDirect3DSurface8_GetContainer(IDirect3DSurface8 *self, REFIID riid, void **out) {
    (void)riid;
    node *n = N(self)->parent ? N(self)->parent : N(self)->device;
    up(n);
    *out = n;
    return D3D_OK;
}
#define LEVELS(I) \
    static DWORD n_##I##_GetLevelCount(I *self) { return N(self)->levels; }
LEVELS(IDirect3DTexture8) LEVELS(IDirect3DCubeTexture8) LEVELS(IDirect3DVolumeTexture8)
static HRESULT n_IDirect3DTexture8_GetLevelDesc(IDirect3DTexture8 *self, UINT level, D3DSURFACE_DESC *out) {
    if (level >= N(self)->levels) return D3DERR_INVALIDCALL;
    surface_desc(&N(self)->subs[level], out);
    return D3D_OK;
}
static HRESULT n_IDirect3DTexture8_GetSurfaceLevel(IDirect3DTexture8 *self, UINT level, IDirect3DSurface8 **out) {
    if (level >= N(self)->levels) return D3DERR_INVALIDCALL;
    up(self);
    *out = (IDirect3DSurface8 *)&N(self)->subs[level];
    return D3D_OK;
}
static HRESULT n_IDirect3DTexture8_LockRect(IDirect3DTexture8 *self, UINT level, D3DLOCKED_RECT *out, const RECT *r, DWORD flags) {
    (void)flags;
    return level < N(self)->levels ? lock_image(&N(self)->subs[level], out, r) : D3DERR_INVALIDCALL;
}
static HRESULT n_IDirect3DCubeTexture8_GetLevelDesc(IDirect3DCubeTexture8 *self, UINT level, D3DSURFACE_DESC *out) {
    if (level >= N(self)->levels) return D3DERR_INVALIDCALL;
    surface_desc(&N(self)->subs[level], out);
    return D3D_OK;
}
static HRESULT n_IDirect3DCubeTexture8_GetCubeMapSurface(IDirect3DCubeTexture8 *self, D3DCUBEMAP_FACES face, UINT level,
                                                        IDirect3DSurface8 **out) {
    if (level >= N(self)->levels) return D3DERR_INVALIDCALL;
    up(self);
    *out = (IDirect3DSurface8 *)&N(self)->subs[face * N(self)->levels + level];
    return D3D_OK;
}
static HRESULT n_IDirect3DCubeTexture8_LockRect(IDirect3DCubeTexture8 *self, D3DCUBEMAP_FACES face, UINT level,
                                               D3DLOCKED_RECT *out, const RECT *r, DWORD flags) {
    (void)flags;
    return level < N(self)->levels ? lock_image(&N(self)->subs[face * N(self)->levels + level], out, r) : D3DERR_INVALIDCALL;
}
static void volume_desc(const node *n, D3DVOLUME_DESC *d) {
    d->Format = (D3DFORMAT)n->format, d->Type = D3DRTYPE_VOLUME, d->Usage = n->usage, d->Pool = (D3DPOOL)n->pool;
    d->Size = n->bytes, d->Width = n->w, d->Height = n->h, d->Depth = n->d;
}
static HRESULT lock_volume(node *n, D3DLOCKED_BOX *out, const D3DBOX *b) {
    D3DLOCKED_RECT r;
    RECT at = { 0, 0, 0, 0 };
    if (b) at.left = (LONG)b->Left, at.top = (LONG)b->Top;
    lock_image(n, &r, b ? &at : NULL);
    out->RowPitch = r.Pitch, out->SlicePitch = (INT)(n->bytes / n->d);
    out->pBits = (uint8_t *)r.pBits + (b ? b->Front * (n->bytes / n->d) : 0);
    return D3D_OK;
}
static HRESULT n_IDirect3DVolume8_GetDesc(IDirect3DVolume8 *self, D3DVOLUME_DESC *out) { volume_desc(N(self), out); return D3D_OK; }
static HRESULT n_IDirect3DVolume8_GetContainer(IDirect3DVolume8 *self, REFIID riid, void **out) {
    (void)riid;
    up(self);
    *out = N(self)->parent;
    return D3D_OK;
}
static HRESULT n_IDirect3DVolume8_LockBox(IDirect3DVolume8 *self, D3DLOCKED_BOX *out, const D3DBOX *b, DWORD flags) {
    (void)flags;
    return lock_volume(N(self), out, b);
}
static HRESULT n_IDirect3DVolumeTexture8_GetLevelDesc(IDirect3DVolumeTexture8 *self, UINT level, D3DVOLUME_DESC *out) {
    if (level >= N(self)->levels) return D3DERR_INVALIDCALL;
    volume_desc(&N(self)->subs[level], out);
    return D3D_OK;
}
static HRESULT n_IDirect3DVolumeTexture8_GetVolumeLevel(IDirect3DVolumeTexture8 *self, UINT level, IDirect3DVolume8 **out) {
    if (level >= N(self)->levels) return D3DERR_INVALIDCALL;
    up(self);
    *out = (IDirect3DVolume8 *)&N(self)->subs[level];
    return D3D_OK;
}
static HRESULT n_IDirect3DVolumeTexture8_LockBox(IDirect3DVolumeTexture8 *self, UINT level, D3DLOCKED_BOX *out, const D3DBOX *b, DWORD flags) {
    (void)flags;
    return level < N(self)->levels ? lock_volume(&N(self)->subs[level], out, b) : D3DERR_INVALIDCALL;
}

/* ---- buffers ---- */
static node *buffer(node *dev, void *vtbl, uint32_t type, uint32_t bytes, uint32_t usage, uint32_t f, uint32_t fvf, uint32_t pool) {
    node *n = make(vtbl, dev);
    n->type = type, n->bytes = bytes, n->usage = usage, n->format = f, n->fvf = fvf, n->pool = pool;
    n->mem = (uint8_t *)calloc(1, bytes + 16);
    return n;
}
static HRESULT n_IDirect3DVertexBuffer8_Lock(IDirect3DVertexBuffer8 *self, UINT at, UINT size, BYTE **out, DWORD flags) {
    (void)flags;
    if (at > N(self)->bytes || size > N(self)->bytes - at) return D3DERR_INVALIDCALL;
    *out = N(self)->mem + at;
    return D3D_OK;
}
static HRESULT n_IDirect3DIndexBuffer8_Lock(IDirect3DIndexBuffer8 *self, UINT at, UINT size, BYTE **out, DWORD flags) {
    (void)flags;
    if (at > N(self)->bytes || size > N(self)->bytes - at) return D3DERR_INVALIDCALL;
    *out = N(self)->mem + at;
    return D3D_OK;
}
static HRESULT n_IDirect3DVertexBuffer8_GetDesc(IDirect3DVertexBuffer8 *self, D3DVERTEXBUFFER_DESC *d) {
    node *n = N(self);
    d->Format = D3DFMT_VERTEXDATA, d->Type = D3DRTYPE_VERTEXBUFFER, d->Usage = n->usage, d->Pool = (D3DPOOL)n->pool;
    d->Size = n->bytes, d->FVF = n->fvf;
    return D3D_OK;
}
static HRESULT n_IDirect3DIndexBuffer8_GetDesc(IDirect3DIndexBuffer8 *self, D3DINDEXBUFFER_DESC *d) {
    node *n = N(self);
    d->Format = (D3DFORMAT)n->format, d->Type = D3DRTYPE_INDEXBUFFER, d->Usage = n->usage, d->Pool = (D3DPOOL)n->pool;
    d->Size = n->bytes;
    return D3D_OK;
}

/* ---- the adapter ---- */
static UINT n_IDirect3D8_GetAdapterCount(IDirect3D8 *self) { (void)self; return 1; }
static HMONITOR n_IDirect3D8_GetAdapterMonitor(IDirect3D8 *self, UINT adapter) { (void)self, (void)adapter; return (HMONITOR)1; }
static HRESULT n_IDirect3D8_GetAdapterIdentifier(IDirect3D8 *self, UINT adapter, DWORD flags, D3DADAPTER_IDENTIFIER8 *id) {
    (void)self, (void)adapter, (void)flags;
    memset(id, 0, sizeof *id);
    strcpy(id->Driver, "null.dll"), strcpy(id->Description, "No display adapter");
    id->VendorId = 0x10DE, id->DeviceId = 0x0250;
    return D3D_OK;
}
/* What DXVK 2.6.1 reports for Direct3D 8, so that the game takes the same
 * paths here as on the phone. */
static HRESULT caps(D3DCAPS8 *c) {
    memset(c, 0, sizeof *c);
    c->DeviceType = D3DDEVTYPE_HAL;
    c->Caps = D3DCAPS_READ_SCANLINE;
    c->Caps2 = D3DCAPS2_FULLSCREENGAMMA | D3DCAPS2_DYNAMICTEXTURES | D3DCAPS2_CANRENDERWINDOWED;
    c->Caps3 = D3DCAPS3_ALPHA_FULLSCREEN_FLIP_OR_DISCARD;
    c->PresentationIntervals = D3DPRESENT_INTERVAL_ONE | D3DPRESENT_INTERVAL_TWO | D3DPRESENT_INTERVAL_THREE |
                               D3DPRESENT_INTERVAL_FOUR | D3DPRESENT_INTERVAL_IMMEDIATE;
    c->CursorCaps = D3DCURSORCAPS_COLOR;
    c->DevCaps = D3DDEVCAPS_EXECUTESYSTEMMEMORY | D3DDEVCAPS_EXECUTEVIDEOMEMORY | D3DDEVCAPS_TLVERTEXSYSTEMMEMORY |
                 D3DDEVCAPS_TLVERTEXVIDEOMEMORY | D3DDEVCAPS_TEXTUREVIDEOMEMORY | D3DDEVCAPS_DRAWPRIMTLVERTEX |
                 D3DDEVCAPS_CANRENDERAFTERFLIP | D3DDEVCAPS_TEXTURENONLOCALVIDMEM | D3DDEVCAPS_DRAWPRIMITIVES2 |
                 D3DDEVCAPS_DRAWPRIMITIVES2EX | D3DDEVCAPS_HWTRANSFORMANDLIGHT | D3DDEVCAPS_CANBLTSYSTONONLOCAL |
                 D3DDEVCAPS_HWRASTERIZATION | D3DDEVCAPS_PUREDEVICE;
    c->PrimitiveMiscCaps = D3DPMISCCAPS_MASKZ | D3DPMISCCAPS_CULLNONE | D3DPMISCCAPS_CULLCW | D3DPMISCCAPS_CULLCCW |
                           D3DPMISCCAPS_COLORWRITEENABLE | D3DPMISCCAPS_CLIPPLANESCALEDPOINTS | D3DPMISCCAPS_CLIPTLVERTS |
                           D3DPMISCCAPS_TSSARGTEMP | D3DPMISCCAPS_BLENDOP;
    c->RasterCaps = D3DPRASTERCAPS_DITHER | D3DPRASTERCAPS_ZTEST | D3DPRASTERCAPS_FOGVERTEX | D3DPRASTERCAPS_FOGTABLE |
                    D3DPRASTERCAPS_MIPMAPLODBIAS | D3DPRASTERCAPS_FOGRANGE | D3DPRASTERCAPS_ANISOTROPY |
                    D3DPRASTERCAPS_WFOG | D3DPRASTERCAPS_ZFOG | D3DPRASTERCAPS_COLORPERSPECTIVE | D3DPRASTERCAPS_ZBIAS;
    c->ZCmpCaps = c->AlphaCmpCaps = 0xFF;                       /* all eight comparisons */
    c->SrcBlendCaps = c->DestBlendCaps = 0x1FFF;                /* zero to both-inverse-source-alpha */
    c->ShadeCaps = D3DPSHADECAPS_COLORGOURAUDRGB | D3DPSHADECAPS_SPECULARGOURAUDRGB | D3DPSHADECAPS_ALPHAGOURAUDBLEND |
                   D3DPSHADECAPS_FOGGOURAUD;
    c->TextureCaps = D3DPTEXTURECAPS_PERSPECTIVE | D3DPTEXTURECAPS_ALPHA | D3DPTEXTURECAPS_TEXREPEATNOTSCALEDBYSIZE |
                     D3DPTEXTURECAPS_ALPHAPALETTE | D3DPTEXTURECAPS_PROJECTED | D3DPTEXTURECAPS_CUBEMAP |
                     D3DPTEXTURECAPS_VOLUMEMAP | D3DPTEXTURECAPS_MIPMAP | D3DPTEXTURECAPS_MIPVOLUMEMAP |
                     D3DPTEXTURECAPS_MIPCUBEMAP;
    c->TextureFilterCaps = D3DPTFILTERCAPS_MINFPOINT | D3DPTFILTERCAPS_MINFLINEAR | D3DPTFILTERCAPS_MINFANISOTROPIC |
                           D3DPTFILTERCAPS_MIPFPOINT | D3DPTFILTERCAPS_MIPFLINEAR | D3DPTFILTERCAPS_MAGFPOINT |
                           D3DPTFILTERCAPS_MAGFLINEAR | D3DPTFILTERCAPS_MAGFANISOTROPIC;
    c->CubeTextureFilterCaps = c->VolumeTextureFilterCaps = c->TextureFilterCaps;
    c->TextureAddressCaps = c->VolumeTextureAddressCaps = 0x3F; /* wrap to mirror-once */
    c->LineCaps = D3DLINECAPS_TEXTURE | D3DLINECAPS_ZTEST | D3DLINECAPS_BLEND | D3DLINECAPS_ALPHACMP | D3DLINECAPS_FOG;
    c->MaxTextureWidth = c->MaxTextureHeight = 16384;
    c->MaxVolumeExtent = c->MaxTextureRepeat = c->MaxTextureAspectRatio = 8192;
    c->MaxAnisotropy = 16, c->MaxVertexW = 1e10f;
    c->GuardBandLeft = c->GuardBandTop = -32768.0f, c->GuardBandRight = c->GuardBandBottom = 32768.0f;
    c->StencilCaps = 0xFF;                                      /* keep to decrement */
    c->FVFCaps = 8 | D3DFVFCAPS_PSIZE;
    c->TextureOpCaps = 0x03FFFFFF;                              /* disable to lerp */
    c->MaxTextureBlendStages = c->MaxSimultaneousTextures = 8;
    c->VertexProcessingCaps = D3DVTXPCAPS_TEXGEN | D3DVTXPCAPS_MATERIALSOURCE7 | D3DVTXPCAPS_DIRECTIONALLIGHTS |
                              D3DVTXPCAPS_POSITIONALLIGHTS | D3DVTXPCAPS_LOCALVIEWER | D3DVTXPCAPS_TWEENING;
    c->MaxActiveLights = 8, c->MaxUserClipPlanes = 6, c->MaxVertexBlendMatrices = 4;
    c->MaxPointSize = 4092.0f;                                  /* the phone's Vulkan limit */
    c->MaxPrimitiveCount = 0x00555555, c->MaxVertexIndex = 0x00FFFFFF, c->MaxStreams = 16, c->MaxStreamStride = 508;
    c->VertexShaderVersion = D3DVS_VERSION(1, 1), c->MaxVertexShaderConst = 256;
    c->PixelShaderVersion = D3DPS_VERSION(1, 4), c->MaxPixelShaderValue = 3.402823466e+38f;
    return D3D_OK;
}
static HRESULT n_IDirect3D8_GetDeviceCaps(IDirect3D8 *self, UINT adapter, D3DDEVTYPE type, D3DCAPS8 *c) {
    (void)self, (void)adapter, (void)type;
    return caps(c);
}

/* ---- the device ---- */
static node *g_api;
static HRESULT set_up(node *dev, const D3DPRESENT_PARAMETERS *p) {
    free(g.back), free(g.depth);
    g.back = image(dev, &n_IDirect3DSurface8_vtbl, D3DRTYPE_SURFACE, p->BackBufferFormat, p->BackBufferWidth,
                   p->BackBufferHeight, D3DUSAGE_RENDERTARGET, D3DPOOL_DEFAULT);
    g.depth = p->EnableAutoDepthStencil ? image(dev, &n_IDirect3DSurface8_vtbl, D3DRTYPE_SURFACE, p->AutoDepthStencilFormat,
                   p->BackBufferWidth, p->BackBufferHeight, D3DUSAGE_DEPTHSTENCIL, D3DPOOL_DEFAULT) : NULL;
    g.target = g.back, g.target_depth = g.depth;
    g.viewport.X = g.viewport.Y = 0, g.viewport.Width = p->BackBufferWidth, g.viewport.Height = p->BackBufferHeight;
    g.viewport.MinZ = 0, g.viewport.MaxZ = 1;
    return D3D_OK;
}
static HRESULT n_IDirect3D8_CreateDevice(IDirect3D8 *self, UINT adapter, D3DDEVTYPE type, HWND focus, DWORD behaviour,
                                         D3DPRESENT_PARAMETERS *p, IDirect3DDevice8 **out) {
    (void)self, (void)adapter, (void)type, (void)focus, (void)behaviour;
    node *dev = make(&n_IDirect3DDevice8_vtbl, NULL);
    *out = (IDirect3DDevice8 *)dev;
    return set_up(dev, p);
}
static HRESULT n_IDirect3DDevice8_Reset(IDirect3DDevice8 *self, D3DPRESENT_PARAMETERS *p) { return set_up(N(self), p); }
static UINT n_IDirect3DDevice8_GetAvailableTextureMem(IDirect3DDevice8 *self) { (void)self; return 256u << 20; }
static HRESULT n_IDirect3DDevice8_GetDirect3D(IDirect3DDevice8 *self, IDirect3D8 **out) {
    (void)self;
    up(g_api);
    *out = (IDirect3D8 *)g_api;
    return D3D_OK;
}
static HRESULT n_IDirect3DDevice8_GetDeviceCaps(IDirect3DDevice8 *self, D3DCAPS8 *c) { (void)self; return caps(c); }
static HRESULT n_IDirect3DDevice8_CreateAdditionalSwapChain(IDirect3DDevice8 *self, D3DPRESENT_PARAMETERS *p, IDirect3DSwapChain8 **out) {
    (void)p;
    *out = (IDirect3DSwapChain8 *)make(&n_IDirect3DSwapChain8_vtbl, N(self));
    return D3D_OK;
}
static HRESULT n_IDirect3DDevice8_Present(IDirect3DDevice8 *self, const RECT *s, const RECT *d, HWND w, const RGNDATA *r) {
    (void)self, (void)s, (void)d, (void)w, (void)r;
    return D3D_OK;
}
static HRESULT n_IDirect3DSwapChain8_Present(IDirect3DSwapChain8 *self, const RECT *s, const RECT *d, HWND w, const RGNDATA *r) {
    (void)self, (void)s, (void)d, (void)w, (void)r;
    return D3D_OK;
}
static HRESULT give(node *n, IDirect3DSurface8 **out) {
    if (!n) { *out = NULL; return D3DERR_NOTFOUND; }
    up(n);
    *out = (IDirect3DSurface8 *)n;
    return D3D_OK;
}
static HRESULT n_IDirect3DDevice8_GetBackBuffer(IDirect3DDevice8 *self, UINT i, D3DBACKBUFFER_TYPE t, IDirect3DSurface8 **out) {
    (void)self, (void)i, (void)t;
    return give(g.back, out);
}
static HRESULT n_IDirect3DSwapChain8_GetBackBuffer(IDirect3DSwapChain8 *self, UINT i, D3DBACKBUFFER_TYPE t, IDirect3DSurface8 **out) {
    (void)self, (void)i, (void)t;
    return give(g.back, out);
}
static HRESULT n_IDirect3DDevice8_GetRenderTarget(IDirect3DDevice8 *self, IDirect3DSurface8 **out) { (void)self; return give(g.target, out); }
static HRESULT n_IDirect3DDevice8_GetDepthStencilSurface(IDirect3DDevice8 *self, IDirect3DSurface8 **out) { (void)self; return give(g.target_depth, out); }
static HRESULT n_IDirect3DDevice8_SetRenderTarget(IDirect3DDevice8 *self, IDirect3DSurface8 *target, IDirect3DSurface8 *depth) {
    (void)self;
    if (target) g.target = N(target);
    g.target_depth = N(depth);
    g.viewport.X = g.viewport.Y = 0, g.viewport.Width = g.target->w, g.viewport.Height = g.target->h;
    return D3D_OK;
}
static HRESULT n_IDirect3DDevice8_CreateTexture(IDirect3DDevice8 *self, UINT w, UINT h, UINT levels, DWORD usage, D3DFORMAT f,
                                                D3DPOOL pool, IDirect3DTexture8 **out) {
    *out = (IDirect3DTexture8 *)texture(N(self), &n_IDirect3DTexture8_vtbl, D3DRTYPE_TEXTURE, 1, w, h, 1, levels, usage, f, pool);
    return D3D_OK;
}
static HRESULT n_IDirect3DDevice8_CreateCubeTexture(IDirect3DDevice8 *self, UINT edge, UINT levels, DWORD usage, D3DFORMAT f,
                                                    D3DPOOL pool, IDirect3DCubeTexture8 **out) {
    *out = (IDirect3DCubeTexture8 *)texture(N(self), &n_IDirect3DCubeTexture8_vtbl, D3DRTYPE_CUBETEXTURE, 6, edge, edge, 1, levels,
                                            usage, f, pool);
    return D3D_OK;
}
static HRESULT n_IDirect3DDevice8_CreateVolumeTexture(IDirect3DDevice8 *self, UINT w, UINT h, UINT d, UINT levels, DWORD usage,
                                                      D3DFORMAT f, D3DPOOL pool, IDirect3DVolumeTexture8 **out) {
    *out = (IDirect3DVolumeTexture8 *)texture(N(self), &n_IDirect3DVolumeTexture8_vtbl, D3DRTYPE_VOLUMETEXTURE, 1, w, h, d, levels,
                                              usage, f, pool);
    return D3D_OK;
}
static HRESULT n_IDirect3DDevice8_CreateVertexBuffer(IDirect3DDevice8 *self, UINT n, DWORD usage, DWORD fvf, D3DPOOL pool, IDirect3DVertexBuffer8 **out) {
    *out = (IDirect3DVertexBuffer8 *)buffer(N(self), &n_IDirect3DVertexBuffer8_vtbl, D3DRTYPE_VERTEXBUFFER, n, usage, 0, fvf, pool);
    return D3D_OK;
}
static HRESULT n_IDirect3DDevice8_CreateIndexBuffer(IDirect3DDevice8 *self, UINT n, DWORD usage, D3DFORMAT f, D3DPOOL pool, IDirect3DIndexBuffer8 **out) {
    *out = (IDirect3DIndexBuffer8 *)buffer(N(self), &n_IDirect3DIndexBuffer8_vtbl, D3DRTYPE_INDEXBUFFER, n, usage, f, 0, pool);
    return D3D_OK;
}
static HRESULT surface(IDirect3DDevice8 *self, UINT w, UINT h, D3DFORMAT f, uint32_t usage, uint32_t pool, IDirect3DSurface8 **out) {
    *out = (IDirect3DSurface8 *)image(N(self), &n_IDirect3DSurface8_vtbl, D3DRTYPE_SURFACE, f, w, h, usage, pool);
    return D3D_OK;
}
static HRESULT n_IDirect3DDevice8_CreateRenderTarget(IDirect3DDevice8 *self, UINT w, UINT h, D3DFORMAT f, D3DMULTISAMPLE_TYPE m,
                                                     WINBOOL lockable, IDirect3DSurface8 **out) {
    (void)m, (void)lockable;
    return surface(self, w, h, f, D3DUSAGE_RENDERTARGET, D3DPOOL_DEFAULT, out);
}
static HRESULT n_IDirect3DDevice8_CreateDepthStencilSurface(IDirect3DDevice8 *self, UINT w, UINT h, D3DFORMAT f, D3DMULTISAMPLE_TYPE m,
                                                            IDirect3DSurface8 **out) {
    (void)m;
    return surface(self, w, h, f, D3DUSAGE_DEPTHSTENCIL, D3DPOOL_DEFAULT, out);
}
static HRESULT n_IDirect3DDevice8_CreateImageSurface(IDirect3DDevice8 *self, UINT w, UINT h, D3DFORMAT f, IDirect3DSurface8 **out) {
    return surface(self, w, h, f, 0, D3DPOOL_SYSTEMMEM, out);
}

/* ---- state that reads back ---- */
static HRESULT n_IDirect3DDevice8_SetTransform(IDirect3DDevice8 *self, D3DTRANSFORMSTATETYPE s, const D3DMATRIX *m) {
    (void)self;
    if ((uint32_t)s < 512) g.transform[s] = *m;
    return D3D_OK;
}
static HRESULT n_IDirect3DDevice8_GetTransform(IDirect3DDevice8 *self, D3DTRANSFORMSTATETYPE s, D3DMATRIX *m) {
    (void)self;
    if ((uint32_t)s < 512) *m = g.transform[s];
    return D3D_OK;
}
static HRESULT n_IDirect3DDevice8_SetViewport(IDirect3DDevice8 *self, const D3DVIEWPORT8 *v) { (void)self; g.viewport = *v; return D3D_OK; }
static HRESULT n_IDirect3DDevice8_GetViewport(IDirect3DDevice8 *self, D3DVIEWPORT8 *v) { (void)self; *v = g.viewport; return D3D_OK; }
static HRESULT n_IDirect3DDevice8_SetRenderState(IDirect3DDevice8 *self, D3DRENDERSTATETYPE s, DWORD v) {
    (void)self;
    if ((uint32_t)s < 256) g.render[s] = v;
    return D3D_OK;
}
static HRESULT n_IDirect3DDevice8_GetRenderState(IDirect3DDevice8 *self, D3DRENDERSTATETYPE s, DWORD *v) {
    (void)self;
    *v = (uint32_t)s < 256 ? g.render[s] : 0;
    return D3D_OK;
}
static HRESULT n_IDirect3DDevice8_SetTextureStageState(IDirect3DDevice8 *self, DWORD i, D3DTEXTURESTAGESTATETYPE s, DWORD v) {
    (void)self;
    if (i < 8 && (uint32_t)s < 32) g.stage[i][s] = v;
    return D3D_OK;
}
static HRESULT n_IDirect3DDevice8_GetTextureStageState(IDirect3DDevice8 *self, DWORD i, D3DTEXTURESTAGESTATETYPE s, DWORD *v) {
    (void)self;
    *v = i < 8 && (uint32_t)s < 32 ? g.stage[i][s] : 0;
    return D3D_OK;
}
static DWORD token(IDirect3DDevice8 *self) { return ++N(self)->handles * 2 + 1; }       /* odd: not a vertex format */
static HRESULT n_IDirect3DDevice8_EndStateBlock(IDirect3DDevice8 *self, DWORD *out) { *out = token(self); return D3D_OK; }
static HRESULT n_IDirect3DDevice8_CreateStateBlock(IDirect3DDevice8 *self, D3DSTATEBLOCKTYPE t, DWORD *out) { (void)t; *out = token(self); return D3D_OK; }
static HRESULT n_IDirect3DDevice8_CreateVertexShader(IDirect3DDevice8 *self, const DWORD *decl, const DWORD *code, DWORD *out, DWORD usage) {
    (void)decl, (void)code, (void)usage;
    *out = token(self);
    return D3D_OK;
}
static HRESULT n_IDirect3DDevice8_CreatePixelShader(IDirect3DDevice8 *self, const DWORD *code, DWORD *out) { (void)code; *out = token(self); return D3D_OK; }
static HRESULT n_IDirect3DDevice8_SetVertexShader(IDirect3DDevice8 *self, DWORD h) { (void)self; g.shader = h; return D3D_OK; }
static HRESULT n_IDirect3DDevice8_GetVertexShader(IDirect3DDevice8 *self, DWORD *h) { (void)self; *h = g.shader; return D3D_OK; }

/* The engine offers several ways to draw each effect and takes the first that
 * the card says it can do in one pass. */
static HRESULT n_IDirect3DDevice8_ValidateDevice(IDirect3DDevice8 *self, DWORD *passes) { (void)self; *passes = 1; return D3D_OK; }

/* ---- draws, counted ---- */
static HRESULT draw(uint32_t vertices) { hp2_null_draws++, hp2_null_vertices += vertices; return D3D_OK; }
static HRESULT n_IDirect3DDevice8_DrawPrimitive(IDirect3DDevice8 *self, D3DPRIMITIVETYPE t, UINT start, UINT count) {
    (void)self, (void)start;
    return draw(t == D3DPT_TRIANGLELIST ? count * 3 : count + 2);
}
static HRESULT n_IDirect3DDevice8_DrawIndexedPrimitive(IDirect3DDevice8 *self, D3DPRIMITIVETYPE t, UINT lo, UINT n, UINT start, UINT count) {
    (void)self, (void)t, (void)lo, (void)start, (void)count;
    return draw(n);
}
static HRESULT n_IDirect3DDevice8_DrawPrimitiveUP(IDirect3DDevice8 *self, D3DPRIMITIVETYPE t, UINT count, const void *data, UINT stride) {
    (void)self, (void)data, (void)stride;
    return draw(t == D3DPT_TRIANGLELIST ? count * 3 : count + 2);
}
static HRESULT n_IDirect3DDevice8_DrawIndexedPrimitiveUP(IDirect3DDevice8 *self, D3DPRIMITIVETYPE t, UINT lo, UINT n, UINT count,
                                                        const void *index, D3DFORMAT f, const void *data, UINT stride) {
    (void)self, (void)t, (void)lo, (void)count, (void)index, (void)f, (void)data, (void)stride;
    return draw(n);
}

IDirect3D8 *hp2_null_create(uint32_t version) {
    (void)version;
    g_api = make(&n_IDirect3D8_vtbl, NULL);
    return (IDirect3D8 *)g_api;
}
