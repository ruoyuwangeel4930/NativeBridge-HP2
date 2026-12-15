"""Validate a staged tree, the cache, and rejected archives."""
from concurrent.futures import ThreadPoolExecutor
import argparse
import hashlib
import json
from pathlib import Path
import subprocess as sp
import tempfile
import time
import zlib
from pack import HEADER, ROW, MAGIC, OUT, IMAGE, MAX_FILE, MUSIC, TRACKS, DISC

def run(source,base,ok=True,size=2048):
    start=time.monotonic()
    p=sp.run([str(OUT/'test/check'),str(base),str(size)],capture_output=True,text=True,cwd=source,timeout=45)
    if not ok:
        assert p.returncode==1 and p.stderr.strip().startswith('nb_extract=-'),p
        assert not p.stdout
        return
    assert p.returncode==0 and not p.stderr,p
    root=Path(p.stdout.strip())
    assert root.parent==base and root.is_dir() and not root.is_symlink()
    return root,round(time.monotonic()-start,3)


def sample(*pairs):
    toc=bytearray()
    body=bytearray()
    total=0
    for path,data in pairs:
        raw=zlib.compress(data,1)
        toc+=ROW.pack(len(path),len(raw),len(data),zlib.crc32(data))
        toc+=path
        body+=raw
        total+=len(data)
    return HEADER.pack(MAGIC,len(pairs),total,len(toc),zlib.crc32(toc),
                       hashlib.sha256(toc).digest())+toc+body


def filehash(path):
    with path.open('rb') as f:
        return hashlib.file_digest(f,'sha256').hexdigest()


def check_samples(tmp):
    base=tmp/'private'
    base.mkdir()
    source=tmp/'retail.nbp'
    samples=[(b'FrontEnd/config.ini',b'x=1\r\n'),(b'tracks/Blank/info',b'')]
    payload=sample(*samples)
    bad=[b'',payload[:-1],payload+b'\x00',payload[:29],payload[:9]+b'\xff'+payload[10:],
         payload[:70]+b'x'+payload[71:],payload[:-1]+bytes([payload[-1]^1]),
         sample(*samples,*samples),sample(*samples[::-1]),
         sample((b'Cars',b'a'),(b'Cars/file',b'b'))]
    for name in (b'../escape',b'foo/../bar',b'/foo',b'foo//baz',b'a/./b',b'foo/..',
                 b'foo\\..\\bar',b'foo\0bar',b'./.',b'',b'a /b',b'C:/file',b'a'*97):
        bad.append(sample((name,b'bad')))
    blob=zlib.compress(b'abc')
    for size in (MAX_FILE+1,1):
        toc=ROW.pack(1,len(blob),size,zlib.crc32(b'a'))+b'x'
        bad.append(HEADER.pack(MAGIC,1,size,len(toc),zlib.crc32(toc),
                           hashlib.sha256(toc).digest())+toc+blob)
    for data in bad:
        source.write_bytes(data)
        run(tmp,base,False)
        assert not list(base.glob('retail-*'))
        assert not (tmp/'escape').exists()
        assert not (base/'.nb-retail.install').exists()
    source.write_bytes(payload)
    run(tmp,base,False,4)
    outside=tmp/'unrelated'
    outside.mkdir()
    sentinel=outside/'sentinel'
    sentinel.write_bytes(b'keep')
    stage=base/'.nb-retail.install'
    stage.symlink_to(outside,target_is_directory=True)
    run(tmp,base,False)
    stage.unlink()
    stage.mkdir()
    (stage/'foo').symlink_to(outside,target_is_directory=True)
    with ThreadPoolExecutor(4) as pool:
        results=list(pool.map(lambda _:run(tmp,base)[0], range(4)))
    assert len(set(results))==1
    cache=results[0]
    target=cache/'FrontEnd/config.ini'
    target.write_bytes(b'x=2\r\n')
    repaired,_=run(tmp,base)
    assert repaired!=cache and (repaired/'FrontEnd/config.ini').read_bytes()==b'x=1\r\n'
    target=repaired/'FrontEnd/config.ini'
    target.unlink()
    target.symlink_to(sentinel)
    newer,_=run(tmp,base)
    assert newer!=repaired and sentinel.read_bytes()==b'keep'
    source.write_bytes(sample((b'replacement',b'update')))
    updated,_=run(tmp,base)
    assert (updated/'replacement').read_bytes()==b'update'
    assert (newer/'FrontEnd/config.ini').read_bytes()==b'x=1\r\n'
    return len(bad)


def check_game(tmp,disc,previous):
    app=tmp/'files'
    app.mkdir()
    # Save files are independent of this version's read-only data cache.
    saves=app/'saves'
    saves.mkdir()
    sentinel=saves/'profile'
    sentinel.write_bytes(b'keep profile')
    if previous is None:
        previous=tmp/'old'
        previous.mkdir()
        (previous/'retail.nbp').write_bytes(
            sample((b'audio/music/music.ini',b'[music]\r\nnumtunes=0\r\n')))
    old,_=run(previous,app)
    before=old/MUSIC/'music.ini'
    assert b'numtunes=0' in before.read_bytes().splitlines()
    assert not (old/MUSIC/'Track0.asf').exists()
    tree,first=run(OUT/'assets',app)
    assert old!=tree and b'numtunes=0' in before.read_bytes().splitlines()
    assert sentinel.read_bytes()==b'keep profile'
    exe=tree/'NFSHP2.exe'
    assert filehash(exe)==IMAGE
    inode=exe.stat().st_ino
    again,second=run(OUT/'assets',app)
    assert tree==again and exe.stat().st_ino==inode
    staged=OUT/'game'
    def paths(directory):
        return sorted(str(p.relative_to(directory)) for p in directory.rglob('*') if p.is_file())
    names=paths(tree)
    assert names==paths(staged)
    music=paths(tree/MUSIC)
    assert {n.lower() for n in music}==TRACKS|{'music.ini'}
    assert b'numtunes=23' in (tree/MUSIC/'music.ini').read_bytes().splitlines()
    for name in music:
        assert filehash(tree/MUSIC/name)==filehash(disc/MUSIC/name),name
    for name in names:
        assert filehash(staged/name)==filehash(tree/name),name
    return dict(files=len(names),size=sum((tree/name).stat().st_size for name in names),
                apk_asset_bytes=(OUT/'assets/retail.nbp').stat().st_size,
                asset_sha256=filehash(OUT/'assets/retail.nbp'),
                music_tracks=len(music)-1,music_ini_and_tracks_match_disc=True,
                previous_cache_upgraded=True,save_preserved=True,
                host_extract_seconds=first,host_cache_seconds=second,
                byte_identical=True,guest_executed=False,android_executed=False)


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--disc',type=Path,default=DISC)
    parser.add_argument('--previous',type=Path,help='directory with an existing v04 retail.nbp')
    arg=parser.parse_args()
    with tempfile.TemporaryDirectory(dir=OUT/'test') as td:
        root=Path(td)
        sp.run([str(OUT/'test/check_overlay')],cwd=root,check=True,timeout=10)
        bad=check_samples(root)
        result=check_game(root,arg.disc,arg.previous)
        result.update(previous_archive='v04' if arg.previous else 'fixture',legacy_marker_cleanup=True)
        result.update(malformed_rejected=bad,cache_repair=True,symlink_rejected=True,concurrent_opens=4)
        data=json.dumps(result,indent=2)
        print(data)
        (OUT/'test/check.json').write_text(data+'\n')
