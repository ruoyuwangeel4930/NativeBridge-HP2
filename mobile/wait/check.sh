#!/usr/bin/env bash
# Synthetic Win32 waits only. No game image, SDL, device or network.
set -euo pipefail
cd "$(dirname "$0")/../.."
pc="$PWD/out/upstream/pcrecomp-main/runtime"
hle="$pc/win32hle"
root="$PWD/out/mobile/v078/waittest"
case "$*" in
    '') variant=candidate; baseline=0 ;;
    --baseline) variant=baseline; baseline=1 ;;
    *) echo "Usage: bash mobile/wait/check.sh [--baseline]" >&2; exit 2 ;;
esac
mkdir -p "$root"
work=$(mktemp -d "$root/$variant.XXXXXX")
export TMPDIR="$work"
echo "Win32 event test $work"
exec > >(tee "$work/check.log") 2>&1
if [[ "$baseline" == 1 ]]; then
    kernel="$hle/kernel32.c"
else
    python3.11 -B mobile/offline.py "$work"
    kernel="$work/kernel32.c"
    test -s "$kernel"
    if cmp -s "$kernel" "$hle/kernel32.c"; then
        echo "Expected the event wait overlay" >&2
        exit 1
    fi
fi
extra=()
if [[ "${SANITIZE:-0}" == 1 ]]; then
    extra=(-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
fi
clang -std=gnu11 -O2 -fno-strict-aliasing -fwrapv -ffp-contract=off -pthread \
    -DRECOMP_X87_RING -DNB_BASELINE="$baseline" -I"$pc/recomp32" -I"$hle" -Imobile/wait \
    -Werror=implicit-function-declaration ${extra[@]+"${extra[@]}"} \
    mobile/wait/check.c "$kernel" "$hle"/{guest_mem,host_lite,kernel32_crt,kernel32_ext,hle_path}.c \
    -lm -o "$work/check"
cd "$work"
ulimit -c 0
./check
