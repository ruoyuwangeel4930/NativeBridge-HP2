#!/usr/bin/env python3
"""Audit PCRecomp symbol coverage in Android AArch64 relocatables, without executing any target."""
import argparse
from collections import Counter
import json
import os
from pathlib import Path
import re
import subprocess
import sys


SUB = re.compile(r"sub_([0-9a-fA-F]{8})")
NM_ROW = re.compile(r"^.*?: (.+) (\S) [0-9A-Fa-f]+ [0-9A-Fa-f]+$")
DEFAULT_NDK = "27.1.12297006"


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def address(value):
    if isinstance(value, str):
        value = int(value, 0)
    require(type(value) is int and 0 <= value <= 0xffffffff, "expected an unsigned 32-bit VA")
    return value


def symbol(va):
    return f"sub_{va:08X}"


def names(values):
    return [symbol(va) for va in sorted(values)]


def catalog(path):
    records = json.loads(path.read_text(encoding="utf-8"))
    if isinstance(records, dict):
        records = records.get("functions")
    require(isinstance(records, list), "catalog must contain a functions array")
    kinds = {}
    for row in records:
        if isinstance(row, dict):
            va = address(row.get("address_int", row.get("address")))
            kind = row.get("entry_kind", "unclassified")
        else:
            va, kind = address(row), "unclassified"
        require(kind in ("start", "alias", "unclassified"), "unknown catalog entry_kind")
        require(va not in kinds, "duplicate catalog VA")
        kinds[va] = kind
    return kinds


def entries(path):
    records = json.loads(path.read_text(encoding="utf-8"))
    require(isinstance(records, list), "entries must be an array of VAs")
    values = {address(v) for v in records}
    require(len(values) == len(records), "duplicate entry VA")
    return values


def llvm(binary, *args):
    r = subprocess.run([str(binary), *map(str, args)], stdout=subprocess.PIPE,
                       stderr=subprocess.PIPE, encoding="utf-8", errors="replace",
                       env=dict(os.environ, LC_ALL="C"), check=False, timeout=180)
    require(not r.returncode, f"{binary.name} failed: {r.stderr[:400]}")
    require(not r.stderr.strip(), f"{binary.name} warning: {r.stderr[:400]}")
    return r.stdout


def android_tools(args):
    sdk = os.environ.get("ANDROID_HOME") or os.environ.get("ANDROID_SDK_ROOT") or Path.home() / "Library/Android/sdk"
    ndk = os.environ.get("ANDROID_NDK_HOME") or os.environ.get("ANDROID_NDK_ROOT") or Path(sdk) / "ndk" / DEFAULT_NDK
    tag = "darwin-x86_64" if sys.platform == "darwin" else "linux-x86_64"
    prebuilt = Path(ndk) / "toolchains/llvm/prebuilt" / tag
    tools = Path(os.environ.get("LLVM_BIN", prebuilt / "bin"))
    nm = (args.nm or tools / "llvm-nm").absolute()
    readelf = nm.with_name("llvm-readelf")
    libc = args.libc or nm.parent.parent / "sysroot/usr/lib/aarch64-linux-android" / str(args.api) / "libc.so"
    for path in [nm, readelf, libc]:
        require(path.is_file(), f"missing NDK file: {path}")
    public = {line.split("@", 1)[0] for line in llvm(
        nm, "-D", "--defined-only", "--extern-only", "--format=just-symbols", libc
    ).splitlines()}
    require({"malloc", "memcpy"} <= public, "invalid Android libc export table")
    return nm, readelf, public


def read_symbols(paths, nm, readelf):
    """Whole-input view: not lazy archive extraction, no host code is linked."""
    external, weak, defined, code, local, data = set(), set(), set(), set(), set(), set()
    strong = Counter()
    objects = 0
    files = [p.resolve(strict=True) for p in paths]
    require(len(files) == len(set(files)), "duplicate object path")
    for p in files:
        require(p.is_file(), "expected regular object/archive file")
        with p.open("rb") as f:
            magic = f.read(8)
        require(magic.startswith(b"\x7fELF") or magic == b"!<arch>\n",
                "expected ELF or a regular archive, not bitcode or thin archives")
    for i in range(0, len(files), 64):
        batch = files[i:i+64]
        headers = llvm(readelf, "--file-header", "--wide", *batch)
        number = headers.count("ELF Header:")
        require(number >= len(batch), "missing ELF headers")
        for key, required in (("Class", "ELF64"), ("Data", "2's complement, little endian"),
                              ("Machine", "AArch64"), ("Type", "REL (Relocatable file)")):
            items = re.findall(r"^\s*" + key + r":\s*([^\n]+)$", headers, re.M)
            require(len(items) == number and all(v.strip() == required for v in items),
                    f"expected Android AArch64 relocatables ({key} must be {required})")
        objects += number
        table = llvm(nm, "--no-sort", "--no-demangle", "--no-llvm-bc",
                     "--format=posix", "--print-file-name", "--quiet", *batch)
        for row in table.splitlines():
            if not row.strip():
                continue
            matched = NM_ROW.fullmatch(row)
            require(matched is not None, "unrecognized llvm-nm record")
            name, kind = matched.groups()
            if kind == "U":
                external.add(name)
            elif kind in ("w", "v"):
                weak.add(name)
            elif kind == "t":
                if SUB.fullmatch(name):
                    local.add(name)
            elif kind.isupper() or kind == "u":
                defined.add(name)
                if kind not in ("W", "V", "C", "u"):
                    strong[name] += 1
                if SUB.fullmatch(name):
                    (code if kind in ("T", "W") else data).add(name)
    # Resolution is by exact external spelling. Local labels cannot satisfy another object's U.
    return (objects, code, local, data, external - defined, weak - external - defined,
            sorted(k for k, n in strong.items() if n > 1))


