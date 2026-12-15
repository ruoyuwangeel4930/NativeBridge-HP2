#!/usr/bin/env python3
"""Static PE32 media import references. Report only aggregate counts, never execute code."""
import argparse
from bisect import bisect_left
from collections import defaultdict
import hashlib
import json
from pathlib import Path
import re
import sys

from capstone import Cs, CS_ARCH_X86, CS_MODE_32
from capstone.x86 import X86_OP_MEM
import pefile


MEDIA = {"d3d8.dll", "d3d9.dll", "dinput.dll", "dinput8.dll", "dsound.dll", "ddraw.dll"}
# Matches only a virtual address in a PCRecomp instruction comment.
COMMENT = re.compile(rb"/\*\s*0x([0-9A-Fa-f]{8}):")
FORMS = re.compile(rb"(?=\xff(?:[\x15\x25]|[\x14\x24]\x25))")


def require(ok, reason):
    if not ok:
        raise ValueError(reason)


def graph(catalog, entry):
    reached, todo = set(), [entry]
    while todo:
        va = todo.pop()
        if va in reached or va not in catalog:
            continue
        reached.add(va)
        todo.extend(catalog[va]["calls_to"])
    return reached


def collect_imports(pe):
    slots = {}
    for dll in getattr(pe, "DIRECTORY_ENTRY_IMPORT", ()):
        lib = dll.dll.decode("ascii").lower()
        for imp in dll.imports:
            name = imp.name.decode("ascii") if imp.name else "#" + str(imp.ordinal)
            if lib not in MEDIA and not (lib == "winmm.dll" and
                                        name.lower().startswith(("mixer", "wave", "midi", "joy"))):
                continue
            require(imp.address not in slots, "duplicate media IAT slot")
            slots[imp.address] = lib + "!" + name
    return slots


def find_sites(base, text, slots):
    """Only plain absolute 32-bit memory operands. Byte coincidences are insufficient."""
    dec = Cs(CS_ARCH_X86, CS_MODE_32)
    dec.detail = True
    sites = {}
    for match in FORMS.finditer(text):
        off = match.start()
        n = 6 if text[off+1] in (0x15, 0x25) else 7
        if off + n > len(text):
            continue
        slot = int.from_bytes(text[off+n-4:off+n], "little")
        if slot not in slots:
            continue
        pc = base + off
        ins = next(dec.disasm(text[off:off+n], pc, count=1), None)
        if not ins or ins.size != n or ins.mnemonic not in ("call", "jmp"):
            continue
        if len(ins.operands) != 1 or ins.operands[0].type != X86_OP_MEM:
            continue
        op = ins.operands[0]
        if (op.size == 4 and not (op.mem.base or op.mem.index or op.mem.segment)
                and (op.mem.disp & 0xffffffff) == slot):
            sites[pc] = (slots[slot], ins.mnemonic)
    return sites


def local_sites(dec, text, base, start, end, candidates):
    """Walk direct intraprocedural edges from the catalog start, within its extent."""
    work, seen, owners, found = [start], set(), {}, set()
    while work:
        pc = work.pop()
        if not start <= pc < end or pc in seen:
            continue
        for addr, size, mnemonic, operand in dec.disasm_lite(text[pc-base:end-base], pc):
            if addr in seen:
                break
            seen.add(addr)
            # Decline ambiguous overlapping streams within this candidate.
            for byte in range(addr, addr + size):
                if owners.setdefault(byte, addr) != addr:
                    return set()
            if addr in candidates and mnemonic == candidates[addr][1]:
                found.add(addr)
            if mnemonic.startswith(("j", "loop")):
                try:
                    dest = int(operand, 0)
                except ValueError:
                    dest = None
                if dest is not None and start <= dest < end:
                    work.append(dest)
                if mnemonic in ("jmp", "ljmp"):
                    break
            elif mnemonic.startswith(("ret", "iret", "int", "ud2", "hlt", "ljmp", "lcall")):
                break
    return found


