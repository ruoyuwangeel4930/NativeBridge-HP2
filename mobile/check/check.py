"""Run from NativeBridge using out/upstream/.venv/bin/python -B mobile/check/check.py."""
from collections import Counter
from pathlib import Path
import hashlib
import json
import re
import struct
import subprocess
import sys

import pefile

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'out/mobile/check'
sys.path.insert(0, str(ROOT / 'mobile/data'))
from pack import DISC, IMAGE, select_image
sys.path.insert(0, str(ROOT / 'oss/port'))
import imports as audit

WS_NAMES = {int(n): name for n, name in re.findall(
    r'\bWSA\(\s*(\d+)\s*,\s*(\w+)\s*\)', (ROOT/'mobile/imports/extra.c').read_text())}
FIXED = {'DebugBreak', 'GetDoubleClickTime', 'GetCaretBlinkTime', 'GetKeyboardLayout',
         'SystemParametersInfoA', 'GetWindowDC', 'dsound.dll#6'}
FIXED.update(re.findall(r'\{\s*"([^"]+)",\s*r[01]_\d+\s*}', (ROOT/'hp2/shims.c').read_text()))


def require(ok, what):
    if not ok:
        raise ValueError(what)


def sha(path):
    require(path.is_file() and not path.is_symlink() and 0 < path.stat().st_size <= 16 << 20, 'bad source')
    return hashlib.sha256(path.read_bytes()).hexdigest()


def preflight(data):
    """Check every offset the loader will follow before handing it the original file."""
    with pefile.PE(data=data, fast_load=True) as p:
        h, f = p.OPTIONAL_HEADER, p.FILE_HEADER
        require(f.Machine == 0x14c and h.Magic == 0x10b and f.SizeOfOptionalHeader == 224, 'PE32 expected')
        require(0 < f.NumberOfSections == len(p.sections) <= 96 and len(h.DATA_DIRECTORY) == 16, 'PE directory sizes')
        require(p.DOS_HEADER.e_lfanew + 248 + 40 * len(p.sections) <= h.SizeOfHeaders <= len(data), 'headers')
        size = h.SizeOfImage
        require(h.SizeOfHeaders < size <= 64 << 20 and not size % 4096, 'invalid image size')
        require(0x10000 <= h.ImageBase <= (1 << 32) - size and not h.ImageBase % 65536, 'image base')
        require(h.AddressOfEntryPoint < size and not h.DATA_DIRECTORY[13].VirtualAddress, 'entry or delay imports')
        image = bytearray(size)
        image[:h.SizeOfHeaders] = data[:h.SizeOfHeaders]
        prev = h.SizeOfHeaders
        for s in p.sections:
            v, n, off, raw = s.VirtualAddress, s.Misc_VirtualSize, s.PointerToRawData, s.SizeOfRawData
            require(prev <= v <= v+n <= size and off+raw <= len(data), 'section outside file/image')
            prev = v+n
            k = min(raw, n)
            image[v:v+k] = data[off:off+k]

        def at(off, n):
            require(0 < off <= size-n, 'address outside image')
            return off

        def name(off, limit=255):
            at(off, 1)
            end = image.find(b'\x00', off, off+limit+1)
            require(end > off, 'invalid name')
            s = image[off:end].decode('ascii')
            require(s.isprintable() and not any(c.isspace() for c in s), 'invalid name characters')
            return s

        d = h.DATA_DIRECTORY[1]
        start = at(d.VirtualAddress, d.Size)
        require(20 <= d.Size <= 20 * 256, 'invalid directory length')
        slots = []
        for pos in range(start, start + d.Size - 19, 20):
            ilt, _, _, dll, iat = struct.unpack_from('<5I', image, pos)
            if not dll:
                break
            dll = name(dll, 80).lower()
            ilt = ilt or iat
            require(ilt and iat, 'missing thunk')
            for i in range(8193):
                val, = struct.unpack_from('<I', image, at(ilt + i * 4, 4))
                target = at(iat + i * 4, 4)
                if not val:
                    break
                key = dll+'#'+str(val & 65535) if val >> 31 else name(at(val, 3)+2)
                slots.append((target, dll, key))
                require(len(slots) <= 8192, 'too many imports')
            else:
                raise ValueError('unterminated lookup table')
        else:
            raise ValueError('unterminated directory')
        p.parse_data_directories(directories=[1])
        independent = []
        for dll in p.DIRECTORY_ENTRY_IMPORT:
            module = dll.dll.decode('ascii').lower()
            for item in dll.imports:
                # pefile supplies a friendly name even for some ordinal imports.
                # Keep the actual key, then verify the human-readable alias independently.
                if item.import_by_ordinal and module == 'ws2_32.dll':
                    require(item.name and WS_NAMES.get(item.ordinal) == item.name.decode('ascii'),
                            f'Winsock ordinal {item.ordinal} mapped to the wrong handler')
                key = module+'#'+str(item.ordinal) if item.import_by_ordinal else item.name.decode('ascii')
                independent.append((item.address-h.ImageBase, module, key))
        require(independent == slots and len({r for r, _, _ in slots}) == len(slots), 'import list disagreement')
        return (h.ImageBase, size, h.ImageBase+h.AddressOfEntryPoint), slots


