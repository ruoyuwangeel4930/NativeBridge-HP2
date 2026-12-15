#!/bin/bash
# Exercise the exact lock functions in the generated phone adapter.
set -euo pipefail
cd "$(dirname "$0")/../.."
out=out/mobile/renderdiag
dx=out/dx-local/dxvk-2.6.1/include/native
mkdir -p "$out"
python3 -I mobile/phone/d3d8.py "$out/d3d8.c"
python3 -I mobile/renderdiag/adapt.py "$out/d3d8.c"
python3 -I - "$out" <<'PY'
from pathlib import Path
import sys
root = Path(sys.argv[1])
for title, path in (("before", Path("hp2/d3d8.c")), ("after", root/"d3d8.c")):
    source = path.read_text()
    def part(begin, end):
        start = source.index(begin)
        return source[start:source.index(end, start)]
    (root/(title+".inc")).write_text("\n".join((
        part("typedef struct lock", "#define OBJ"),
        part("static void drop_locks", "static void object_QueryInterface"),
        part("static lock_t *lock_of", "/* A buffer's copy"),
        part("_Static_assert(sizeof(RECT)" if title=="after" else "/* A format's unit",
             "static void IDirect3DSurface8_LockRect_g"),
        part("static void box_lock", "static void IDirect3DVolume8_LockBox_g"),
    )))
PY
for adapter in before after; do
    clang -std=gnu11 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined \
        -DADAPTER="\"$adapter.inc\"" -I"$out" -Ihp2 -isystem "$dx/directx" -isystem "$dx/windows" \
        mobile/renderdiag/check.c -o "$out/$adapter"
    if [[ "$adapter" == before ]]; then
        "$out/$adapter" original
    else
        "$out/$adapter"
    fi
done
clang -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined \
    mobile/renderdiag/vehicle_test.c -lm -o "$out/vehicle_test"
"$out/vehicle_test"
