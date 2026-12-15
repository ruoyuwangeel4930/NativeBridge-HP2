"""Cross-link against the Android HLE subset, without starting any guest code."""
import argparse,collections
import hashlib
import json
from pathlib import Path
import re,subprocess,sys
from arm64 import BIN,CC,ROOT,RUNTIME

PORT=Path(__file__).resolve().parent
CORE=ROOT/'out/isoport-hle'
def read(path):
    return json.loads(path.read_text())

def run(path,extended=False):
    src=read(path/'input.json')
    compile_report=read(path/'compile.json')
    symbols=read(path/'symbols.json')
    imports=read(path/'imports.json')
    if (not compile_report['relocatable_link'] or imports['sha256']!=src['sha256']
         or not symbols['entry']['compiled'] or symbols['entries']['missing_count']
         or symbols['unresolved']['sub_count'] or symbols['symbols']['duplicate_strong']):
        raise ValueError('Missing entry, inconsistent build or incomplete symbol table')
    tables=set((CORE/'provided.txt').read_text().splitlines())
    whitelist=read(path/'extra/whitelist.json') if extended else {}
    if not set(whitelist)<={'gdi32','user32','gdidc'}:
        raise ValueError("Unknown additional HLE table")
    archive=path/'extra/libwin32hle_extra.a' if extended else CORE/'libwin32hle_core.a'
    if extended:
        checks=read(path/'extra/verified.json')
        if (checks['input_sha256']!=src['sha256'] or
                checks['sha256']!=hashlib.sha256(archive.read_bytes()).hexdigest()):
            raise ValueError('Archive or input mismatch')
    entries=read(path/'entries.json')
    if entries!=sorted(set(entries)) or src['entry'] not in entries:
        raise ValueError('Inconsistent dispatch table')
    source=['#include <stdint.h>',f'#define NB_START {src["entry"]}u',
            f'#define NB_EXPECTED {len(entries)}u',f'#define NB_REQUEST_COUNT {imports["total"]}u',
            'static const struct { const win32hle_shim *table; const char *key; } requests[] = {']
    by_group={}
    totals=collections.Counter()
    included=set()
    for dll,group in imports['dlls'].items():
        rows=collections.Counter()
        for row in group['imports']:
            table='win32hle_'+(row.get('table') or '')
            status=row['status']
            symbol='NULL'
            key=''
            if status in ('name_match','ordinal_match'):
                extra=row['registry_key'] in whitelist.get(row.get('table'),())
                if (table in tables or extra) and re.fullmatch(r'win32hle_[a-z0-9_]+',table):
                    symbol=table
                    key=row['registry_key']
                    if not key or not re.fullmatch(r'[a-zA-Z0-9._#@?$!-]+',key):
                        raise ValueError('Invalid registry key')
                    status='candidate_extra' if extra else 'candidate_in_core'
                    included.add(table)
                else:
                    status='not_linked'
            source.append('    { '+symbol+', '+json.dumps(key)+' },')
            rows[status]+=1
        totals.update(rows)
        by_group[dll]=dict(rows)
    source.append('};')
    if sum(totals.values())!=imports['total']: raise ValueError('Incomplete import list')
    (path/'expected.h').write_text('\n'.join(source)+'\n')
    (path/'link.map').write_text('{ global: nb_check_tables; local: *; };\n')
    so=path/'libnb_port_check.so'
    tmp=path/'link.tmp.so'
    # No dead stripping: every generated body and every object in the subset
    # must resolve even though the only external API reads metadata.
    subprocess.run([CC,'-std=gnu11','-fPIC','-O1','-I',path,'-I',RUNTIME,'-I',RUNTIME.parent/'win32hle',
                    PORT/'linkcheck.c',path/'combined.o','-shared','-Wl,--whole-archive',
                    archive,'-Wl,--no-whole-archive','-lm','-ldl',
                    '-Wl,--no-undefined,--no-gc-sections,-z,now,-z,relro,-z,max-page-size=16384',
                    '-Wl,-soname,'+so.name,'-Xlinker','--version-script','-Xlinker',path/'link.map',
                    '-o',tmp],check=True)
    data=subprocess.check_output([BIN/'llvm-readelf','-hldW','--dyn-syms',tmp],text=True)
    loads=[int(line.split()[-1],0) for line in data.splitlines() if line.strip().startswith('LOAD ')]
    deps=re.findall(r'\(NEEDED\).*?\[(.*?)\]',data)
    if not loads or min(loads)<16384 or 'AArch64' not in data or 'nb_check_tables' not in data:
        raise ValueError('ELF audit failed')
    names=set(subprocess.check_output([BIN/'llvm-nm','--defined-only','-j',tmp],text=True).splitlines())
    if not included<=names or not all(f'sub_{a:08X}' in names for a in entries):
        raise ValueError('Static linkage lost a required table or body')
    tmp.replace(so)
    with so.open('rb') as stream:
        checksum=hashlib.file_digest(stream,'sha256').hexdigest()
    report=dict(native_elf_linked=True,artifact=so.name,sha256=checksum,bytes=so.stat().st_size,
                android_api=28,arch='arm64-v8a',load_alignment=loads,dependencies=deps,
                symbol_count_checked=len(entries),linked_tables=sorted(included),hle_archive=archive.name,
                static_import_categories=dict(totals),dlls=by_group,
                windows_imports_bound=False,guest_started=False,device_tested=False,apk=False,
                scope="ELF link check only. Candidate tables are present, not runtime registrations. Only nb_check_tables is exported.")
    (path/'link.json').write_text(json.dumps(report,indent=2,sort_keys=True)+'\n')
    print('ELF link passed. Checked',len(entries),'addresses;',dict(totals))
if __name__=='__main__':
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument("path",type=Path)
    cli.add_argument("--extra",action="store_true")
    args=cli.parse_args()
    run(args.path.resolve(),args.extra)
