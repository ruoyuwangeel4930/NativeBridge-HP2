#!/bin/bash
set -eu
cd "$(dirname "$0")/../.."
out=out/mobile/data
mkdir -p "$out/test"
sdk="${ANDROID_HOME:-${ANDROID_SDK_ROOT:-$HOME/Library/Android/sdk}}"
ndk="${ANDROID_NDK_HOME:-${ANDROID_NDK_ROOT:-$sdk/ndk/27.1.12297006}}"
case "$(uname -s)" in Darwin) host=darwin-x86_64 ;; Linux) host=linux-x86_64 ;; *) exit 1 ;; esac
bin="$ndk/toolchains/llvm/prebuilt/$host/bin"
flags=(-std=gnu11 -Wall -Wextra -Werror -fPIC -O2)
"$bin/aarch64-linux-android28-clang" "${flags[@]}" -Iout/deps/SDL-release-3.4.10/include \
    -c mobile/data/extract.c -o "$out/extract.o"
"$bin/aarch64-linux-android28-clang" -shared -Wl,--no-undefined,-z,max-page-size=16384 \
    "$out/extract.o" -Lout/dx-local/arm64-v8a -lSDL3 -landroid -lz -o "$out/test/libextract.so"
cc "${flags[@]}" -fsanitize=undefined,address mobile/data/extract.c mobile/data/check.c -lz -o "$out/test/check"
"$bin/aarch64-linux-android28-clang" "${flags[@]}" -c mobile/data/check_overlay.c -o "$out/test/check_overlay.o"
cc "${flags[@]}" -fsanitize=undefined,address mobile/data/check_overlay.c -o "$out/test/check_overlay"
python3.11 -B mobile/data/check.py "$@"
