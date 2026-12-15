#!/usr/bin/env python3
"""Package a supported local install or the corresponding extracted media."""
import argparse
import hashlib
import os
from pathlib import Path
import re
import struct
import tempfile
import zlib

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'out/mobile/data'
DISC = Path(os.getenv('NB_DISC_DIR', ROOT.parent / 'NFSHP2')).expanduser().resolve()
IMAGE = '2cc7ccc3d68e375a40c02439a062ceb54b614926d3f1dfbc86d6fd6770c9cc47'
MANIFEST = 'f57b860867b342f0971e8f0576cf412db3900f73d8e8066c9ae6489d715b0208'
# Hash the sorted relative paths, with LF separators and no trailing LF. This
# supports installed copies without distributing the original file manifest.
LAYOUT = '17eb4824594042b0a2c8999607fc34a6697ca161187fae13705f46c598942e2e'
ALLOWED = ('AI/', 'actors/', 'Cars/', 'Controllers/', 'EAGL/', 'FrontEnd/',
           'Particle/', 'Text/', 'tracks/', 'audio/sfx/', 'audio/speech/')
EXT = set('ini o viv fsh adf dat rob ffn bnk vbs ico gdc gui dbg eng fre ger ita '
          'kor num spa swe fx ctrls cmt met mpb evt'.split())
# Complete, byte-exact local soundtrack supplied for this private build.
# Hash the original names as well as the raw contents, in ASCII order.
MUSIC = 'audio/music/'
MUSIC_SHA = 'b9eb422160588bbe1184c4a04acaf2178b9d973b906bfd49fe3f921a09dc8b65'
TRACKS = {'track%d.asf' % n for n in range(23)}
MUSIC_FILES = {MUSIC + name for name in TRACKS | {'music.ini'}}
MAX_FILE = 64 << 20
MAX_TOTAL = 768 << 20
MAX_COUNT = 4096
MAGIC = b'NBPK002\0'
HEADER = struct.Struct('<8sIIII32s')
ROW = struct.Struct('<HIII')


def require(cond, message):
    if not cond:
        raise ValueError(message)


def safe(relative):
    require(0 < len(relative) <= 240 and re.fullmatch(r'[a-zA-Z0-9._ /-]+', relative), relative)
    for part in relative.split('/'):
        require(part and len(part) <= 96 and part[0] not in '. ' and not part.endswith((' ', '.')), relative)


def select_image(disc):
    found = []
    for name in ('NFSHP2.exe', 'crack/NFSHP2.exe'):
        path = disc / name
        if path.parent.is_symlink() or path.is_symlink() or not path.is_file():
            continue
        require(path.stat().st_size <= MAX_FILE, 'oversized executable')
        with path.open('rb') as stream:
            digest = hashlib.file_digest(stream, 'sha256').hexdigest()
        if digest == IMAGE:
            return name
        found.append(digest)
    actual = ', '.join(found) or 'no NFSHP2.exe found'
    raise ValueError(f'Unsupported input ({actual}). Required NFSHP2.exe SHA-256: {IMAGE}')


def installed(disc, image):
    rows = [('NFSHP2.exe', image)]
    for prefix in (*ALLOWED, MUSIC):
        folder = disc / prefix
        require(folder.is_dir() and not folder.is_symlink(), f'missing or invalid folder: {prefix}')
        for path in folder.rglob('*'):
            if path.suffix.lower()[1:] not in EXT | {'asf'} or not path.is_file():
                continue
            name = path.relative_to(disc).as_posix()
            safe(name)
            rows.append((name, name))
            require(len(rows) <= MAX_COUNT, 'too many installation files')
    rows.sort()
    names = '\n'.join(name for name, _ in rows).encode('ascii')
    require(hashlib.sha256(names).hexdigest() == LAYOUT,
            f'Unexpected installation layout ({len(rows)} files). Expected 1198 files with original names and case. '
            'Check for missing files or extra mods in the game data folders.')
    return rows


def listed(disc):
    image = select_image(disc)
    manifest = disc / 'en-us_filelist.txt'
    require(not manifest.is_symlink(), 'manifest is a symlink')
    if not manifest.exists():
        return installed(disc, image)
    raw = manifest.read_bytes()
    require(hashlib.sha256(raw).hexdigest() == MANIFEST, 'retail manifest revision mismatch')
    seen = set()
    paths = []
    for line in raw.decode('ascii').splitlines():
        disk, group, name = line.split(',', 2)
        require(disk == '1' and group.isdigit(), 'manifest format')
        name = name.replace('\\', '/')
        if name == 'NFSHP2.exe':
            src = image
        elif name.startswith(MUSIC):
            require(name.casefold() in MUSIC_FILES, 'unexpected soundtrack path')
            src = name
        elif name.startswith(ALLOWED):
            require(Path(name).suffix.lower()[1:] in EXT, name)
            src = name
        else:
            continue
        safe(name)
        require(name.casefold() not in seen, 'duplicate path ' + name)
        seen.add(name.casefold())
        paths.append((name, src))
    require('nfshp2.exe' in seen and 1 <= len(paths) <= MAX_COUNT, 'missing image')
    require(MUSIC_FILES <= seen, 'incomplete soundtrack list')
    return sorted(paths)


