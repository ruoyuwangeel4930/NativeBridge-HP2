#!/usr/bin/env python3
"""Build native guest objects with the same ABI as the phone host. Offline."""
import argparse, concurrent.futures, hashlib, json, os, platform, subprocess as sp
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT/'out/mobile'
NDK = Path(os.environ.get('ANDROID_NDK_HOME',Path(os.getenv('ANDROID_HOME',Path.home()/'Library/Android/sdk'))/'ndk/27.1.12297006'))
BIN = NDK/'toolchains/llvm/prebuilt'/('darwin-x86_64' if platform.system()=='Darwin' else 'linux-x86_64')/'bin'
CC = BIN/'aarch64-linux-android28-clang'
PC = ROOT/'out/upstream/pcrecomp-main/runtime'
HP = ROOT/'hp2'
PORT = ROOT/'oss/port'
IMAGE_SHA = '2cc7ccc3d68e375a40c02439a062ceb54b614926d3f1dfbc86d6fd6770c9cc47'
def digest(p):
    return hashlib.sha256(p.read_bytes()).hexdigest()

def build(source, level, workers, host):
    global CC
    flavour='mac' if host else 'disc'
    if host:
        CC='clang'
    source=source.resolve()
    gen=source/'gen'
    stats=json.loads((source/'lift.json').read_text())
    sha=json.loads((source/'input.json').read_text())['sha256']
    if sha!=IMAGE_SHA or not stats.get('has_entry') or not stats.get('extended') or sha!=(source/'input.sha256').read_text().strip():
        raise SystemExit('Require the full PC release translation with the correct image digest')
    dest=OUT/flavour
    obj=dest/('obj-'+level)
    obj.mkdir(parents=True,exist_ok=True)
    files=sorted(gen.glob('recomp_[0-9]*.c'))
    if not files or len(files)!=stats['stats']['files']:
        raise SystemExit('Translation directory incomplete or contains stale files')
    ext=OUT/'extended'
    add=json.loads((ext/'report.json').read_text())
    files=[ext/f.name if (ext/f.name).is_file() else f for f in files]
    files+=[ext/'dispatch.c',ext/'recomp_9000.c']
    common=['-std=gnu11','-fPIC','-w','-fvisibility=hidden','-ffp-contract=off','-fno-strict-aliasing','-fwrapv',
            '-DRECOMP_X87_RING','-DRECOMP_MEM_BASE='+('0x100000000000ull' if host else '0x2000000000ull'),'-I'+str(PC/'recomp32'),'-I'+str(gen)]
    header=PORT/'port_support.h'
    inputs=[gen/'recomp_funcs.h',PC/'recomp32/recomp_types.h',header]
    inputs.extend([PORT/'math/nb3d.h',PORT/'recip/nb_recip.h'])
    flags=['-DRECOMP_LOCAL_REGS','-DRECOMP_X87_LOCAL','-DRECOMP_RESOLVE_CACHE=4096',
           '-include',str(header),'-include',str(gen/'recomp_funcs.h')]
    stamp=repr([sp.check_output([CC,'--version']),str(CC),common,flags,level,sha,*map(digest,inputs)])
    def compile_one(src):
        out=obj/(src.stem+'.o')
        key=out.with_suffix('.stamp')
        expected=hashlib.sha256((stamp+digest(src)).encode()).hexdigest()
        if out.exists() and key.exists() and key.read_text()==expected: return out
        tmp=out.with_suffix('.pending')
        extra=flags
        with out.with_suffix('.log').open('wb') as log:
            sp.run([CC,'-'+level,*common,*extra,'-c',src,'-o',tmp],stdout=log,stderr=sp.STDOUT,check=True)
        tmp.replace(out)
        key.write_text(expected)
        return out
    results=[]
    with concurrent.futures.ThreadPoolExecutor(workers) as pool:
        for n, job in enumerate(concurrent.futures.as_completed([pool.submit(compile_one,f) for f in files]),1):
            results.append(job.result())
            if n%15==0 or n==len(files): print(flavour,n,'/',len(files),flush=True)
    if host:
        (dest/'objects.txt').write_text(''.join(str(f)+'\n' for f in sorted(results)))
        return
    sp.run([BIN/'ld.lld','-r','-o',dest/'guest.pending',*sorted(results)],check=True)
    (dest/'guest.pending').replace(dest/'guest.o')
    info=dict(variant=flavour,sha256=sha,object_sha256=digest(dest/'guest.o'),entries=add['total'],
              units=len(files),level=level,target='aarch64-linux-android28',executed=False)
    (dest/'guest.json').write_text(json.dumps(info,indent=2)+'\n')
    print(info)

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--host',action='store_true')
    p.add_argument('--source',type=Path,required=True)
    p.add_argument('--level',choices=['O0','O1','O2','Os'],default='O1')
    p.add_argument('-j',type=int,default=4,choices=range(1,13))
    a=p.parse_args()
    build(a.source,a.level,a.j,a.host)
