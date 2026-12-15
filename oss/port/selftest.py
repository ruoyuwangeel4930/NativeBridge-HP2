"""Compile/run only fixed, independently authored instruction sequences on this host."""
from pathlib import Path
import sys, tempfile, subprocess
from capstone import Cs, CS_MODE_32, CS_ARCH_X86
from arm64 import PC,CC,ROOT
sys.path[:0]=[str(PC/'tools'/x) for x in ('lift','pe','disasm')]
import lower, drive32

def main():
    counts=lower.install()
    dec=Cs(CS_ARCH_X86,CS_MODE_32)
    dec.detail=True
    lifter=drive32.Lifter(iat_map={},lifted=set())
    def emit(hexbytes):
        ins,=dec.disasm(bytes.fromhex(hexbytes),0x1000)
        return '\n'.join(lifter.lift_instruction(ins))
    if 'nb_translation_stop' not in emit('f4'):
        raise AssertionError('Unsupported mnemonic was silently skipped')
    source=r'''
#include "port_support.h"
#define RECOMP_GENERATED_CODE
#include "recomp_types.h"
#include <assert.h>
#include <stdio.h>
uint32_t g_eax,g_ebx,g_ecx,g_edx;
uint64_t g_mm[8];
double g_st[8];
int g_fp_top;
ptrdiff_t g_mem_base;
static uint32_t value;
static int compare(double x, int32_t i, int width) {
    g_mem_base=(ptrdiff_t)(uintptr_t)&value;
    g_eax=0;
    value=(uint32_t)i;
    int _fpu_cmp=100;
    g_fp_top=2; g_st[0]=x; g_st[1]=9.5;
    if (width==16) {
        //F16
    } else {
        //F32
    }
    assert(g_fp_top==1 && g_st[0]==9.5);
    return _fpu_cmp;
}
int main(void) {
    int32_t ints[]={INT32_MIN,-32768,-2,-1,0,1,32767,65535,INT32_MAX};
    double xs[]={-INFINITY,-2147483648.,-1.25,-1.,0.,1.,1.5,32767.,2147483647.,INFINITY,NAN};
    int checks=0;
    for(int w=16;w<=32;w+=16)
      for(unsigned i=0;i<sizeof(ints)/sizeof(*ints);i++)
        for(unsigned j=0;j<sizeof(xs)/sizeof(*xs);j++) {
            double a=xs[j], b=w==16 ? (int16_t)ints[i] : ints[i];
            int expect=isnan(a) ? 2 : (a>b)-(a<b);
            assert(compare(a,ints[i],w)==expect);
            checks++;
        }
    for(unsigned k=0;k<256;k++){
        g_mm[0]=UINT64_C(0x4141414141414141);
        for(unsigned j=0;j<8;j++) g_mm[0]|=(uint64_t)((k>>j)&1)<<(7+8*j);
        //MASK
        assert(g_eax==k);
    }
    g_eax=1;
    //CPU
    assert(g_eax==0x633u && !(g_edx&(1u<<31)));
    puts("PMOVMSKB: 256 masks, virtual CPUID and unsupported-op guard passed.");
    printf("FICOMP: %d comparisons and stack pops passed.\n",checks);
}
'''
    for tag,code in [('F16','de18'),('F32','da18'),('MASK','0fd7c0'),('CPU','0fa2')]:
        source=source.replace('//'+tag,emit(code))
    here=Path(__file__).resolve().parent
    with tempfile.TemporaryDirectory(dir=ROOT/'out') as tmp:
        t=Path(tmp)
        (t/'check.c').write_text(source)
        args=['-std=gnu11','-I',here,'-I',PC/'runtime/recomp32','-O2',t/'check.c']
        subprocess.run(['clang',*args,'-fsanitize=undefined,address','-o',t/'test'],check=True)
        subprocess.run([t/'test'],check=True)
        subprocess.run([CC,*args,'-o',t/'test.arm64'],check=True)
    print('Checked instruction hooks',dict(counts))
if __name__=='__main__': main()
