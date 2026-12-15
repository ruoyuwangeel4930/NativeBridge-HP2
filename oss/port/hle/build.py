#!/usr/bin/env python3
"""Offline API 28 cross-build of PCRecomp's Win32 HLE. No PE or game files used."""
import concurrent.futures
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import subprocess

ROOT = Path(__file__).resolve().parents[3]
RUNTIME = ROOT / "out/upstream/pcrecomp-main/runtime"
HLE = RUNTIME / "win32hle"
OUT = ROOT / "out/isoport-hle"
OBJ = OUT / "objects"
SDK = Path(os.environ.get("ANDROID_SDK_ROOT") or os.environ.get("ANDROID_HOME") or Path.home() / "Library/Android/sdk")
NDK = Path(os.environ.get("ANDROID_NDK_HOME") or SDK / "ndk/27.1.12297006")
BIN = NDK / "toolchains/llvm/prebuilt" / {"Darwin": "darwin-x86_64", "Linux": "linux-x86_64"}[platform.system()] / "bin"
CC = BIN / "aarch64-linux-android28-clang"
FLAGS = ["-std=gnu11", "-O2", "-fPIC", "-fno-strict-aliasing", "-ffunction-sections",
         "-fdata-sections", "-Wall", "-I", RUNTIME / "recomp32", "-I", HLE]

# No source files are modified. Only these whole units enter the final core.
WHOLE = "advapi32 guest_mem hle_path host_lite kernel32 kernel32_crt kernel32_ext lz32 module ole32 pe_loader storage winmm wsock32".split()
# Preserve a subset of the original entry points and their transitive sections.
# The full host auto-registers SDL2-dependent tables. Full user32 needs GDI.
PARTS = {
    "host_strict": (["host"], ["recomp_host_boot", "recomp_host_entry", "recomp_host_run"]),
    "input": (["dinput", "user32"], [
        "win32hle_dinput", "hle_input_key", "hle_input_key_state", "hle_input_cursor",
        "hle_input_mouse", "hle_input_motion", "hle_input_wheel", "hle_input_vk",
        "hle_set_screen_size", "hle_post_message", "hle_msg_pop", "hle_first_hwnd", "hle_set_pump_hook",
    ]),
}
LINK_TESTS = "disk hle_path kernel32_ext lz32 pe_loader storage".split()
DISPATCH = {"recomp_dispatch_count", "recomp_dispatch_table"}
ARCHIVE = OUT / "libwin32hle_core.a"


def check(condition, message):
    if not condition:
        raise SystemExit(message)


def run(*args):
    return subprocess.check_output(args, cwd=OUT, text=True)


def obj(name):
    return OBJ / (name + ".o")


def compile_one(name):
    run(CC, *FLAGS, "-c", HLE / (name + ".c"), "-o", obj(name))


def symbols(path, mode):
    text = run(BIN / "llvm-nm", "-P", "-g", mode, path)
    return {line.split()[0] for line in text.splitlines() if line.strip()}


def check_elf(path):
    text = run(BIN / "llvm-readelf", "-hlWd", path)
    check("AArch64" in text and "ELF64" in text, f"Unexpected architecture: {path}")
    segments = [line.split() for line in text.splitlines() if line.strip().startswith("LOAD ")]
    check(segments and all(int(s[-1], 16) >= 16384 and
          (int(s[1], 16) - int(s[2], 16)) % 16384 == 0 for s in segments), f"Bad alignment: {path}")
    needed = re.findall(r"\(NEEDED\).*\[([^\]]+)\]", text)
    check(needed and set(needed) <= {"libc.so", "libdl.so", "libm.so"}, f"Unexpected dependency: {needed}")
    return needed


