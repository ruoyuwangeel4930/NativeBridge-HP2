#!/usr/bin/env python3
"""Pin the PCRecomp tree and two Python wheels. Local archives only."""
import hashlib
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import venv
import zipfile

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / 'out/upstream'
ARCH = Path(os.environ.get('ARCHIVES', Path.home()/'Downloads')).resolve()
COMMIT = 'f7aa4db1528c87ef63e4877f619307913e577944'
TREE_SHA256 = 'b76cd660a02b20dea781038ee0e9e5ddeeb848563d19d595e629ce197ecae5b6'
WHEELS = {
    'capstone-5.0.9-py3-none-macosx_11_0_arm64.whl':'fc269c5082e17d7f9f265cd6980e2fdc6ab572df913951d76db0357e06b8001d',
    'pefile-2024.8.26-py3-none-any.whl':'76f8b485dcd3b1bb8166f1128d395fa3d87af26360c2358fb75b80019b957c6f',
}

def tree_hash(z):
    h=hashlib.sha256()
    for m in sorted(z.infolist(),key=lambda m:m.filename):
        if m.is_dir(): continue
        h.update(m.filename.split('/',1)[1].encode()+b'\0'+hashlib.sha256(z.read(m)).digest())
    return h.hexdigest()

def main():
    OUT.mkdir(parents=True,exist_ok=True)
    files=[ARCH / ('pcrecomp-'+s+'.zip') for s in (COMMIT,'main')]
    path=next((p for p in files if p.is_file()),None)
    if not path: sys.exit('Missing official PCRecomp ZIP at '+str(ARCH))
    with zipfile.ZipFile(path) as z:
        if z.comment!=COMMIT.encode() or tree_hash(z)!=TREE_SHA256:
            sys.exit('Unexpected PCRecomp source tree or revision')
        target=OUT/'pcrecomp-main'
        with tempfile.TemporaryDirectory(dir=OUT) as t:
            z.extractall(t)
            src,=Path(t).iterdir()
            if not target.exists():
                src.rename(target)
            else:
                for p in src.rglob('*'):
                    if p.is_file() and (target/p.relative_to(src)).read_bytes()!=p.read_bytes():
                        sys.exit('Existing source tree differs from pinned archive')
    for name,sha in WHEELS.items():
        if hashlib.sha256((ARCH/name).read_bytes()).hexdigest()!=sha:
            sys.exit('Unexpected wheel '+name)
    py=OUT/'.venv/bin/python'
    if not py.is_file(): venv.create(OUT/'.venv',with_pip=True)
    subprocess.run([py,'-m','pip','--isolated','install','--disable-pip-version-check',
                    '--no-index','--no-cache-dir','--no-deps',*[ARCH/w for w in WHEELS]],check=True)
    print('PCRecomp',COMMIT)

if __name__=='__main__': main()
