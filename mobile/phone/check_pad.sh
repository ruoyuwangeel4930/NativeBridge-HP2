#!/bin/bash
# Cross the actual SDL polling, JNI controls and DirectInput COM boundary.
# Only a virtual gamepad and the Win32 host are used. No game data is opened.
set -euo pipefail
cd "$(dirname "$0")/../.."
out=out/mobile/phone
mkdir -p "$out"
pc=out/upstream/pcrecomp-main/runtime
hle=$pc/win32hle
case "$(uname -s)" in Darwin) base=0x100000000000ull ;; Linux) base=0x2000000000ull ;; *) exit 1 ;; esac

# Isolate the platform-independent callbacks from the Android-only entry.
# The test substitutes the unused JNI arguments and Android log sink only.
python3 -I - "$out/callbacks.inc" <<'PY'
from pathlib import Path
import sys
src=Path("mobile/phone/main.c").read_text()
def part(a,b):
    return src[src.index(a):src.index(b,src.index(a))]
Path(sys.argv[1]).write_text("\n".join((
    part("static _Atomic unsigned touch", "static const char *base;"),
    part("JNIEXPORT void", "static void screen_size("),
    part("static int destination(", "static void activity("),
    part("static void drop_input(", "static void on_present("),
    part("enum { ENTER=", "static void frame("),
    part("static void menu_touch(", "static void event("),
)))
PY
clang -std=gnu11 -O2 -ffp-contract=off -fwrapv -fno-strict-aliasing \
  -DSDL_DISABLE_OLD_NAMES -DRECOMP_X87_RING -DRECOMP_MEM_BASE="$base" \
  -I"$pc/recomp32" -I"$hle" -Ihp2 -Ihp2/compat -Imobile/phone -I"$out" \
  mobile/phone/check_pad.c hp2/{pad,timers,shims}.c \
  "$hle"/{advapi32,dinput,dsound,gdi32,guest_mem,hle_path,host_lite,kernel32,kernel32_crt,kernel32_ext,module,ole32,pe_loader,user32,winmm,wsock32}.c \
  $(pkg-config --cflags --libs sdl3) -lpthread -lm -o "$out/check_pad"
"$out/check_pad" | tee "$out/check_pad.log"