def main():
    check((HLE / "win32hle.h").is_file(), "Prepare the pinned PCRecomp source with oss/prepare.py first")
    check(CC.is_file(), f"NDK compiler missing: {CC}")
    OBJ.mkdir(parents=True, exist_ok=True)
    prod = sorted(p for p in HLE.glob("*.c") if not p.name.endswith("_selftest.c"))
    sdl = {p.stem: re.findall(r'^#include <(SDL2/[^>]+)>', p.read_text(), re.M)
           for p in prod if "#include <SDL2/" in p.read_text()}
    check(set(sdl) == {"dsound", "gdidc", "present", "screen"}, "Recheck SDL dependencies")
    compiled = [p.stem for p in prod if p.stem not in sdl]
    jobs = int(os.environ.get("JOBS", min(6, os.cpu_count() or 2)))
    with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as pool:
        list(pool.map(compile_one, compiled))

    for name, (units, roots) in PARTS.items():
        run(BIN / "ld.lld", "-r", "--gc-sections", *["--undefined=" + key for key in roots],
            *map(obj, units), "-o", obj(name))
        check(set(roots) <= symbols(obj(name), "--defined-only"), f"Missing selected symbols in {name}")

    files = list(map(obj, WHOLE + list(PARTS)))
    pending = OUT / "core.pending.a"
    pending.unlink(missing_ok=True)
    run(BIN / "llvm-ar", "rcsD", pending, *files)
    check(run(BIN / "llvm-ar", "t", pending).splitlines() == [p.name for p in files], "Bad archive list")
    merged = OUT / "core_combined.o"
    run(BIN / "ld.lld", "-r", "--whole-archive", pending, "--no-whole-archive", "-o", merged)
    undefined = symbols(merged, "--undefined-only")
    provided = symbols(merged, "--defined-only")
    required = {s for s in undefined if s.startswith(("g_", "win32hle_", "hle_", "recomp_", "SDL_", "TTF_"))}
    check(required == DISPATCH, f"Unexpected runtime references: {sorted(required)}")
    check(not {"recomp_host_init", "recomp_host_boot_permissive", "win32hle_user32"} & provided,
          "Unexpected full host or full UI dependency")
    check({"g_mem_base", "g_esp", "hle_call_guest", "hle_resolve", "win32hle_register",
           "recomp_pe_bind", "recomp_pe_map", "recomp_lookup", "recomp_lookup_import"} <= provided,
          "Incomplete HLE dispatch surface")
    (OUT / "provided.txt").write_text("\n".join(sorted(provided)) + "\n")
    (OUT / "required.txt").write_text("\n".join(sorted(undefined)) + "\n")

    # Check exactly which application symbols a shared Android host has to provide.
    neg = subprocess.run([CC, "-shared", "-Wl,--no-undefined,--no-gc-sections,--whole-archive",
                          pending, "-Wl,--no-whole-archive", "-lm", "-ldl", "-o", OUT / "missing_dispatch.so"],
                         cwd=OUT, text=True, capture_output=True)
    missing = set(re.findall(r"undefined symbol: (\S+)", neg.stderr))
    (OUT / "negative.log").write_text(neg.stderr)
    check(neg.returncode != 0 and missing == DISPATCH, f"Unexpected without a dispatch table: {neg.stderr}")

    # Exercise the linker with actual upstream dispatch tables. No generated
    # dummy dispatch table and no permissive shim fallback. Do not run the tests.
    tests = {}
    for name in LINK_TESTS:
        test = name + "_selftest"
        path = OUT / (test + ".arm64")
        run(CC, *FLAGS, HLE / (test + ".c"), "-Wl,--whole-archive", pending, "-Wl,--no-whole-archive",
            "-Wl,--no-undefined,--no-gc-sections,-z,max-page-size=16384", "-lm", "-ldl", "-o", path)
        tests[test] = check_elf(path)
    pending.replace(ARCHIVE)
    included = set(WHOLE).union(*(set(u) for u, _ in PARTS.values()))
    report = {
        "target": "arm64-v8a", "api": 28, "archive": ARCHIVE.name,
        "sha256": hashlib.sha256(ARCHIVE.read_bytes()).hexdigest(),
        "production_c_count": len(prod), "compiled_c_count": len(compiled),
        "sdl2_excluded": sdl, "compile_only": sorted(set(compiled) - included),
        "whole_units": WHOLE, "partial_links": PARTS, "required_dispatch": sorted(required),
        "absent_dispatch_rejected": True,
        "upstream_selftests_linked": tests, "load_alignment_minimum": 16384,
        "selftests_executed": False, "game_tested": False,
    }
    (OUT / "verified.json").write_text(json.dumps(report, indent=2) + "\n")
    print(f"Compiled {len(compiled)}/{len(prod)} upstream units, archived {len(WHOLE)} whole and "
          f"{len(PARTS)} partial objects. Linked {len(tests)} ARM64 tests without running them.")
    print(ARCHIVE)


if __name__ == "__main__":
    main()