def report(args):
    kinds = catalog(args.catalog)
    requested = entries(args.entries)
    nm, readelf, libc = android_tools(args)
    count, functions, local, other, needed, weak, duplicates = read_symbols(args.objects, nm, readelf)
    compiled = {int(SUB.fullmatch(s)[1], 16) for s in functions}
    aliases = {a for a in kinds if kinds[a] == "alias"}
    starts = {a for a in kinds if kinds[a] == "start"}
    known = set(kinds)
    unclassified = known - aliases - starts
    missing = requested - compiled
    unresolved_sub = {s for s in needed if SUB.fullmatch(s)}
    system = {s for s in needed - unresolved_sub if s.split("@", 1)[0] in libc}
    runtime = needed - unresolved_sub - system
    issues = []
    for problem, condition in [
            ("empty_dispatch_list", not requested),
            ("entry_not_in_dispatch_list", args.entry not in requested),
            ("entry_not_compiled", args.entry not in compiled),
            ("missing_compiled_entries", bool(missing)),
            ("unresolved_sub_symbols", bool(unresolved_sub)),
            ("unresolved_non_libc", bool(runtime)),
            ("duplicate_strong_definitions", bool(duplicates)),
            ("non_code_sub_symbols", bool(other))]:
        if condition:
            issues.append(problem)
    return {
        "format": "ELF64 little-endian AArch64 relocatable",
        "objects": count,
        "api": args.api,
        "status": "incomplete" if issues else "complete",
        "issues": issues,
        "entry": {"va": f"0x{args.entry:08X}", "symbol": symbol(args.entry),
                  "in_catalog": args.entry in known, "in_entries": args.entry in requested,
                  "compiled": args.entry in compiled},
        "catalog": {"total": len(kinds), "starts": len(starts), "aliases": len(aliases),
                    "unclassified": len(unclassified), "compiled_starts": len(starts & compiled),
                    "compiled_aliases": len(aliases & compiled),
                    "compiled_unclassified": len(unclassified & compiled),
                    "not_in_entries": names(known - requested)},
        "entries": {"total": len(requested), "compiled": len(requested & compiled),
                    "outside_catalog": len(requested - known),
                    "compiled_outside_catalog": len((requested - known) & compiled),
                    "missing_count": len(missing), "missing": names(missing)},
        "symbols": {"defined_sub": len(functions), "distinct_sub_vas": len(compiled),
                    "outside_entries": names(compiled - requested),
                    "local_sub": sorted(local), "non_code_sub": sorted(other),
                    "duplicate_strong": duplicates},
        "unresolved": {"strong_count": len(needed), "weak_optional_count": len(weak),
                       "non_libc_count": len(runtime), "libc_count": len(system),
                       "sub_count": len(unresolved_sub), "sub": sorted(unresolved_sub),
                       "libc": sorted(system), "non_libc": sorted(runtime),
                       "weak_optional": sorted(weak)},
        "scope": "Symbol audit only. Catalog aliases are labels, not a count of generated stub bodies."
    }


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--catalog", type=Path, required=True)
    p.add_argument("--entries", type=Path, required=True)
    p.add_argument("--entry", type=address, required=True, help="original 32-bit entry VA, decimal or 0x-prefixed")
    p.add_argument("--api", type=int, default=28, help="Android libc stub API level (default 28)")
    p.add_argument("--nm", type=Path, help="NDK llvm-nm; llvm-readelf must be beside it")
    p.add_argument("--libc", type=Path, help="override the NDK Android API libc.so stub path")
    p.add_argument("--strict", action="store_true", help="exit 2 if required symbols are missing")
    p.add_argument("objects", type=Path, nargs="+", help="AArch64 ELF .o or normal .a")
    args = p.parse_args()
    result = report(args)
    print(json.dumps(result, sort_keys=True, indent=2))
    return 2 if args.strict and result["issues"] else 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (ValueError, OSError, subprocess.SubprocessError) as err:
        sys.exit(f"check_symbols: {err}")
