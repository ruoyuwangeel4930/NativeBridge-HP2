#!/bin/bash
set -eu
cd "$(dirname "$0")/../.."
pc=out/upstream/pcrecomp-main/runtime
dir="$PWD/out/mobile/imports"
mkdir -p "$dir/fixtures"
printf hello > "$dir/fixtures/fixture.dat"
# Exercise a UTF-8 filename with a three-byte and a four-byte character.
printf test > "$dir/fixtures/"$'\xe8\xb5\x9b\xf0\x9f\x9a\x97.dat'
opts=(-I"$pc/recomp32" -I"$pc/win32hle" -DRECOMP_X87_RING -fPIC -O2 -std=gnu11 -Wall -Wextra -Werror)
sdk="${ANDROID_HOME:-${ANDROID_SDK_ROOT:-$HOME/Library/Android/sdk}}"
ndk="${ANDROID_NDK_HOME:-${ANDROID_NDK_ROOT:-$sdk/ndk/27.1.12297006}}"
case "$(uname -s)" in
    Darwin) host=darwin-x86_64; base=0x100000000000ull ;;
    Linux) host=linux-x86_64; base=0x2000000000ull ;;
    *) echo "Unsupported NDK host" >&2; exit 1 ;;
esac
"$ndk/toolchains/llvm/prebuilt/$host/bin/aarch64-linux-android28-clang" "${opts[@]}" \
    -DRECOMP_MEM_BASE=0x2000000000ull -c mobile/imports/extra.c -o "$dir/extra.o"
work=$(mktemp -d "$dir/test.XXXXXX")
trap 'rm -rf "$work"' EXIT
flags=("-I$pc/recomp32" "-I$pc/win32hle" -DRECOMP_X87_RING "-DRECOMP_MEM_BASE=$base" \
    -O1 -std=gnu11 -fno-strict-aliasing -fsanitize=undefined -fno-sanitize-recover=undefined)
cat >"$work/offline.c" <<'OFFLINE'
#include "win32hle.h"
#define _WIN32 1
#include "wsock32.c"
OFFLINE
for src in "$pc"/win32hle/{host_lite,guest_mem,hle_path,kernel32,kernel32_ext,kernel32_crt,module,pe_loader}.c; do
    cc "${flags[@]}" -c "$src" -o "$work/$(basename "$src" .c).o"
done
for mode in posix offline; do
    if [[ $mode == posix ]]; then network=("$pc/win32hle/wsock32.c")
    else network=(-DNB_TEST_OFFLINE "$work/offline.c")
    fi
    cc "${flags[@]}" mobile/imports/extra.c mobile/imports/selftest.c "${network[@]}" \
        "$work"/*.o -lm -lpthread -o "$dir/selftest-$mode"
    printf '%s ' "$mode"
    "$dir/selftest-$mode" "$dir/fixtures"
done
