#!/bin/bash
# Run the actual generated COM bridge with synthetic D3D8 objects, and
# exercise DXVK's slice replacement with an injected failing allocator.
set -euo pipefail
cd "$(dirname "$0")/../.."
out=out/mobile/renderdiag/stream
dx=out/dx-local/dxvk-2.6.1
mkdir -p "$out"
python3 -I mobile/phone/d3d8.py "$out/d3d8.c"
python3 -I mobile/renderdiag/adapt.py "$out/d3d8.c"
python3 -I - "$out" "$dx" <<'PY'
from pathlib import Path
import sys
out,dx=map(Path,sys.argv[1:])
source=(out/'d3d8.c').read_text()
def part(a,b):
    start=source.index(a)
    return source[start:source.index(b,start)]
(out/'stream.inc').write_text('\n'.join([
    part('enum { D3D8 =','static void *host_of'),
    part('#define BUCKETS','static uint32_t wrap_IDirect3D8('),
    part('static void drop_locks','static void object_QueryInterface'),
    part('static lock_t *lock_of','static void IDirect3DVertexBuffer8_Lock_g'),
]))
source=(dx/'src/d3d9/d3d9_common_buffer.h').read_text()
(out/'discard.inc').write_text(part('    inline Rc<DxvkResourceAllocation> DiscardMapSlice','    inline Rc<DxvkResourceAllocation> GetMappedSlice'))
PY
flags=(-O2 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -I"$out")
clang -std=gnu11 "${flags[@]}" -Ihp2 -isystem "$dx/include/native/directx" -isystem "$dx/include/native/windows" mobile/renderdiag/stream.c -o "$out/stream"
"$out/stream"
clang++ -std=c++20 "${flags[@]}" mobile/renderdiag/discard.cpp -o "$out/discard"
"$out/discard"
