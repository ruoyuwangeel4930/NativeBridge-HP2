#!/usr/bin/env python3
"""Build a replacement HLE archive using only registered, audited upstream code."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys
sys.dont_write_bytecode = True
import build as core

EXTRA = None
TABLES = {
    "user32": "34f13d48bab2d80d5ad512cda52e4e109d0c8a1ae7b2a4cd6e91580391931ec1",
    "gdi32": "a094315b25a0aa640fc308340da8502b644447b2183c0f3e1e15da4d3ee8a7e3",
    "gdidc": "b72716040fea00f4a15e0b637310a0e5d045dd42e9a142679a82f6098bd3e605",
}
# Only these handlers have been reviewed against the pinned upstream source.
# Exclude MessageBoxA (answers automatically), GetDesktopWindow (constant
# pseudo-handle), and DeleteObject (requires TTF_CloseFont and font state).
AUDIT = {
    "user32": set("""BeginPaint BringWindowToTop CharUpperA ClientToScreen CreateDialogParamA
        CreateWindowExA DefWindowProcA DestroyWindow DispatchMessageA EndPaint GetActiveWindow
        GetAsyncKeyState GetClientRect GetCursorPos GetDlgItem GetDlgItemTextA GetForegroundWindow
        GetKeyNameTextA GetKeyState GetMessageA GetSystemMetrics GetWindowLongA KillTimer LoadCursorA
        MoveWindow PeekMessageA PostMessageA PostQuitMessage RegisterClassA RegisterClassExA
        ScreenToClient SendMessageA SetActiveWindow SetCursor SetCursorPos SetDlgItemTextA SetFocus
        SetForegroundWindow SetRect SetTimer SetWindowLongA SetWindowPos SetWindowTextA
        SetWindowsHookExA ShowCursor ShowWindow TranslateMessage UnhookWindowsHookEx UpdateWindow""".split()),
    "gdi32": {"GetDeviceCaps", "StretchDIBits", "CreateDIBSection"},
    "gdidc": {"GetStockObject", "ReleaseDC", "GetDC"},
}


def unit(table, entries):
    path = core.HLE / (table + ".c")
    raw = path.read_bytes()
    core.check(hashlib.sha256(raw).hexdigest() == TABLES[table], "Review changed source: " + table)
    src = raw.decode()
    sym = "win32hle_" + table
    definitions = src.split("const win32hle_shim " + sym + "[] = {", 1)[1].split("};", 1)[0]
    mapping = dict(re.findall(r'\{\s*"(\w+)"\s*,\s*(\w+)\s*\}', definitions))
    if table == "gdidc":
        # Verbatim upstream non-font DC and bitmap sections, pinned by file hash.
        # No replacement SDL declarations, font reimplementations or fake return paths.
        lines = src.splitlines(keepends=True)
        spans = [(1, 21), (24, 42), (44, 44), (46, 99), (303, 347),
                 (439, 439), (466, 479), (562, 563)]
        text = "".join("".join(lines[a-1:b]) for a, b in spans)
    else:
        text = f'#define {sym} original_{sym}\n#include "{table}.c"\n#undef {sym}\n'
    text += f"const win32hle_shim {sym}[] = {{\n"
    for key, handler in sorted(entries.items()):
        core.check(mapping.get(key) == handler and handler, f"Unverified handler for {key}")
        text += '    {"' + key + '", ' + mapping[key] + '},\n'
    text += "    {0, 0}\n};\n"
    c = EXTRA / (table + "_selected.c")
    c.write_text(text)
    core.run(core.CC, *core.FLAGS, "-Wno-unused-function", "-c", c, "-o", c.with_suffix(".o"))
    return c.with_suffix(".o")


def main():
    global EXTRA
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("imports", type=Path)
    path = parser.parse_args().imports
    core.check(core.ARCHIVE.is_file(), "Build the base archive with build.py first")
    scan = json.loads(path.read_text())
    EXTRA = path.resolve().parent / 'extra'
    EXTRA.mkdir(exist_ok=True)
    entries = {name: {} for name in TABLES}
    for dll in scan["dlls"].values():
        for row in dll["imports"]:
            name = row.get("table")
            key = row.get("registry_key")
            if row["status"] in {"ordinal_match", "name_match"} and key in AUDIT.get(name, set()):
                entries[name][key] = row["handler"]
    selected = [unit(name, entries[name]) for name in TABLES]
    roots = core.PARTS["input"][1] + ["win32hle_" + name for name in TABLES]
    roots += ["hle_gdi_set_target", "hle_gdi_window_surface", "hle_gdi_window_frame", "hle_is_window"]
    ui = EXTRA / "ui.o"
    core.run(core.BIN / "ld.lld", "-r", "--gc-sections", *["--undefined=" + s for s in roots],
             *selected, core.obj("dinput"), "-o", ui)
    files = [core.obj(n) for n in core.WHOLE + ["host_strict"]] + [ui]
    pending = EXTRA / "pending.a"
    pending.unlink(missing_ok=True)
    core.run(core.BIN / "llvm-ar", "rcsD", pending, *files)
    combined = EXTRA / "combined.o"
    core.run(core.BIN / "ld.lld", "-r", "--whole-archive", pending, "--no-whole-archive", "-o", combined)
    provided = core.symbols(combined, "--defined-only")
    expected = set((core.OUT / "provided.txt").read_text().splitlines()) | set(roots)
    core.check(expected <= provided, f"Lost symbols: {expected - provided}")
    core.check(not any(sym.startswith("original_win32hle_") for sym in provided), "Unfiltered export")
    tests = {}
    for test in core.LINK_TESTS:
        exe = EXTRA / (test + ".arm64")
        core.run(core.CC, *core.FLAGS, core.HLE / (test + "_selftest.c"),
                 "-Wl,--whole-archive", pending, "-Wl,--no-whole-archive",
                 "-Wl,--no-undefined,--no-gc-sections,-z,max-page-size=16384", "-lm", "-ldl", "-o", exe)
        tests[test] = core.check_elf(exe)
    archive = EXTRA / "libwin32hle_extra.a"
    pending.replace(archive)
    white = {k: sorted(v) for k,v in entries.items()}
    (EXTRA / "whitelist.json").write_text(json.dumps(white, indent=2) + "\n")
    (EXTRA / "provided.txt").write_text("\n".join(sorted(provided)) + "\n")
    report = {"input_sha256":scan["sha256"], "tables": {k: len(v) for k,v in white.items()}, "test_links": tests,
              "sha256": hashlib.sha256(archive.read_bytes()).hexdigest(), "executed": False,
              "gameplay_verified": False, "original_core_symbols_preserved": True}
    (EXTRA / "verified.json").write_text(json.dumps(report, indent=2) + "\n")
    print(archive, report["tables"])


if __name__ == "__main__":
    main()
