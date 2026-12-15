"""Extend the pinned PCRecomp global-register lifter in memory for this build."""
from collections import Counter
from capstone.x86 import X86_OP_REG, X86_OP_MEM
import drive32
from lift32 import MMX_REGS

PACKED=set("pfmul pfadd pfsub pfacc pfsubr pi2fd pfcmpge pswapd pfcmpgt pfpnacc pfnacc pfcmpeq pf2id pfmax pfmin".split())
RECIP=set("pfrcp pfrcpit1 pfrcpit2 pfrsqrt pfrsqit1".split())

def install():
    counts=Counter()
    class NativeLifter(drive32.Lifter):
        def _lift_instruction(self,insn):
            m=insn.mnemonic
            ops=insn.operands or ()
            if m in ('ficom','ficomp') and len(ops)==1 and ops[0].type==X86_OP_MEM and ops[0].size in (2,4):
                width=8*ops[0].size
                addr=self._fmt_mem_addr(ops[0].mem)
                counts[m]+=1
                result=[f"{{ double nb_rhs = (double)(int{width}_t)MEM{width}({addr}); "
                        f"_fpu_cmp = FPU_CMP(_st[0], nb_rhs); }} /* 0x{insn.address:08X}: {m} */"]
                if m=='ficomp': result.append("fp_pop();")
                return result
            if m=='pmovmskb' and len(ops)==2 and ops[0].type==X86_OP_REG and ops[0].size==4 and (
                    ops[1].type==X86_OP_REG and ops[1].reg in MMX_REGS):
                counts[m]+=1
                expr='nb_movemask8('+self._mm_read(ops[1])+')'
                return [f"{self._fmt_write(ops[0],expr)}; /* 0x{insn.address:08X}: {m} */"]
            if (m in PACKED or m in RECIP) and len(ops)==2 and (
                    ops[0].type==X86_OP_REG and ops[0].reg in MMX_REGS) and (
                    (ops[1].type==X86_OP_REG and ops[1].reg in MMX_REGS) or
                    (ops[1].type==X86_OP_MEM and ops[1].size==8)):
                a,b=self._mm_read(ops[0]), self._mm_read(ops[1])
                counts[m]+=1
                return [f"{a} = nb_{m}({a}, {b}); /* 0x{insn.address:08X}: {m} */"]
            if m=='femms':
                # Like upstream EMMS, MMX and x87 storage are separate. The x87
                # tag word is not modelled; this does not implement FSTENV.
                counts[m]+=1
                return [f"; /* 0x{insn.address:08X}: femms (separate register banks) */"]
            if m=='cpuid':
                counts[m]+=1
                return [f"nb_cpuid(&eax,&ebx,&ecx,&edx); /* 0x{insn.address:08X}: cpuid */"]
            lines=super()._lift_instruction(insn)
            if any('UNIMPLEMENTED:' in x for x in lines):
                # Keep the original marker, but never silently skip an opcode.
                return [f"nb_translation_stop(0x{insn.address:08X}u);"] + lines
            return lines
    drive32.Lifter=NativeLifter
    return counts
