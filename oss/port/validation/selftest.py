#!/usr/bin/env python3
"""Static-only coverage test with locally authored objects. No target is loaded or executed."""
import argparse
import json
from pathlib import Path
import subprocess
import sys
import tempfile

from check_symbols import android_tools


def check(value):
    if not value:
        raise AssertionError("unexpected audit result")


def run(d, tools):
    sources = {
        "one": """
            extern int sub_00400050(int);
            extern int host_hook(int);
            extern int optional_hook(void) __attribute__((weak));
            extern void* malloc(__SIZE_TYPE__);
            void *allocate(void) { return malloc(8); }
            int sub_00400000(int v) { return v + 1; }
            int sub_0040000C(int v) __attribute__((alias("sub_00400000")));
            int sub_00400010(int v) {
                return host_hook(v) + sub_00400050(v) + (optional_hook ? optional_hook() : 0);
            }
        """,
        "two": "int sub_00400050(int v) {return v + 2;}",
        "three": "int host_hook(int v) {return v + 3;}",
    }
    for name, src in sources.items():
        subprocess.run([tools / "aarch64-linux-android28-clang", "-O2", "-ffunction-sections",
                        "-std=c11", "-fPIC", "-c", "-x", "c", "-", "-o", name + ".o"],
                       input=src, text=True, cwd=d, check=True)
    addresses = [0x400000, 0x40000c, 0x400010, 0x400050]
    cat = {"functions": [{"address": v, "entry_kind": "alias" if i == 1 else "start"}
                         for i, v in enumerate(addresses[:-1])]}
    (d / "catalog.json").write_text(json.dumps(cat))
    (d / "entries.json").write_text(json.dumps(addresses))

    def audit(names, code, entry="0x400000"):
        cli = [sys.executable, "-B", Path(__file__).resolve().with_name("check_symbols.py"),
               "--catalog", "catalog.json", "--entries", "entries.json", "--entry", entry,
               "--strict", *names]
        result = subprocess.run(cli, cwd=d, capture_output=True, text=True)
        if result.returncode != code:
            raise AssertionError((result.returncode, result.stdout, result.stderr))
        return json.loads(result.stdout) if code != 1 else None

    partial = audit(["one.o"], 2)
    check(partial["entries"]["missing"] == ["sub_00400050"] == partial["unresolved"]["sub"])
    check(partial["unresolved"]["non_libc"] == ["host_hook"])
    check(partial["unresolved"]["libc"] == ["malloc"])
    check(partial["unresolved"]["weak_optional"] == ["optional_hook"])
    grouped = audit(["one.o", "two.o"], 2)
    check(not grouped["unresolved"]["sub"] and grouped["entries"]["compiled_outside_catalog"] == 1)
    check(not audit(["one.o"], 2, "0x400050")["entry"]["compiled"])

    objects = [name + ".o" for name in sources]
    subprocess.run([tools / "llvm-ar", "rcs", "sample.a", *objects], check=True, cwd=d)
    subprocess.run([tools / "ld.lld", "-r", "-o", "combined.o", *objects], check=True, cwd=d)
    for inputs in [objects, ["combined.o"], ["sample.a"]]:
        r = audit(inputs, 0)
        check(r["symbols"]["defined_sub"] == 4 and r["entry"]["compiled"])
        check(r["catalog"]["compiled_aliases"] == 1 and r["catalog"]["compiled_starts"] == 2)
        check(r["status"] == "complete" and not r["unresolved"]["non_libc"])
    check(audit(["one.o", "combined.o"], 2)["symbols"]["duplicate_strong"])
    subprocess.run([tools / "clang", "--target=i686-linux-android28", "-c", "-x", "c",
                    "-", "-o", "other.o"], input="int sub_00400000(void){return 1;}",
                   text=True, check=True, cwd=d)
    audit(["other.o"], 1)
    (d / "entries.json").write_text("[1,1]")
    audit(["one.o"], 1)


if __name__ == "__main__":
    nm, _, _ = android_tools(argparse.Namespace(nm=None, libc=None, api=28))
    output = Path(__file__).resolve().parents[3] / "out/isoport-validate"
    output.mkdir(exist_ok=True, parents=True)
    with tempfile.TemporaryDirectory(dir=output) as folder:
        run(Path(folder), nm.parent)
    print("Static symbol audit checks passed for AArch64 objects, archive, partial link and negative cases.")
