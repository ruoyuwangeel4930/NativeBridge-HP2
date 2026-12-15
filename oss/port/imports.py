#!/usr/bin/env python3
"""Read only PE32/i386 metadata and the local, pinned PCRecomp registration tables.

Run from NativeBridge with out/upstream/.venv/bin/python -B oss/port/imports.py FILE.exe
Only import metadata and source-level candidates are emitted. No PE code is run.
"""
import argparse
from collections import Counter, defaultdict
import hashlib
import json
import os
from pathlib import Path
import re
import sys

import pefile

ROOT = Path(__file__).resolve().parents[2]
HLE = Path(os.environ.get("PCRECOMP_DIR", ROOT / "out/upstream/pcrecomp-main")) / "runtime/win32hle"
DX = ROOT / "out/dx-local/dxvk-2.6.1/src"
STATES = ("name_match", "ordinal_match", "stub", "missing", "dxvk_candidate", "review")
# Source tables span DLLs, and named imports in win32hle have one global
# namespace. Only accept a name from an expected table, and flag coincidences.
TABLES = {
    "kernel32": {"kernel32", "kernel32_ext", "kernel32_crt", "module"},
    "user32": {"user32", "gdidc", "module"}, "gdi32": {"gdi32", "gdidc"},
    "imm32": {"user32"}, "shell32": {"advapi32"}, "comctl32": {"advapi32"},
    "version": {"advapi32"}, "ws2_32": {"wsock32"}, "oleaut32": {"ole32"},
    "ole32": {"ole32", "storage"}, "mss32": {"mss"}, "binkw32": {"bink"},
}
# Manually reviewed non-functional paths in the pinned runtime, in addition
# to common return-only/error shims below. Absence here does NOT imply parity.
STUBS = {
    "s_ShellExecuteA": "host shell unavailable",
    "k_RaiseException": "terminates instead of dispatching guest exceptions",
    "k_FlushFileBuffers": "checks descriptor without flushing",
    "k_SetHandleCount": "only echoes requested count",
    "k_GetConsoleMode": "always fails",
    "k_GetNumberOfConsoleInputEvents": "always fails",
    "k_DuplicateHandle": "only copies the original handle",
}
LIMITS = {
    "u_MessageBoxA": "logs text and chooses a button automatically",
    "k_GetProcAddress": "resolves only registered system module entries",
    "k_LoadLibraryA": "module mapping is not DLL execution",
    "k_GlobalAlloc": "fixed-address allocation only",
    "x_DirectInputCreateA": "keyboard and mouse path, no verified phone controller",
    "g_GetDeviceCaps": "limited framebuffer properties",
    "m_timeGetDevCaps": "fixed range",
}
# A constant-return pseudo-handle or emulated locale is legitimate for these queries.
FIXED = {"k_GetCurrentProcess", "k_GetCurrentThread", "k_GetACP", "k_GetOEMCP",
         "k_GetUserDefaultLCID", "u_GetDesktopWindow"}
TABLE = re.compile(r"const\s+win32hle_shim\s+win32hle_(\w+)\[\]\s*=\s*\{(.*?)\{\s*0\s*,\s*0\s*\}\s*,?\s*\};", re.S)
ROW = re.compile(r'(?:\{|(SHIM2|AUT)\(\s*(\d+)\s*,)\s*"([^"]+)"\s*,\s*(\w+)\s*[})]')
ALIAS = {"SHIM2": "wsock32.dll", "AUT": "oleaut32.dll"}
FUNCTION = re.compile(r"\bvoid\s+(\w+)\s*\(\s*void\s*\)\s*\{([^{}]*)\}", re.S)


def read_registry():
    sources = {p.name: re.sub(r"/\*.*?\*/", "", p.read_text(), flags=re.S)
               for p in sorted(HLE.glob("*.c")) if not p.name.endswith("_selftest.c")}
    if "host.c" not in sources:
        raise ValueError(f"PCRecomp runtime unavailable: {HLE}")
    enabled = re.findall(r"win32hle_register\(\s*win32hle_(\w+)\s*\)", sources["host.c"])
    found, registry, bodies = set(), defaultdict(set), {}
    for file, source in sources.items():
        # Skip the Windows-only no-network branch; this audit targets POSIX.
        if file == "wsock32.c":
            source = source.split("#else", 1)[-1]
        for fn, body in FUNCTION.findall(source):
            bodies[file, fn] = " ".join(body.split())
        for table, rows in TABLE.findall(source):
            if table not in enabled:
                continue
            found.add(table)
            for macro, number, name, fn in ROW.findall(rows):
                hit = (table, file, fn)
                registry[name].add(hit)
                if macro:
                    registry[ALIAS[macro] + "#" + number].add(hit)
    if not enabled or found != set(enabled):
        raise ValueError("Unparsed PCRecomp shim table(s): " + str(sorted(set(enabled) - found)))
    return registry, bodies