def summarize(path, run):
    require(path.stat().st_size <= 32 << 20, "input exceeds 32 MiB")
    data = path.read_bytes()
    digest = run / "input.sha256"
    if digest.exists():
        require(hashlib.sha256(data).hexdigest() == digest.read_text().strip(), "input/run mismatch")
    doc = json.loads((run / "catalog.json").read_text())
    functions = {r["address"]: r for r in doc["functions"]}
    require(len(functions) == len(doc["functions"]), "ambiguous catalog")
    entries = set(json.loads((run / "entries.json").read_text()))
    with pefile.PE(data=data, fast_load=True) as pe:
        require(pe.FILE_HEADER.Machine == 0x14c and pe.OPTIONAL_HEADER.Magic == 0x10b, "expected i386 PE32")
        image = pe.OPTIONAL_HEADER.ImageBase
        entry = image + pe.OPTIONAL_HEADER.AddressOfEntryPoint
        require(image == doc["image_base"] and entry in functions, "incompatible catalog")
        pe.parse_data_directories(directories=[pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_IMPORT"]])
        slots = collect_imports(pe)
        ranges = []
        for section in pe.sections:
            if not section.IMAGE_SCN_MEM_EXECUTE or section.IMAGE_SCN_MEM_WRITE:
                continue
            width = min(section.Misc_VirtualSize, section.SizeOfRawData)
            offset = section.PointerToRawData
            require(offset + width <= len(data), "truncated section")
            ranges.append((image + section.VirtualAddress, data[offset:offset+width]))
    reachable = graph(functions, entry)
    generated = set()
    units = sorted((run / "gen").glob("recomp_[0-9]*.c"))
    require(units, "missing PCRecomp units")
    for unit in units:
        require(unit.stat().st_size <= 128 << 20, "translation unit too large")
        generated.update(int(m[1], 16) for m in COMMENT.finditer(unit.read_bytes()))
    require(generated, "no instruction-address annotations")
    dec = Cs(CS_ARCH_X86, CS_MODE_32)
    confirmed, owner = {}, defaultdict(set)
    for base, text in ranges:
        possible = find_sites(base, text, slots)
        if not possible:
            continue
        ordered = sorted(possible)
        for va, row in functions.items():
            end = row["end"]
            if not base <= va < end <= base + len(text):
                continue
            first = bisect_left(ordered, va)
            if first == len(ordered) or ordered[first] >= end:
                continue
            for pc in local_sites(dec, text, base, va, end, possible):
                confirmed[pc] = possible[pc]
                owner[pc].add(va)
    imports = {}
    for key in sorted(set(slots.values())):
        points = {pc for pc, (name, _) in confirmed.items() if name == key}
        along = {pc for pc in points if owner[pc] & reachable}
        emitted = points & generated
        imports[key] = {
            "sites": len(points), "call": sum(confirmed[p][1] == "call" for p in points),
            "jmp": sum(confirmed[p][1] == "jmp" for p in points),
            "generated_comment_sites": len(emitted),
            "entry_calls_to_sites": len(along),
            "entry_calls_to_call": sum(confirmed[p][1] == "call" for p in along),
            "entry_calls_to_jmp": sum(confirmed[p][1] == "jmp" for p in along),
            "entry_calls_to_and_generated_sites": len(along & emitted),
            "visible_from_entry_calls_to": bool(along),
        }
    return {"static_only": True, "executed": False, "catalog_count": len(functions),
            "entry_in_dispatch_table": entry in entries, "dispatch_entries": len(entries),
            "entry_calls_to_candidates": len(reachable),
            "entry_calls_to_dispatch_candidates": len(reachable & entries),
            "generated_instruction_comment_addresses": len(generated),
            "distinct_media_sites": len(confirmed),
            "generated_comment_media_sites": sum(site in generated for site in confirmed),
            "entry_calls_to_media_sites": sum(bool(owner[site] & reachable) for site in confirmed),
            "entry_calls_to_and_generated_media_sites": sum(bool(owner[site] & reachable)
                                                            for site in confirmed if site in generated),
            "imports": imports,
            "limits": "Direct catalog calls_to closure and local direct-branch decoding only. Static references and comment coverage do not establish execution. Ordinals are not inferred."}


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("exe", type=Path)
    p.add_argument("run", type=Path)
    args = p.parse_args()
    try:
        print(json.dumps(summarize(args.exe, args.run), sort_keys=True, indent=2))
    except (ValueError, OSError, pefile.PEFormatError) as err:
        sys.exit(str(err))
