#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
sdk="$HOME/Library/Android/sdk"
if [[ -n "${ANDROID_SDK_ROOT:-}" ]]; then sdk="$ANDROID_SDK_ROOT"; fi
if [[ -n "${ANDROID_HOME:-}" ]]; then sdk="$ANDROID_HOME"; fi
ndk="${ANDROID_NDK_HOME:-$sdk/ndk/27.1.12297006}"
case "$(uname -s)" in Darwin) host=darwin-x86_64 ;; Linux) host=linux-x86_64 ;; *) exit 1 ;; esac
bin="$ndk/toolchains/llvm/prebuilt/$host/bin"
pc=out/upstream/pcrecomp-main/runtime
out=out/mobile/phone
mkdir -p "$out"
"$bin/aarch64-linux-android28-clang" -std=gnu11 -O2 -fPIC -fvisibility=hidden -Wall -Wextra -Werror \
  -DSDL_DISABLE_OLD_NAMES -DRECOMP_MEM_BASE=0x2000000000ull -DRECOMP_X87_RING \
  -isystem "$pc/recomp32" -isystem "$pc/win32hle" -Ihp2 -Iout/deps/SDL-release-3.4.10/include \
  -c mobile/phone/main.c -o "$out/main.o"
"$bin/llvm-readelf" -sW "$out/main.o" > "$out/main.symbols"
for symbol in SDL_main Java_dev_nativebridge_racer_MainActivity_controls; do
  grep -E "GLOBAL +DEFAULT +[0-9]+ +$symbol$" "$out/main.symbols"
done
clang -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined,address \
    -Ihp2 mobile/phone/test.c -o "$out/test"
"$out/test" | tee "$out/test.log"
clang -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined,address \
    mobile/phone/frame_test.c -o "$out/frame_test"
"$out/frame_test"
dx=out/dx-local/dxvk-2.6.1/include/native
python3 -I mobile/phone/d3d8.py "$out/d3d8.c"
python3 -I mobile/renderdiag/adapt.py "$out/d3d8.c"
python3 -I hp2/gen_d3d8.py "$dx/directx/d3d8.h" "$out/d3d8_thunks.inc"
"$bin/aarch64-linux-android28-clang" -std=gnu11 -O2 -fPIC -fvisibility=hidden -fno-strict-aliasing -ffp-contract=off -fwrapv \
  -DRECOMP_MEM_BASE=0x2000000000ull -DRECOMP_X87_RING -Werror=implicit-function-declaration \
  -isystem "$pc/recomp32" -isystem "$pc/win32hle" -Ihp2 -I"$dx/directx" -I"$dx/windows" \
  -c "$out/d3d8.c" -o "$out/d3d8.o"