def check_input(disc):
    """Validate a complete input without writing staging files or running the EXE."""
    require(disc.is_dir(), f'Game directory does not exist: {disc}')
    rows = listed(disc)
    total = 0
    music = hashlib.sha256()
    for name, src in rows:
        data = payload(disc, name, src)
        total += len(data)
        require(total <= MAX_TOTAL, 'size limit')
        hash_music_entry(music, name, data)
    require(music.hexdigest() == MUSIC_SHA, 'soundtrack revision mismatch')
    print(f'Compatible local input: {len(rows)} files, {total} bytes.', flush=True)


def check_object(data):
    # The game stores car/track/animation data in relocatable MIPS object
    # containers. Only the data tables are allowed. No executable sections.
    require(data[:6] == b'\x7fELF\x01\x01' and struct.unpack_from('<HH', data,16) == (1,8),
            'unexpected object format')
    start, = struct.unpack_from('<I', data,32)
    length, count = struct.unpack_from('<HH',data,46)
    require(length == 40 and count and start + length*count <= len(data), 'invalid object header')
    for n in range(count):
        _, typ, flags, _, off, size = struct.unpack_from('<IIIIII',data,start+length*n)
        require((typ,flags) in {(0,0),(1,3),(2,0),(3,0),(9,0)}
                and off+size <= len(data), 'unexpected object section')


def payload(disc, name, src):
    p = disc
    for item in src.split('/'):
        p = p / item
        require(not p.is_symlink(), 'symlink ' + src)
    require(p.is_file() and p.stat().st_size <= MAX_FILE, 'missing or oversized ' + src)
    data = p.read_bytes()
    if name == 'NFSHP2.exe':
        require(hashlib.sha256(data).hexdigest() == IMAGE, 'image revision mismatch')
    elif name.lower().endswith('.o'):
        check_object(data)
    else:
        require(not data.startswith((b'MZ', b'\x7fELF', b'#!', b'dex\n', b'\xcf\xfa\xed\xfe')), name)
        require(not name.lower().endswith('.vbs') or not data, 'non-empty script ' + name)
    return data


def hash_music_entry(digest, name, raw):
    if name.startswith(MUSIC):
        digest.update(name[len(MUSIC):].encode('ascii') + b'\0' + hashlib.sha256(raw).digest())


def stage(disc, out):
    dest = out / 'game'
    rows = listed(disc)
    out.mkdir(parents=True,exist_ok=True)
    require(not dest.is_symlink(), 'invalid stage')
    with tempfile.TemporaryDirectory(dir=out) as tmp:
        staged = Path(tmp) / 'game'
        staged.mkdir(mode=0o700)
        total = 0
        music = hashlib.sha256()
        for name, src in rows:
            raw = payload(disc,name,src)
            hash_music_entry(music, name, raw)
            total += len(raw)
            require(total <= MAX_TOTAL, 'size limit')
            if dest.exists():
                match = dest/name
                require(match.is_file() and not match.is_symlink() and match.read_bytes() == raw,
                        'staging area differs at ' + name + '. Preserve local changes and use a fresh output directory.')
            else:
                p = staged/name
                p.parent.mkdir(parents=True,exist_ok=True)
                p.write_bytes(raw)
        require(music.hexdigest()==MUSIC_SHA, 'local soundtrack does not match the selected disc')
        if not dest.exists():
            staged.rename(dest)
    print(f'Staged {len(rows)} files, {total} bytes at {dest}',flush=True)
    return [name for name,_ in rows]


def pack(game, names, archive):
    archive.parent.mkdir(parents=True,exist_ok=True)
    records = bytearray()
    total = 0
    music = hashlib.sha256()
    with tempfile.TemporaryDirectory(dir=archive.parent) as tmp:
        pending = Path(tmp)/'pending'
        with pending.open('w+b') as f:
            size = sum(ROW.size + len(s.encode('ascii')) for s in names)
            f.seek(HEADER.size + size)
            for name in names:
                safe(name)
                p = game / name
                raw = p.read_bytes()
                hash_music_entry(music, name, raw)
                require(len(raw)<=MAX_FILE, 'size limit')
                block = zlib.compress(raw,1)
                records += ROW.pack(len(name),len(block),len(raw),zlib.crc32(raw))
                records += name.encode('ascii')
                total += len(raw)
                f.write(block)
            require(music.hexdigest()==MUSIC_SHA, 'staged soundtrack changed')
            require(len(records)==size and total <= MAX_TOTAL and len(names)<=MAX_COUNT, 'pack limits')
            f.seek(0)
            f.write(HEADER.pack(MAGIC,len(names),total,size,zlib.crc32(records),hashlib.sha256(records).digest()))
            f.write(records)
            f.flush()
            os.fsync(f.fileno())
        pending.replace(archive)
    print(f'Packed {len(names)} files in {archive.stat().st_size} bytes at {archive}',flush=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--disc',type=Path,default=DISC)
    parser.add_argument('--out',type=Path,default=OUT)
    parser.add_argument('--stage-only',action='store_true')
    arg = parser.parse_args()
    os.umask(0o077)
    files = stage(arg.disc,arg.out)
    if not arg.stage_only:
        pack(arg.out/'game',files,arg.out/'assets/retail.nbp')
