#!/usr/bin/env python3
"""Compile and link a static translation into a relocatable Android AArch64 object.
This intentionally does not load the image or execute the generated code.
"""
import argparse, hashlib, json, os, platform, subprocess, sys
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path

ROOT=Path(__file__).resolve().parents[2]
PC=Path(os.getenv('PCRECOMP_DIR',ROOT/'out/upstream/pcrecomp-main'))
SDK=Path(os.getenv("ANDROID_HOME",os.getenv("ANDROID_SDK_ROOT",Path.home()/"Library/Android/sdk")))
NDK=Path(os.environ.get('ANDROID_NDK_HOME',SDK/'ndk/27.1.12297006'))
HOST={'Darwin':'darwin-x86_64','Linux':'linux-x86_64'}[platform.system()]
BIN=NDK/'toolchains/llvm/prebuilt'/HOST/'bin'
RUNTIME=PC/'runtime/recomp32'
CC=BIN/'aarch64-linux-android28-clang'

def digest(data):
    return hashlib.sha256(data).hexdigest()

def build(run,jobs,level):
    gen=run/'gen'
    obj=run/('objects-'+level)
    obj.mkdir(exist_ok=True)
    files=sorted(gen.glob('recomp_[0-9]*.c'))+[gen/'dispatch.c']
    lift=json.loads((run/'lift.json').read_text())
    if not lift['has_entry'] or len(files)!=lift['stats']['files']+1:
        sys.exit("Missing generated translation units or entry point")
    configs=['-std=gnu11','-'+level,'-fPIC','-fno-strict-aliasing','-fwrapv',
             '-ffp-contract=off','-fvisibility=hidden','-Werror=implicit-function-declaration',
             '-I'+str(gen),'-I'+str(RUNTIME)]
    extra=b''
    if lift.get('extended'):
        here=Path(__file__).resolve().parent
        headers=[here/k for k in ('port_support.h','math/nb3d.h','recip/nb_recip.h')]
        extra=b''.join(p.read_bytes() for p in headers)
        configs+=['-include',str(headers[0])]
    common=digest(b''.join([(gen/'recomp_funcs.h').read_bytes(),
        (RUNTIME/'recomp_types.h').read_bytes(),subprocess.check_output([CC,'--version']),
        repr(configs).encode(),extra]))
    def compile_one(src):
        target=obj/(src.stem+'.o')
        sidecar=obj/(src.stem+'.stamp')
        log=obj/(src.stem+'.log')
        key=digest(common.encode()+src.read_bytes())
        if target.exists() and sidecar.exists() and key==sidecar.read_text():
            return target,0
        tmp=target.with_suffix('.pending')
        with log.open('wb') as stream:
            p=subprocess.run([CC,*configs,'-c',src,'-o',tmp],stdout=stream,stderr=subprocess.STDOUT)
        if not p.returncode:
            tmp.replace(target)
            sidecar.write_text(key)
        return target,p.returncode
    failures=[]
    objects=[]
    with ThreadPoolExecutor(max_workers=jobs) as pool:
        futures=[pool.submit(compile_one,s) for s in files]
        for n,f in enumerate(as_completed(futures),1):
            target,code=f.result()
            if code:
                failures.append(target.name)
                print('Failed',target.name,code,flush=True)
            else:
                objects.append(target)
            if n%15==0 or n==len(files):
                print(f'{n}/{len(files)} complete, {len(failures)} failed',flush=True)
    report={'optimization':level,'compiled':len(objects),'expected':len(files),'failed':sorted(failures),
            'android_api':28,'target':'arm64-v8a','relocatable_link':False,'game_executed':False}
    summary=run/'compile.json'
    summary.write_text(json.dumps(report,indent=2)+'\n')
    if failures: sys.exit('See the failed translation unit logs under '+str(obj))
    temp=run/'combined.pending'
    subprocess.run([BIN/'ld.lld','-r','-o',temp,*sorted(objects)],check=True)
    header=subprocess.check_output([BIN/'llvm-readelf','-h',temp],text=True)
    if 'AArch64' not in header or 'ELF64' not in header or 'REL (' not in header:
        sys.exit('Wrong object architecture/type')
    temp.replace(run/'combined.o')
    report.update(relocatable_link=True,object_bytes=(run/'combined.o').stat().st_size)
    summary.write_text(json.dumps(report,indent=2)+'\n')
    print('Android AArch64 relocatable object:', report['object_bytes'],'bytes. Runtime linkage is separate.')

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("run",type=Path)
    p.add_argument("--level",choices=['O0','O1','Os','O2'],default='O0')
    p.add_argument("-j","--jobs",type=int,default=4)
    args=p.parse_args()
    if not 1<=args.jobs<=12: sys.exit('Expected 1..12 workers')
    build(args.run.resolve(),args.jobs,args.level)
