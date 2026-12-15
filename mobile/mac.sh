#!/bin/bash
# Run only the statically compiled ARM64 test harness, with no client network, display or audio devices.
set -euo pipefail
cd "$(dirname "$0")/.."
dest="$PWD/out/mobile/mac"
src=out/upstream/pcrecomp-main/runtime
d=out/dx-local/dxvk-2.6.1/include/native
mkdir -p "$dest"
python3.11 mobile/offline.py "$dest"
python3 -I hp2/gen_d3d8.py "$d/directx/d3d8.h" "$dest/d3d8_thunks.inc"
python3 -I hp2/gen_d3d8.py --null "$d/directx/d3d8.h" "$dest/d3d8_null.inc"
f=(-DRECOMP_X87_RING -DRECOMP_MEM_BASE=0x100000000000ull -O1 -fwrapv -fno-strict-aliasing -ffp-contract=off -std=gnu11 -I"$src/win32hle" -I"$src/recomp32" -Ihp2 -Ihp2/compat -I"$dest" -w)
# Host-only evidence of the game actually polling each button state.
python3.11 - "$dest/pad.c" <<'PYLOG'
import sys
from pathlib import Path
s=Path('hp2/pad.c').read_text()
tag='    hp2_pad s = g_pad;'
assert s.count(tag)==1
s=s.replace(tag,tag+"""
    static unsigned last=~0u;
    if(last!=s.buttons) {
        fprintf(stderr,"[pad-read] mask=%u frame=%u\\n",s.buttons,hp2_frames);
        last=s.buttons;
    }
""")
Path(sys.argv[1]).write_text(s)
PYLOG
for srcfile in hp2/{d3d8,null8}.c; do
 clang "${f[@]}" -I"$d/directx" -I"$d/windows" -c "$srcfile" -o "$dest/$(basename "$srcfile").o"
done
clang "${f[@]}" $(pkg-config --cflags sdl3) "$src"/win32hle/{advapi32,dinput,dsound,gdi32,guest_mem,host_lite,kernel32_crt,kernel32_ext,ole32,pe_loader,user32,winmm}.c \
 "$dest"/{hle_path,wsock32,module,kernel32}.c hp2/{shims,timers,eh,crash}.c "$dest/pad.c" mobile/imports/extra.c mobile/{run,seh,hostmain}.c mobile/wide/wide.c "$dest"/{d3d8,null8}.c.o \
 -Wl,-filelist,"$dest/objects.txt" $(pkg-config --libs sdl3) -lm -o "$dest/host"
echo "Mac ARM64 test linked"
if [[ "${1:-}" != run ]]; then exit 0; fi
bash mobile/test.sh "${2:-10}"
