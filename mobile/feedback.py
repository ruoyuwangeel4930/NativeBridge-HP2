"""Move observed code pointers into a separate extension of a matched static lift."""
import json,sys,re,os,subprocess as sp
from pathlib import Path
from guest import ROOT,OUT

def trace(src):
    seen={}
    for line in src.read_text(errors='replace').splitlines():
        m=re.match(r'^I(?:CALL|TAIL): unresolved VA (0x[0-9A-Fa-f]{8}) from (0x[0-9A-Fa-f]{8})',line)
        if not m: continue
        target,caller=map(lambda v:int(v,16),m.groups())
        if not 0x401000<=target<0x656e18 or not 0x401000<=caller<0x656e18:
            print('Unusable indirect target',hex(target),'from',hex(caller)); continue
        seen[hex(target)]=hex(caller)
    return seen

def advance(report):
    seeds=ROOT/'mobile/targets.json'
    s=json.loads(seeds.read_text())
    old=set(s)
    for k,v in trace(report).items():
        if k not in s:s[k]=v
    if not set(s)-old:return False
    print('Confirmed new targets',len(set(s)-old),sorted(set(s)-old)[:5],flush=True)
    original=seeds.read_text()
    seeds.write_text(json.dumps(s,sort_keys=True,indent=2)+'\n')
    try:
        with (OUT/'increment.log').open('w') as log:
            sp.run([sys.executable,'-B','mobile/extend.py',source],stdout=log,stderr=sp.STDOUT,check=True)
    except BaseException:
        seeds.write_text(original); raise
    with (OUT/'mac-build.log').open('w') as log:
        sp.run(['python3.11','mobile/guest.py','--host','--source',source,'-j','4'],stdout=log,stderr=sp.STDOUT,check=True)
    return True

if __name__=='__main__':
    os.chdir(ROOT)
    source=Path(sys.argv[1])
    report=Path(sys.argv[2])
    for i in range(12):
        if not advance(report):break
        with (OUT/'cycle.log').open('w') as log:
            sp.run(['bash','mobile/mac.sh'],stdout=log,stderr=sp.STDOUT,check=True)
        p=sp.run(['bash','mobile/test.sh','2450' if os.getenv('NB_SCRIPT') else '240'],env=dict(os.environ,HLE_FILETRACE='1'),text=True,capture_output=True,timeout=88)
        report=Path(p.stdout.splitlines()[0])/'trace.log'
        print(report.parent.name, p.returncode, p.stdout.strip().splitlines()[-1][:120],flush=True)
    print('Review',report)
