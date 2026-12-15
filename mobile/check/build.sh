#!/bin/bash
# Build only the compatibility layer and an IAT checker. Never link guest objects.
set -euo pipefail
cd "$(dirname "$0")/../.."
out=out/mobile/check
mkdir -p "$out"
r=out/upstream/pcrecomp-main/runtime
w=$r/win32hle
dx=out/dx-local/dxvk-2.6.1/include/native
python3 -I hp2/gen_d3d8.py "$dx/directx/d3d8.h" "$out/d3d8_thunks.inc"
flags=(-std=gnu11 -O1 -fno-strict-aliasing -fwrapv -DRECOMP_X87_RING -DSDL_DISABLE_OLD_NAMES -I"$r/recomp32" -I"$w" -Ihp2 -Ihp2/compat -I"$out")
src=("$w"/{advapi32,dinput,dsound,gdi32,guest_mem,hle_path,host_lite,kernel32,kernel32_crt,kernel32_ext,module,ole32,pe_loader,user32,winmm,wsock32}.c hp2/{shims,timers,pad,eh}.c)
pkg-config --exists sdl3
# shellcheck disable=SC2207
sdl=($(pkg-config --cflags sdl3))
# shellcheck disable=SC2207
libs=($(pkg-config --libs sdl3))
cc "${flags[@]}" -Wno-unused-function -Wno-missing-field-initializers -I"$dx/directx" -I"$dx/windows" -c hp2/d3d8.c -o "$out/d3d8.o"
cc "${flags[@]}" "${sdl[@]}" "${src[@]}" "$out/d3d8.o" mobile/check/bind.c "${libs[@]}" -lm -o "$out/bind"
cc "${flags[@]}" "${sdl[@]}" "${src[@]}" "$out/d3d8.o" mobile/check/bind.c -DWITH_EXTRA mobile/imports/extra.c "${libs[@]}" -lm -o "$out/bind-extra"
