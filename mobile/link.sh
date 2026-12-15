#!/bin/bash
# Android arm64. Only the offline host and a genuine translation with a nonempty dispatch table.
set -euo pipefail
cd "$(dirname "$0")/.."
sdk="${ANDROID_HOME:-${ANDROID_SDK_ROOT:-$HOME/Library/Android/sdk}}"
ndk="${ANDROID_NDK_HOME:-$sdk/ndk/27.1.12297006}"
case "$(uname -s)" in Darwin) host=darwin-x86_64 ;; Linux) host=linux-x86_64 ;; *) exit 1 ;; esac
bin="$ndk/toolchains/llvm/prebuilt/$host/bin"
cc="$bin/aarch64-linux-android28-clang"
pc=out/upstream/pcrecomp-main/runtime
o=out/mobile
dest="$o/disc"
mkdir -p "$dest"
python3.11 -B mobile/offline.py "$dest"
python3.11 -B mobile/mixdiag/adapt.py "$dest"
f=(-std=gnu11 -DRECOMP_X87_RING -DRECOMP_MEM_BASE=0x2000000000ull -fPIC -fvisibility=hidden -O2 -ffp-contract=off -fno-strict-aliasing -fwrapv -Ihp2 -Ihp2/compat -Iout/deps/SDL-release-3.4.10/include -DSDL_DISABLE_OLD_NAMES -D__BIONIC_NO_PAGE_SIZE_MACRO -I"$pc/recomp32" -I"$pc/win32hle")
for file in mobile/{run,seh}.c mobile/wide/wide.c mobile/phone/{diagnostics,meter}.c "$dest"/{hle_path,module,wsock32,dsound,kernel32,kernel32_ext,host_lite}.c mobile/imports/extra.c; do
    "$cc" "${f[@]}" -Werror=implicit-function-declaration -c "$file" -o "$dest/$(basename "$file" .c).o"
done
"$cc" -shared -o "$dest/pending.so" "$dest"/{guest,run,seh,wide,diagnostics,meter,hle_path,module,wsock32,dsound,kernel32,kernel32_ext,host_lite,extra}.o \
  "$o"/phone/{main,d3d8}.o "$o/data/extract.o" "$o/host/libhp2host.a" \
  -Lout/dx-local/arm64-v8a -ldxvk_d3d8 -ldxvk_d3d9 -lSDL3 -lm -ldl -llog -landroid -lz \
  -Wl,-soname,libmain.so,--no-undefined,--wrap=hle_set_screen_size,--wrap=hle_block_begin,--wrap=hle_block_end,--wrap=fprintf,--build-id=sha1,-z,relro,-z,now,-z,max-page-size=16384
"$bin/llvm-readelf" -hlWd "$dest/pending.so" >"$dest/libmain.elf"
"$bin/llvm-nm" -P "$dest/pending.so" >"$dest/libmain.symbols"
python3.11 - "$dest" <<'PY'
from pathlib import Path
import hashlib,json,sys
dest=Path(sys.argv[1])
info=json.loads((dest/'guest.json').read_text())
assert info['object_sha256']==hashlib.sha256((dest/'guest.o').read_bytes()).hexdigest()
assert info['entries']==json.loads((dest.parent/'extended/report.json').read_text())['total']
symbols={line.split()[0] for line in (dest/'libmain.symbols').read_text().splitlines() if line.strip()}
assert {'sub_005C35B1','recomp_dispatch_table','recomp_dispatch_count','nb_run','nb_extract','nb_extra_register','__wrap_hle_set_screen_size','SDL_main','Java_dev_nativebridge_racer_MainActivity_controls','Java_dev_nativebridge_racer_MainActivity_frameRate','Java_dev_nativebridge_racer_MainActivity_frameHistory','Java_dev_nativebridge_racer_MainActivity_frameStatus','Java_dev_nativebridge_racer_MainActivity_frameTick','Java_dev_nativebridge_racer_MainActivity_uiState','nb_resolution','nb_input_phase','nb_yield_end','nb_close_event'}<=symbols
assert not {'hp2_null_create','connect','socket','getaddrinfo','gethostbyname','execve','system','popen','dlopen'} & symbols
assert len([s for s in symbols if s.startswith('sub_') and len(s)==12])==info['entries']
print('Final game functions and aliases verified:',info['entries'])
PY
"$bin/llvm-strip" --strip-unneeded "$dest/pending.so" -o "$dest/libmain.so"
ls -lh "$dest/libmain.so"
