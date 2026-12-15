#!/usr/bin/env bash
# Cross-build the Win32 host and D3D8 COM adapter for the Android arm64 guest.
set -euo pipefail
cd "$(dirname "$0")/../.."
sdk="${ANDROID_HOME:-${ANDROID_SDK_ROOT:-$HOME/Library/Android/sdk}}"
ndk="${ANDROID_NDK_HOME:-${ANDROID_NDK_ROOT:-$sdk/ndk/27.1.12297006}}"
case "$(uname -s)" in
  Darwin) host=darwin-x86_64 ;;
  Linux) host=linux-x86_64 ;;
  *) echo 'NDK host must be macOS or Linux' >&2; exit 1 ;;
esac
bin="$ndk/toolchains/llvm/prebuilt/$host/bin"
cc="$bin/aarch64-linux-android28-clang"
pc=out/upstream/pcrecomp-main/runtime
hle="$pc/win32hle"
sdl=out/deps/SDL-release-3.4.10/include
dx=out/dx-local/dxvk-2.6.1/include/native
libs=out/dx-local/arm64-v8a
out=out/mobile/host
mkdir -p "$out"
work=$(mktemp -d "$out/build.XXXXXX")
trap 'rm -rf "$work"' EXIT
python3 -I hp2/gen_d3d8.py "$dx/directx/d3d8.h" "$work/d3d8_thunks.inc"
flags=(-std=gnu11 -O2 -fPIC -fvisibility=hidden -fno-strict-aliasing -ffp-contract=off -fwrapv
  -ffunction-sections -fdata-sections -Werror=implicit-function-declaration -D__BIONIC_NO_PAGE_SIZE_MACRO -DSDL_DISABLE_OLD_NAMES
  -DRECOMP_X87_RING -DRECOMP_MEM_BASE=0x2000000000ull
  -I"$pc/recomp32" -I"$hle" -Ihp2 -Ihp2/compat -I"$sdl")
sources=("$hle"/{advapi32,dinput,dsound,gdi32,guest_mem,hle_path,host_lite,kernel32,kernel32_crt,kernel32_ext,module,ole32,pe_loader,user32,winmm,wsock32}.c
  hp2/{shims,timers,pad,eh,game,d3d8}.c)
jobs=()
objects=()
bad=0
wait_batch() {
  for pid in "${jobs[@]}"; do wait "$pid" || bad=1; done
  jobs=()
}
for src in "${sources[@]}"; do
  name=$(basename "$src" .c)
  obj="$work/$name.o"
  objects+=("$obj")
  extra=()
  if [[ "$name" == d3d8 ]]; then extra=(-I"$dx/directx" -I"$dx/windows" -I"$work"); fi
  "$cc" "${flags[@]}" ${extra[@]+"${extra[@]}"} -c "$src" -o "$obj" >"$work/$name.log" 2>&1 &
  jobs+=("$!")
  if [[ ${#jobs[@]} -ge ${JOBS:-4} ]]; then wait_batch; fi
done
if [[ ${#jobs[@]} -gt 0 ]]; then wait_batch; fi
cat "$work"/*.log >"$out/build.log"
if [[ "$bad" != 0 ]]; then cat "$out/build.log" >&2; exit 1; fi
archive="$work/libhp2host.a"
"$bin/llvm-ar" rcsD "$archive" "${objects[@]}"
"$bin/ld.lld" -r --whole-archive "$archive" --no-whole-archive -o "$work/host.o"
"$bin/llvm-nm" -gP --undefined-only "$work/host.o" >"$out/undefined.txt"
"$bin/llvm-nm" -gP --defined-only "$work/host.o" >"$out/defined.txt"
"$cc" "${flags[@]}" mobile/host/check.c -Wl,--whole-archive "$archive" -Wl,--no-whole-archive \
  -Wl,--no-undefined,--no-gc-sections,-z,max-page-size=16384 -L"$libs" -lSDL3 -lm -ldl -o "$work/check.arm64"
"$bin/llvm-readelf" -hlWd "$work/check.arm64" >"$out/elf.txt"
python3 - "$out/elf.txt" <<'PYELF'
from pathlib import Path
import sys
text=Path(sys.argv[1]).read_text()
assert 'AArch64' in text and 'ELF64' in text
segments=[line.split() for line in text.splitlines() if line.strip().startswith('LOAD ')]
assert segments and all(int(s[-1], 16)>=16384 and (int(s[1],16)-int(s[2],16))%16384==0 for s in segments)
assert 'libSDL3.so' in text
PYELF
mv "$work/check.arm64" "$out/check.arm64"
mv "$archive" "$out/libhp2host.a"
echo "Built $out/libhp2host.a (${#sources[@]} units)"

if [[ "${HOST_TEST:-0}" == 1 ]]; then
  # Run only our synthetic fixture on the build machine. Apple silicon reserves
  # a different address range from the Android app.
  if [[ "$host" == darwin-x86_64 ]]; then base=0x100000000000ull; else base=0x2000000000ull; fi
  clang -std=gnu11 -O1 -fno-strict-aliasing -ffp-contract=off -fwrapv -DSDL_DISABLE_OLD_NAMES \
    -DRECOMP_X87_RING -DRECOMP_MEM_BASE="$base" -I"$pc/recomp32" -I"$hle" -Ihp2 -Ihp2/compat \
    -I"$dx/directx" -I"$dx/windows" -I"$work" mobile/host/check.c "${sources[@]}" \
    $(pkg-config --cflags --libs sdl3) -lpthread -lm -o "$work/check.host"
  (cd "$work" && ./check.host) | tee "$out/test.log"
fi
