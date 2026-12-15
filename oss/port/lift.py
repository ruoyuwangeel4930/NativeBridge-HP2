"""Offline PCRecomp front end for a locally supplied PE32. No host execution."""
import argparse
from pathlib import Path
import os, sys, json, hashlib, re
import pefile

ROOT=Path(__file__).resolve().parents[2]
PC=Path(os.getenv("PCRECOMP_DIR",ROOT/"out/upstream/pcrecomp-main"))
sys.path[:0]=[str(PC/"tools"/k) for k in ("lift","pe","disasm")]
from drive32 import lift_image

def dump(path,result):
    path.write_text(json.dumps(result,indent=2,sort_keys=True)+"\n")

def emit_table(gen,addresses):
    assert addresses==sorted(set(addresses))
    with (gen/'recomp_funcs.h').open("w") as hdr, (gen/'dispatch.c').open("w") as c:
        hdr.write('#pragma once\n#include <stdint.h>\n')
        c.write('#include "recomp_types.h"\n#include "recomp_funcs.h"\n')
        c.write('const recomp_dispatch_entry_t recomp_dispatch_table[] = {\n')
        for va in addresses:
            hdr.write(f'void sub_{va:08X}(void);\n')
            c.write(f'  {{0x{va:08X}u,sub_{va:08X}}},\n')
        c.write('};\n')
        c.write(f'const uint32_t recomp_dispatch_count = {len(addresses)}u;\n')

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("image",type=Path)
    p.add_argument("run",type=Path)
    p.add_argument("--extended",action="store_true",help="include checked packed math and explicit unsupported-site stops")
    args=p.parse_args()
    image=args.image.resolve()
    run=args.run.resolve()
    catalog=run/'catalog.json'
    doc=json.loads(catalog.read_text())
    gen=run/'gen'
    if gen.exists() or gen.is_symlink(): sys.exit('Choose a fresh run directory')
    if image.stat().st_size>32<<20: sys.exit('Image over budget')
    source=image.read_bytes()
    with pefile.PE(data=source) as pe:
        if pe.FILE_HEADER.Machine!=0x14c or pe.OPTIONAL_HEADER.Magic!=0x10b:
            sys.exit('Expected i386 PE32')
        base=pe.OPTIONAL_HEADER.ImageBase
        entry=base+pe.OPTIONAL_HEADER.AddressOfEntryPoint
        entry_sec=pe.get_section_by_rva(entry-base)
        if not entry_sec or not entry_sec.IMAGE_SCN_MEM_EXECUTE or entry_sec.IMAGE_SCN_MEM_WRITE:
            sys.exit('Cannot establish a fixed executable entry for this input')
        if base!=doc['image_base'] or entry not in {f['address'] for f in doc['functions']}:
            sys.exit('Entry absent or incompatible catalog')
        signature=hashlib.sha256(source).hexdigest()
        if (run/'input.sha256').exists() and signature!=(run/'input.sha256').read_text().strip():
            sys.exit('Source changed after discovery')
        metadata=dict(sha256=signature,bytes=len(source),entry=entry,base=base,
                      imports=sum(len(d.imports) for d in getattr(pe,'DIRECTORY_ENTRY_IMPORT',[])),
                      entry_section=entry_sec.Name.rstrip(b'\0').decode('ascii','replace'),
                      catalog=doc['stats'],executed=False,gameplay_verified=False)
    dump(run/'input.json',metadata)
    lowered={}
    if args.extended:
        from lower import install
        lowered=install()
    st,addresses=lift_image(str(image),str(catalog),str(gen),seeds=[entry],split=180,
                            log=lambda s:print(s,flush=True))
    dump(run/'entries.json',addresses)
    emit_table(gen,addresses)
    counts={k:0 for k in ('empty_bodies','todo','unimplemented','indirect_calls','indirect_jumps','error_markers')}
    for filename in gen.glob('recomp_[0-9]*.c'):
        s=filename.read_text()
        counts['empty_bodies']+=len(re.findall(r'void sub_\w+\(void\)\s*\{\s*\}',s))
        if args.extended:
            s=re.sub(r'void sub_([A-Fa-f0-9]{8})\(void\)\s*\{\s*\}',
                     lambda m:f'void sub_{m[1]}(void) {{ nb_translation_stop(0x{m[1]}u); }}',s)
            filename.write_text(s)
        for k,term in [('todo','RECOMP_TODO'),('unimplemented','UNIMPLEMENTED:'),('indirect_calls','RECOMP_ICALL('),
                       ('indirect_jumps','RECOMP_ITAIL('),('error_markers','/* ERROR ')]:
            counts[k]+=s.count(term)
    dump(run/'lift.json',dict(stats=st,entries=len(addresses),markers=counts,
                             extended=args.extended,lowered=dict(lowered),
                             has_entry=entry in addresses,semantic_equivalence_checked=False))
    print('Static translation',len(addresses),'entry present',entry in addresses,counts,flush=True)

if __name__=='__main__': main()
