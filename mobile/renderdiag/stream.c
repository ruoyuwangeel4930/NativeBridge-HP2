// Actual adapter functions in a small 32-bit guest heap.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "d3d8_c.h"
static uint64_t memory[512];
static uint32_t offset;
static void *hle_ptr(uint32_t va){assert(va<sizeof memory);return (char*)memory+va;}
static uint32_t hle_va(void *p){return (uint32_t)((char*)p-(char*)memory);}
static void *hle_alloc(uint32_t n){
    uint32_t old=offset;
    offset+=(n+7u)&~7u;
    assert(offset<=sizeof memory);
    return memset(hle_ptr(old),0,n);
}
static void hle_free(void *p){assert(hle_va(p)>=256);}
#define MEM32(va) (*(uint32_t*)hle_ptr(va))
static uint32_t args[5];
#define A32(i) args[i]
static HRESULT result;
#define RET(hr,n) do { result=(hr); return; } while(0)
static unsigned errors,measured,discards,retries,bytes;
static void failed(const char *where, uint32_t hr){ (void)where;(void)hr; ++errors; }
#define HP2_VB_METER 1
static uint64_t nb_vb_begin(void){return 21;}
static void nb_vb_end(uint64_t t,unsigned d,unsigned f,unsigned n){
    assert(t==21);++measured;discards+=d;retries+=f;bytes+=n;
}
#include "stream.inc"
_Static_assert(sizeof(obj_t)==40,"unchanged guest wrapper");
static D3DVERTEXBUFFER_DESC desc;
static unsigned calls,mode,active,flags[64];
static BYTE slots[2][64];
static HRESULT get_desc(IDirect3DVertexBuffer8 *v,D3DVERTEXBUFFER_DESC *d){
    (void)v;*d=desc;return D3D_OK;
}
static HRESULT lock_impl(UINT at,UINT n,BYTE **out,DWORD flag){
    assert(calls<64);
    flags[calls++]=flag;
    if(mode==2 || (flag==D3DLOCK_DISCARD && mode==1) || at+n>64)return D3DERR_INVALIDCALL;
    if(flag==D3DLOCK_DISCARD){ active^=1;memset(slots[active],0xa5,64); }
    *out=slots[active]+at;
    return D3D_OK;
}
static HRESULT vb_lock(IDirect3DVertexBuffer8*v,UINT a,UINT n,BYTE**p,DWORD f){
    (void)v;return lock_impl(a,n,p,f);
}
static HRESULT vb_unlock(IDirect3DVertexBuffer8*v){(void)v;return D3D_OK;}
static HRESULT ib_lock(IDirect3DIndexBuffer8*v,UINT a,UINT n,BYTE**p,DWORD f){
    (void)v;return lock_impl(a,n,p,f);
}
static HRESULT ib_unlock(IDirect3DIndexBuffer8*v){(void)v;return D3D_OK;}
static IDirect3DVertexBuffer8Vtbl vt={.Lock=vb_lock,.Unlock=vb_unlock,.GetDesc=get_desc};
static IDirect3DVertexBuffer8 vb={.lpVtbl=&vt};
static IDirect3DIndexBuffer8Vtbl it={.Lock=ib_lock,.Unlock=ib_unlock};
static IDirect3DIndexBuffer8 ib={.lpVtbl=&it};
static const DWORD dynamic=D3DUSAGE_DYNAMIC|D3DUSAGE_WRITEONLY;
static void init(D3DPOOL pool,DWORD usage){
    memset(g_map,0,sizeof g_map);
    memset(slots,0,sizeof slots);
    offset=256; mode=active=calls=errors=measured=discards=retries=bytes=0;
    desc=(D3DVERTEXBUFFER_DESC){.Size=64,.Pool=pool,.Usage=usage};
    args[0]=wrap(&vb,VERTEXBUF);
    assert(wrap(&vb,VERTEXBUF)==args[0] && OBJ(args[0])->refs==2);
}
static void done(void){ drop_locks(OBJ(args[0])); }
static BYTE* acquire(UINT at,UINT n,DWORD f){
    args[1]=at; args[2]=n; args[3]=32; args[4]=f;
    MEM32(32)=~0u; buffer_lock();
    if(FAILED(result)){assert(!MEM32(32));return NULL;}
    assert(MEM32(32));return hle_ptr(MEM32(32));
}
static void release(void){buffer_unlock();assert(result==D3D_OK);}
static void pass(UINT a,UINT n,DWORD f){
    unsigned k=calls;
    assert(acquire(a,n,f));
    assert(calls==k+1 && flags[k]==f);
    release();
}
int main(void){
    init(D3DPOOL_DEFAULT,dynamic);
    BYTE *mirror=acquire(0,64,0),expected[64];
    assert(mirror && flags[0]==D3DLOCK_DISCARD);
    for(int i=0;i<64;i++)mirror[i]=expected[i]=(BYTE)i;
    release();
    for(unsigned k=0;k<32;k++){
        unsigned old=active;
        assert(acquire(0,64,0)==mirror && old!=active);
        assert(!memcmp(mirror,expected,64));
        assert(!memcmp(slots[old],expected,64));
        mirror[k]^=0xff;
        release();
        assert(!memcmp(slots[old],expected,64));
        expected[k]^=0xff;
        assert(!memcmp(slots[active],expected,64));
    }
    assert(measured==33 && discards==33 && bytes==33*64 && !retries);
    pass(0,0,0);pass(1,63,0);pass(0,63,0);
    pass(0,64,D3DLOCK_READONLY);pass(0,64,D3DLOCK_NOOVERWRITE);
    pass(0,64,D3DLOCK_DISCARD);pass(0,64,D3DLOCK_NOSYSLOCK);
    assert(acquire(8,4,0)==mirror+8);
    pass(0,64,0);release();
    assert(discards==33 && !errors);
    done();
    init(D3DPOOL_DEFAULT,dynamic); mode=1;
    assert(acquire(0,64,0));
    assert(calls==2 && flags[0]==D3DLOCK_DISCARD && !flags[1]);
    assert(measured==1 && !discards && !bytes && retries==1);
    release(); pass(0,64,0);done();
    init(D3DPOOL_DEFAULT,dynamic); mode=2;
    assert(!acquire(0,64,0) && calls==2 && retries==1 && errors==1);
    assert(!OBJ(args[0])->locks);done();
    init(D3DPOOL_MANAGED,dynamic);pass(0,64,0);done();
    init(D3DPOOL_DEFAULT,D3DUSAGE_WRITEONLY);pass(0,64,0);done();
    init(D3DPOOL_DEFAULT,D3DUSAGE_DYNAMIC);pass(0,64,0);done();
    init(D3DPOOL_DEFAULT,dynamic|D3DUSAGE_SOFTWAREPROCESSING);pass(0,64,0);done();
    init(D3DPOOL_DEFAULT,dynamic);
    OBJ(args[0])->host=&ib;OBJ(args[0])->kind=INDEXBUF;
    pass(0,64,0);assert(!measured);done();
    puts("VB mirror, in-flight bytes, nesting, sizes, flags, fallback, failures, pools and index buffers passed");
}
