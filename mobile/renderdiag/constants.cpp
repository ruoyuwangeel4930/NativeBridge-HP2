// Exercise DXVK's original and patched methods, including UpdateStateConstants
// and replaceNaN. Mock only the device storage, configuration and recorder.
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <random>
#include "util/util_vector.h"
using namespace dxvk;
using UINT=uint32_t;
using INT=int;
using HRESULT=int;
enum { D3D_OK=0, D3DERR_INVALIDCALL=-1 };
enum DxsoProgramType { VertexShader, PixelShader };
using DxsoProgramTypes=DxsoProgramType;
enum class D3D9ConstantType { Float, Int, Bool };
enum class D3D9FloatEmulation { Enabled, Disabled };
using Kind=D3D9ConstantType;
struct D3D9ConstantSets {
    struct { unsigned maxConstIndexF=256,maxConstIndexI=16,maxConstIndexB=16; } meta;
    unsigned maxChangedConstF=0,maxChangedConstI=0,maxChangedConstB=0;
    bool dirty=true;
};
struct Registers { Vector4 fConsts[256]; };
struct State { Registers *vsConsts,*psConsts; };
struct Recorder {
    unsigned count=0;
    template<DxsoProgramType,Kind,typename T> int SetShaderConstants(UINT,const T*,UINT){++count;return 19;}
};
struct Device {
    Registers regs[2];
    State m_state{regs,regs+1};
    D3D9ConstantSets m_consts[2];
    Recorder *m_recorder=nullptr;
    struct { D3D9FloatEmulation d3d9FloatEmulation=D3D9FloatEmulation::Enabled; } m_d3d9Options;
    bool ShouldRecord(){return m_recorder!=nullptr;}
    bool CanSWVP(){return false;}
    template<DxsoProgramType P,Kind> static constexpr UINT DetermineHardwareRegCount(){return P==VertexShader?256:224;}
    template<DxsoProgramType,Kind> static constexpr UINT DetermineSoftwareRegCount(){return 8192;}
    template<DxsoProgramType,Kind,typename T> HRESULT original(UINT,const T*,UINT);
    template<DxsoProgramType,Kind,typename T> HRESULT candidate(UINT,const T*,UINT);
};
#include "setters.inc"

static Device a,b;
static unsigned writes,draws,original_dirty,after_dirty;
static Registers uploadedA[2],uploadedB[2];
template<DxsoProgramType P> static int write_regs(unsigned reg,const float*p,unsigned n){
    int first=a.original<P,Kind::Float>(reg,p,n);
    int second=b.candidate<P,Kind::Float>(reg,p,n);
    assert(first==second);
    assert(a.m_consts[P].maxChangedConstF==b.m_consts[P].maxChangedConstF);
    assert(!b.m_consts[P].dirty||a.m_consts[P].dirty);
    assert(!memcmp(a.regs+P,b.regs+P,sizeof(Registers)));
    ++writes;
    return first;
}
static void draw(){
    ++draws;
    for(unsigned i=0;i<2;i++){
        if(a.m_consts[i].dirty){ uploadedA[i]=a.regs[i]; ++original_dirty; }
        if(b.m_consts[i].dirty){ uploadedB[i]=b.regs[i]; ++after_dirty; }
        assert(!memcmp(uploadedA+i,uploadedB+i,sizeof(Registers)));
        a.m_consts[i].dirty=b.m_consts[i].dirty=false;
    }
}
#ifdef NB_DRIVE
extern "C" void nb_vs_write(unsigned r,const void* p,unsigned n) {
    assert(!write_regs<VertexShader>(r,static_cast<const float*>(p),n));
}
extern "C" void nb_vs_draw(void) { draw(); }
extern "C" void nb_vs_stats(void) {
    fprintf(stderr,"SETTER writes=%u draws=%u dirty=%u/%u\n",writes,draws,original_dirty,after_dirty);
}
#else
int main(){
    float p[128]={};
    assert(write_regs<VertexShader>(UINT32_MAX,p,2)==-1);
    assert(write_regs<VertexShader>(1,nullptr,1)==-1);
    assert(!write_regs<VertexShader>(0,nullptr,0));
    assert(!write_regs<VertexShader>(256,nullptr,1));
    assert(!write_regs<PixelShader>(223,p,8));
    draw();
    assert(!write_regs<VertexShader>(0,p,8));
    assert(b.m_consts[0].maxChangedConstF==8 && b.m_consts[0].dirty);
    draw();
    write_regs<VertexShader>(0,p,8);
    assert(!b.m_consts[0].dirty);
    p[5]=-0.0f;
    write_regs<VertexShader>(1,p+4,1);
    assert(b.m_consts[0].dirty);
    draw();
    a.m_consts[0].dirty=b.m_consts[0].dirty=true;
    write_regs<VertexShader>(0,p,8);
    assert(b.m_consts[0].dirty);
    draw();
    for(auto em:{D3D9FloatEmulation::Enabled,D3D9FloatEmulation::Disabled}){
        a.m_d3d9Options.d3d9FloatEmulation=b.m_d3d9Options.d3d9FloatEmulation=em;
        Recorder rec1,rec2;
        a.m_recorder=&rec1;b.m_recorder=&rec2;
        assert(write_regs<VertexShader>(0,p,8)==19 && rec1.count==1 && rec2.count==1);
        a.m_recorder=b.m_recorder=nullptr;
        std::mt19937 rng(778);
        for(unsigned i=0;i<10000;i++){
            unsigned r=rng()%260,n=rng()%32+1;
            for(unsigned j=0;j<n*4;j++){
                uint32_t value=rng();
                if(!(j%9)) value=0x7fc00001;
                memcpy(p+j,&value,4);
            }
            for(int j=0;j<3;j++){
                if(i&1)write_regs<VertexShader>(r,p,n);
                else write_regs<PixelShader>(r,p,n);
                draw();
            }
        }
    }
    assert(after_dirty<original_dirty);
    printf("DXVK float register equality and dirty-state checks passed, %u writes and %u simulated draws\n",writes,draws);
}
#endif
