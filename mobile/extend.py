"""Incrementally translate confirmed extra indirect targets, keeping the base build cached."""
import os, sys, struct, json, re, hashlib
from pathlib import Path
import pefile,capstone
from guest import ROOT, PC, OUT, PORT, IMAGE_SHA, digest
sys.path[:0]=[str(PC.parent/'tools'/k) for k in ('lift','pe','disasm')]+[str(PORT)]
import drive32 as gen
import lower
from lift import emit_table

def extra(source):
    image=OUT/'data/game/NFSHP2.exe'
    if digest(image)!=IMAGE_SHA or (source/'input.sha256').read_text().strip()!=IMAGE_SHA:
        raise ValueError('Mismatch between image and translation')
    entries=set(json.loads((source/'entries.json').read_text()))
    if len(entries)!=29903: raise ValueError('Unexpected base translation')
    with pefile.PE(str(image)) as p:
        body=p.get_memory_mapped_image()
    info=gen.analyze_pe(str(image))
    base=info.image_base
    cs,ce=info.code_start,info.code_end
    code=body[cs-base:ce-base]
    read=lambda va,n:body[va-base:va-base+n] if base<=va<base+len(body) else None
    # Bounds sourced from this build's startup routine, including the C and C++ initializer tables.
    crt={x for x, in struct.iter_unpack('<I',read(0x68a000,0x770)) if x}
    if len(crt)!=468 or not all(cs<=x<ce for x in crt): raise ValueError('Bad constructor table')
    seeds=json.loads((ROOT/'mobile/targets.json').read_text())
    # Recover additional unlisted vtable slots without treating isolated values as code.
    table=[v for v, in struct.iter_unpack('<I',read(0x658000,0x31074))]
    vt={t for i,t in enumerate(table) if cs<=t<0x656e18 and t%16==0 and t not in entries
        and sum(k in entries for k in table[max(0,i-3):i+4])>=3}
    pending=(crt|vt|{int(s,0) for s in seeds})-entries
    lower.install()
    lf=gen.Lifter(iat_map=gen.build_iat_map(info),lifted=entries|pending,precise_carry=True,precise_sbb=True)
    md=capstone.Cs(capstone.CS_ARCH_X86,capstone.CS_MODE_32)
    md.detail=True
    new={}
    while pending:
        a=min(pending)
        pending.remove(a)
        if a in new or a in entries: continue
        if not cs<=a<ce or len(new)>2048: raise ValueError(hex(a))
        lf.lifted.add(a)
        reached,behind,called=set(),set(),set()
        end,clean=gen.true_extent(md,code,cs,a,min(a+gen.EXTENT_REACH,ce),lf.lifted,reached=reached,behind=behind,called=called,read=read)
        if not reached: raise ValueError('No instructions at '+hex(a))
        insns,leaders=gen.linear_disassemble_function(md,code,cs,min(reached),end,reached=reached)
        leaders.add(a)
        chunk=gen.lift_function_linear(lf,'sub_%08X'%a,insns,leaders,a)
        if 'UNIMPLEMENTED:' in chunk or not clean:
            raise ValueError('Not a clean translation '+hex(a))
        new[a]=chunk
        nexts={int(n,16) for n in re.findall(r'\bsub_([0-9A-F]{8})\(',chunk)}
        pending.update(((behind-reached)|called|nexts)-entries-new.keys())
        lf.lifted.update(pending)
    dest=OUT/'extended'
    dest.mkdir(parents=True,exist_ok=True)
    # Never edit the shared translation. Start each overlay from the same clean base.
    if dest.is_symlink() or dest.resolve()==(source/'gen').resolve(): raise ValueError('Invalid overlay')
    for old in dest.glob('recomp_[0-9][0-9][0-9][0-9].c'):
        old.unlink()
    gen.write_chunk(str(dest),9000,[(s,a,'sub_%08X'%a) for a,s in sorted(new.items())])
    # Only lower an unmapped-page read to a verified local SEH continuation.
    # Require the source line and the landing pad to occur in the same body.
    part=source/'gen/recomp_0058.c'
    text=part.read_text()
    start=text.index("void sub_00535B80(void) {")
    end=text.index("\nvoid sub_",start+1)
    segment=text[start:end]
    if ('_eh_at[] = { 0x00535BE0u, 0 }' not in segment or
        'L_00535BE0:' not in segment or segment.count('MEM8(0x190)')!=1):
        raise ValueError('Unexpected SEH build')
    before,mid,after=segment.partition('SET_LO8(eax, MEM8(0x190));')
    if not mid: raise ValueError('Missing load')
    dispatch=('''{ extern void nb_low_read(uint32_t,uint32_t,uint32_t);
            RECOMP_FLAGS_OUT(); RECOMP_REGS_OUT();
            nb_low_read(0x535bb6u,0x190u,0x535be0u);
            RECOMP_REGS_IN(); RECOMP_FLAGS_IN(); goto L_00535BE0; }''')
    (dest/part.name).write_text(text[:start]+before+dispatch+after+text[end:])
    from wide.patch import apply as wide
    wide(source/'gen',dest)
    from fixa.patch import apply as driver
    driver(source/'gen',dest)
    from phone.patch import apply as phone
    phone(source/"gen",dest)
    emit_table(dest,sorted(entries|new.keys()))
    result={'base':len(entries),'initializers':len(crt),'dense_table_candidates':len(vt),'added':list(map(hex,sorted(new))),'total':len(entries)+len(new)}
    (dest/'report.json').write_text(json.dumps(result,indent=2)+'\n')
    print(result)
if __name__=='__main__':extra(Path(sys.argv[1]))
