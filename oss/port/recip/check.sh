#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../../.."
sdk="${ANDROID_HOME:-${ANDROID_SDK_ROOT:-$HOME/Library/Android/sdk}}"
ndk="${ANDROID_NDK_HOME:-${ANDROID_NDK_ROOT:-$sdk/ndk/27.1.12297006}}"
case "$(uname -s)" in
    Darwin) host=darwin-x86_64 ;;
    Linux) host=linux-x86_64 ;;
    *) echo 'macOS or Linux build host required' >&2; exit 1 ;;
esac
bin="${LLVM_BIN:-$ndk/toolchains/llvm/prebuilt/$host/bin}"
mkdir -p out/isoport-recip
out="$(mktemp -d "$PWD/out/isoport-recip/test.XXXXXX")"
export TMPDIR="$out"
echo "Output $out"
flags=(-std=gnu11 -Wall -Wextra -Werror -O2 -fno-fast-math oss/port/recip/test.c)
"${HOST_CC:-clang}" "${flags[@]}" -lm -o "$out/test.host"
"$out/test.host" | tee "$out/results.txt"
"$bin/aarch64-linux-android28-clang" "${flags[@]}" -DNB_RECIP_EXPORT -fPIC -shared \
    -Wl,--no-undefined,-z,relro,-z,now,-z,max-page-size=16384 -o "$out/libnbrecip.so"
"$bin/llvm-readelf" -W -h -l --dyn-syms "$out/libnbrecip.so" > "$out/elf.txt"
python3 - "$out/elf.txt" <<'PY'
from pathlib import Path
import sys
s = Path(sys.argv[1]).read_text()
loads = [int(row.split()[-1], 0) for row in s.splitlines() if row.strip().startswith('LOAD ')]
symbols = {row.split()[-1] for row in s.splitlines() if 'GLOBAL' in row and 'UND' not in row}
expected = {'test_' + name for name in ('pfrcp','pfrcpit1','pfrcpit2','pfrsqrt','pfrsqit1','square')}
if 'AArch64' not in s or not loads or min(loads) < 16384 or not expected <= symbols:
    sys.exit('Failed ARM64 ELF or export check')
print("ARM64 API 28 test library linked, six wrappers, PT_LOAD >= 16 KiB. No device run.")
PY
