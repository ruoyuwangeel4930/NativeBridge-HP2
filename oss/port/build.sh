#!/bin/bash
# Offline static validation only. Neither the supplied image nor translated code is launched.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
root="$(cd "$here/../.." && pwd)"
if [[ $# -ne 1 ]]; then echo "usage: bash oss/port/build.sh <local-i386-program.exe>" >&2; exit 2; fi
image="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
test -f "$image"
cd "$root"
export PYTHONDONTWRITEBYTECODE=1
py="$root/out/upstream/.venv/bin/python"
if [[ ! -x "$py" ]]; then python3.11 oss/prepare.py; fi
pc="$root/out/upstream/pcrecomp-main"
export PCRECOMP_DIR="$pc"
d="$(mktemp -d "$root/out/port.XXXXXX")"
echo "New run: $d"
shasum -a 256 "$image" | cut -d' ' -f1 > "$d/input.sha256"
"$py" "$here/imports.py" "$image" > "$d/imports.json"
"$py" -u "$pc/tools/disasm/disasm32.py" "$image" --output "$d/catalog.json" | tee "$d/discover.log"
"$py" -u "$here/lift.py" "$image" "$d" --extended | tee "$d/lift.log"
"$py" -u "$here/arm64.py" "$d" --jobs "${JOBS:-4}" | tee "$d/compile.log"
entry="$("$py" -c 'import sys,json; print(json.load(open(sys.argv[1]))["entry"])' "$d/input.json")"
"$py" "$here/validation/check_symbols.py" --entry "$entry" --catalog "$d/catalog.json" --entries "$d/entries.json" "$d/combined.o" > "$d/symbols.json"
"$py" "$here/validation/trace_static.py" "$image" "$d" > "$d/sites.json"
"$py" "$here/validation/gaps.py" "$d" > "$d/gaps.json"
"$py" "$here/hle/build.py" > "$d/hle.log"
"$py" "$here/link.py" "$d"
cp "$d/link.json" "$d/core-link.json"
if [[ "${EXTRA_HLE:-0}" == 1 ]]; then
    "$py" "$here/hle/extra.py" "$d/imports.json" > "$d/hle-extra.log"
    "$py" "$here/link.py" "$d" --extra
fi
echo 'Static link completed. No Windows program or translated image was run. No APK created.'