def stub_reason(fn, body):
    if fn in STUBS:
        return STUBS[fn]
    if re.search(r"_(?:not_implemented_|notimpl_|fail_|ret[01]_|badhandle|none)\d+$", fn):
        return "shared stub handler"
    if "ERROR_CALL_NOT_IMPLEMENTED" in body:
        return "not implemented"
    if fn not in FIXED and re.fullmatch(
            r"RETV\(\d+\);|RET\((?:[0-9a-fA-Fx]+u?|[A-Z][A-Z_0-9]*),\s*\d+\);", body):
        return "no operation or fixed response"
    return None


def classify(dll, name, ordinal, registry, bodies):
    key = name if ordinal is None else f"{dll}#{ordinal}"
    result = {"registry_key": key}
    hits = sorted(registry.get(key, ()))
    if not hits:
        if (dll, name) in {("d3d8.dll", "Direct3DCreate8"), ("d3d9.dll", "Direct3DCreate9"),
                           ("d3d9.dll", "Direct3DCreate9Ex")}:
            path = DX / dll[:-4] / (dll[:-4] + "_main.cpp")
            result.update(status="dxvk_candidate", source=path.name,
                          source_confirmed=bool(path.is_file() and re.search(
                              r"__stdcall\s+" + name + r"\s*\(", path.read_text())))
        else:
            result["status"] = "missing"
        return result
    table, file, fn = hits[0]
    result.update(table=table, source=file, handler=fn)
    module = dll.removesuffix(".dll")
    if len(hits) > 1 or table == "bink":
        return dict(result, status="review", reason="multiple or conditional registrations")
    if ordinal is None and (not dll.endswith(".dll") or table not in TABLES.get(module, {module})):
        return dict(result, status="review", reason="same name outside the expected DLL tables")
    reason = stub_reason(fn, bodies.get((file, fn), ""))
    if reason:
        return dict(result, status="stub", reason=reason)
    if fn in LIMITS:
        result["limitation"] = LIMITS[fn]
    result["status"] = "name_match" if ordinal is None else "ordinal_match"
    return result


def counts(items):
    tally = Counter(item["status"] for item in items)
    return {state: tally[state] for state in STATES}


def audit(path):
    registry, bodies = read_registry()
    groups = defaultdict(list)
    directories = [(1, "DIRECTORY_ENTRY_IMPORT", "normal"),
                   (13, "DIRECTORY_ENTRY_DELAY_IMPORT", "delay")]
    with pefile.PE(str(path), fast_load=True) as pe:
        if pe.FILE_HEADER.Machine != 0x14C or pe.OPTIONAL_HEADER.Magic != 0x10B:
            raise ValueError("expected PE32 i386")
        pe.parse_data_directories(directories=[number for number, _, _ in directories])
        for number, attribute, kind in directories:
            entries = getattr(pe, attribute, [])
            dirs = pe.OPTIONAL_HEADER.DATA_DIRECTORY
            if number < len(dirs) and dirs[number].VirtualAddress and not entries:
                raise ValueError(f"failed to parse {kind} imports")
            for descriptor in entries:
                dll = descriptor.dll.decode("ascii").lower()
                for imp in descriptor.imports:
                    name = imp.name.decode("ascii") if imp.name else None
                    ordinal = None if name else imp.ordinal
                    if not name and ordinal is None:
                        raise ValueError(f"missing import name and ordinal in {dll}")
                    match = classify(dll, name, ordinal, registry, bodies)
                    groups[dll].append(dict(symbol=name or f"ordinal_{ordinal}", ordinal=ordinal,
                                            directory=kind, **match))
        warning_count = len(pe.get_warnings())
    dlls = {}
    for dll, rows in sorted(groups.items()):
        rows.sort(key=lambda r: (r["symbol"], r["directory"]))
        gaps = [r["symbol"] for r in rows if r["status"] not in ("name_match", "ordinal_match")]
        dlls[dll] = dict(total=len(rows), counts=counts(rows), uncovered=gaps, imports=rows)
    flat = [r for rows in groups.values() for r in rows]
    with path.open("rb") as f:
        digest = hashlib.file_digest(f, "sha256").hexdigest()
    return dict(sha256=digest, format="PE32 i386", executed=False, linked=False,
                scope="Static import slots only. Name/ordinal matches are registration candidates, "
                      "not proof of functioning APIs. Known stubs, unresolved names, review items "
                      "and DXVK candidates are listed as uncovered. COM calls and runtime lookups excluded.",
                parse_warning_count=warning_count, total=len(flat), dll_count=len(dlls),
                counts=counts(flat), delay_import_count=sum(r["directory"] == "delay" for r in flat),
                uncovered=[dll + "!" + name for dll, group in dlls.items() for name in group["uncovered"]],
                dlls=dlls)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("pe", type=Path)
    args = parser.parse_args()
    try:
        print(json.dumps(audit(args.pe), indent=2))
    except (OSError, ValueError, pefile.PEFormatError) as exc:
        print(f"Import audit failed: {exc}", file=sys.stderr)
        sys.exit(1)
