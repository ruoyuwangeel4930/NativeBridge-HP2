/* Synthetic host memory. No game data, device, or GPU needed. */
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "d3d8_c.h"
static uint32_t guest[4096];
static void *hle_ptr(uint32_t va) { return (uint8_t *)guest + va; }
static uint32_t hle_va(void *ptr) { return (uint32_t)((uint8_t *)ptr - (uint8_t *)guest); }
static void *hle_alloc(uint32_t n) {
    assert(n && n <= sizeof guest - 256);
    return memset(hle_ptr(256), 0, n);
}
static void hle_free(void *ptr) { assert(ptr == hle_ptr(256)); }
#define MEM32(va) (*(uint32_t *)hle_ptr(va))
#include ADAPTER

static int check_rect(D3DFORMAT fmt, D3DPOOL pool, const RECT *region, DWORD flags,
                      uint32_t pitch, uint32_t row_bytes, uint32_t rows) {
    uint8_t host[512], expected[sizeof host];
    for (unsigned i = 0; i < sizeof host; i++) host[i] = (uint8_t)(i % 239 + 1);
    memcpy(expected, host, sizeof host);
    D3DSURFACE_DESC desc = {.Format=fmt, .Width=8, .Height=8, .Pool=pool};
    D3DLOCKED_RECT lr = {(int)pitch,host};
    obj_t obj = {0};
    MEM32(16) = 0x12345678;
    rect_lock(&obj, 0, &desc, region, &lr, flags, 8);
    assert(MEM32(8)==pitch && MEM32(12)==256 && MEM32(16)==0x12345678);
    uint8_t *mapped = hle_ptr(MEM32(12));
    int valid = 1;
    for (unsigned y=0; y<rows; y++) {
        unsigned k = y * pitch;
        if (k + row_bytes > obj.locks->cap) { valid=0; break; }
        if (memcmp(mapped+k, host+k, row_bytes)) valid=0;
        mapped[k + row_bytes - 1] ^= 1;
        if (!(flags & D3DLOCK_READONLY)) expected[k + row_bytes - 1] ^= 1;
    }
    image_unlock(&obj,0);
    drop_locks(&obj);
    return valid && !memcmp(host, expected, sizeof host);
}

static int check_volume(void) {
    uint8_t host[64];
    memset(host,0x29,sizeof host);
    obj_t obj = {0};
    D3DVOLUME_DESC d = {.Format=D3DFMT_A8R8G8B8, .Width=3, .Height=2, .Depth=2, .Pool=D3DPOOL_MANAGED};
    D3DLOCKED_BOX lk = {16,32,host};
    MEM32(20)=0x12345678;
    box_lock(&obj, 1, &d, NULL, &lk, D3DLOCK_DISCARD, 8);
    assert(MEM32(8)==16 && MEM32(12)==32 && MEM32(16)==256 && MEM32(20)==0x12345678);
    ((uint8_t *)hle_ptr(MEM32(16)))[32+16+11]=0x19;
    image_unlock(&obj,1);
    drop_locks(&obj);
    for (unsigned i=0; i<sizeof host; i++) if (host[i]!=(i==59 ? 0x19 : 0x29)) return 0;
    return 1;
}

int main(int argc, char **argv) {
    const int before = argc>1 && !strcmp(argv[1],"original");
    RECT sub = {2,2,6,6};
    /* Existing baseline: ARGB alpha bytes, pitch padding, read-only and full BC blocks. */
    assert(check_rect(D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,NULL,0,36,32,8));
    assert(check_rect(D3DFMT_A4R4G4B4,D3DPOOL_MANAGED,NULL,D3DLOCK_READONLY,20,16,8));
    assert(check_rect(D3DFMT_DXT1,D3DPOOL_MANAGED,NULL,0,16,16,2));
    assert(check_rect(D3DFMT_DXT3,D3DPOOL_MANAGED,NULL,0,32,32,2));
    /* Each of these cases should fail with the original adapter. */
    const int tests[] = {
        check_rect(D3DFMT_DXT3,D3DPOOL_MANAGED,NULL,D3DLOCK_DISCARD,32,32,2),
        check_rect(D3DFMT_A8R8G8B8,D3DPOOL_DEFAULT,&sub,D3DLOCK_DISCARD,32,16,4),
        check_rect(D3DFMT_A8R8G8B8,D3DPOOL_DEFAULT,NULL,D3DLOCK_DISCARD|D3DLOCK_NOOVERWRITE,32,32,8),
        check_rect(D3DFMT_DXT1,D3DPOOL_MANAGED,&sub,0,16,16,2),
        check_rect(D3DFMT_DXT3,D3DPOOL_MANAGED,&sub,0,32,32,2),
        check_volume(),
    };
    for (unsigned i=0; i<sizeof tests/sizeof tests[0]; ++i) assert(tests[i] == !before);
    puts(before ? "Original: 4 controls passed, 6 lock mismatches reproduced" :
                  "Patched: all 10 lock, pitch and ABI checks passed");
}