def classification(provider, name, registry, bodies):
    if provider == 'missing':
        return 'missing'
    if provider == 'extra':
        if name in ('accept', 'gethostbyaddr', 'shutdown', 'ImmDestroyContext',
                    'ws2_32.dll#1', 'ws2_32.dll#22', 'ws2_32.dll#51'):
            return 'fixed_or_unsupported'
        return 'limited'
    if provider == 'shims':
        return 'fixed_or_unsupported' if name in FIXED else 'limited'
    if provider in ('d3d8', 'timers', 'pad'):
        return 'adapter'
    candidates = [r for r in registry.get(name, ()) if r[0] == provider]
    if len(candidates) != 1:
        return 'review'
    table, src, handler = candidates[0]
    if audit.stub_reason(handler, bodies.get((src, handler), '')):
        return 'fixed_or_unsupported'
    return 'limited' if handler in audit.LIMITS else 'untested'


def run(image, expected, label, registry, bodies):
    require(sha(image) == expected, 'source hash mismatch')
    data = image.read_bytes()
    require(hashlib.sha256(data).hexdigest() == expected, 'source changed')
    (base, size, entry), rows = preflight(data)
    payload = f'{base} {size} {entry} {len(rows)}\n' + ''.join(f'{r} {n}\n' for r, _, n in rows)
    summary = {'sha256':expected, 'slots':len(rows), 'dlls':len({m for _, m, _ in rows}),
               'verified_ws2_aliases':sum(key.startswith('ws2_32.dll#') for _, _, key in rows)}
    for binary in ['bind', 'bind-extra']:
        p = subprocess.run([OUT/binary, image],input=payload,stdout=subprocess.PIPE,text=True,check=True,timeout=15)
        output = p.stdout.splitlines()
        require(len(output) == len(rows) and sha(image) == expected, 'wrong slot count or changed source')
        details = []
        for (rva, dll, key), line in zip(rows, output):
            idx, name, owner = line.split('\t')
            require(int(idx)==rva and name==key, 'IAT mismatch')
            what = classification(owner, key, registry, bodies)
            details.append({'dll':dll, 'name':key, 'source':owner, 'classification':what})
        counts = Counter(row['classification'] for row in details)
        summary[binary] = {'nonzero_checked':len(rows)-counts['missing'], 'counts':dict(counts),
            'missing':[row['name'] for row in details if row['source']=='missing']}
        (OUT/(label+'-'+binary+'.json')).write_text(json.dumps(details,indent=2)+'\n')
    return summary


def main():
    image = DISC / select_image(DISC)
    reg = audit.read_registry()
    results = {'platform':'macOS', 'guest_executed':False, 'shim_invoked':False,
        'scope':'Static IAT resolution only. Classification heuristics do not prove API behavior.',
        'supported':run(image, IMAGE, 'supported', *reg)}
    report = json.dumps(results,indent=2)+'\n'
    (OUT/'iat.json').write_text(report)
    print(report)
    require(not results['supported']['bind-extra']['missing'], 'unresolved IAT entries')


if __name__ == '__main__':
    main()
