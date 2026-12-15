#!/bin/bash
# Build the local full-version port from the selected PC image. No Windows installer or DLL runs.
set -euo pipefail
umask 077
cd "$(dirname "$0")/.."
export PYTHONDONTWRITEBYTECODE=1
py=out/upstream/.venv/bin/python
if [[ ! -x "$py" ]]; then python3.11 oss/prepare.py; fi
if [[ ! -e out/dx-local/verified.json || oss/dx/build.py -nt out/dx-local/verified.json ]]; then
    if [[ ! -e out/deps/prefix/arm64/lib/pkgconfig/sdl3.pc || ! -x out/deps/prefix/bin/glslangValidator ]]; then
        if [[ -L out/deps ]]; then echo 'Restore missing shared SDL/glslang dependencies first.' >&2; exit 1; fi
        bash oss/deps/build.sh
    fi
    python3.11 oss/dx/build.py
fi
mkdir -p out/mobile
python3.11 -B mobile/data/pack.py
base="${NB_SOURCE:-out/mobile/translation}"
if [[ ! -s "$base/lift.json" ]]; then
    base=out/mobile/translation
    if [[ ! -s "$base/lift.json" ]]; then
        d=$(mktemp -d "$PWD/out/mobile/translate.XXXXXX")
        pe="$PWD/out/mobile/data/game/NFSHP2.exe"
        shasum -a 256 "$pe" | cut -d' ' -f1 > "$d/input.sha256"
        "$py" out/upstream/pcrecomp-main/tools/disasm/disasm32.py "$pe" --output "$d/catalog.json"
        "$py" oss/port/lift.py "$pe" "$d" --extended
        test ! -e "$base"
        mv "$d" "$base"
    fi
fi
"$py" mobile/extend.py "$base"
"$py" mobile/fixb/check.py
python3.11 mobile/guest.py --source "$base" --level O2 -j "${JOBS:-4}"
bash mobile/host/build.sh
bash mobile/data/check.sh
bash mobile/phone/build.sh
bash mobile/link.sh
bash mobile/package.sh
bash mobile/package.sh --verify
