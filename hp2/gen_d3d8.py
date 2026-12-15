#!/usr/bin/env python3
"""Write the guest side of Direct3D 8 from the interface header.

    python3 -I hp2/gen_d3d8.py .../directx/d3d8.h out/hp2/build/d3d8_thunks.inc

Every method becomes one stdcall shim: it reads the 32-bit arguments, calls the
host object's own method and converts interface pointers both ways. Methods in
MANUAL need more than that (locks, window handles, identity) and are in d3d8.c.

    python3 -I hp2/gen_d3d8.py --null .../directx/d3d8.h out/hp2/build/d3d8_null.inc

writes the other side for a run without a graphics card: host objects whose
methods succeed and do nothing, except those null8.c defines.
"""
import re
import sys
from pathlib import Path

SHARED = {"QueryInterface", "AddRef", "Release", "GetContainer"}    # object_* in d3d8.c
MANUAL = {
    "IDirect3D8.CreateDevice", "IDirect3D8.GetAdapterModeCount", "IDirect3D8.EnumAdapterModes",
    "IDirect3D8.GetAdapterDisplayMode", "IDirect3D8.CheckDeviceType", "IDirect3D8.GetAdapterIdentifier",
    "IDirect3DDevice8.CreateAdditionalSwapChain", "IDirect3DDevice8.Reset", "IDirect3DDevice8.Present",
    "IDirect3DDevice8.GetCreationParameters", "IDirect3DDevice8.GetDisplayMode",
    "IDirect3DDevice8.SetCursorProperties", "IDirect3DDevice8.SetVertexShaderConstant",
    "IDirect3DDevice8.SetCursorPosition", "IDirect3DDevice8.ShowCursor",
    "IDirect3DSwapChain8.Present",
    "IDirect3DVertexBuffer8.Lock", "IDirect3DVertexBuffer8.Unlock",
    "IDirect3DIndexBuffer8.Lock", "IDirect3DIndexBuffer8.Unlock",
    "IDirect3DSurface8.LockRect", "IDirect3DSurface8.UnlockRect",
    "IDirect3DTexture8.LockRect", "IDirect3DTexture8.UnlockRect",
    "IDirect3DCubeTexture8.LockRect", "IDirect3DCubeTexture8.UnlockRect",
    "IDirect3DVolume8.LockBox", "IDirect3DVolume8.UnlockBox",
    "IDirect3DVolumeTexture8.LockBox", "IDirect3DVolumeTexture8.UnlockBox",
}
ABSTRACT = {"IDirect3DResource8", "IDirect3DBaseTexture8"}


def split_args(text):
    text = text.strip()
    if text == "THIS":
        return []
    if not text.startswith("THIS_"):
        raise SystemExit("unexpected method parameters: " + text)
    out = []
    for p in text[5:].split(","):
        p = re.sub(r"\s+", " ", p.strip())
        m = re.match(r"^(.*?[\s*])(\w+)$", p)
        if not m:
            raise SystemExit("cannot read parameter: " + p)
        kind = re.sub(r"\bstruct\b", "", m.group(1)).replace("CONST ", "const ")
        out.append((re.sub(r"\s*\*\s*", "*", re.sub(r"\s+", " ", kind)).strip(), m.group(2)))
    return out


NULL = {    # null8.c
    "QueryInterface", "AddRef", "Release", "GetDevice", "GetContainer", "GetType", "GetDesc", "GetLevelDesc",
    "GetLevelCount", "Lock", "LockRect", "LockBox", "GetSurfaceLevel", "GetVolumeLevel", "GetCubeMapSurface",
    "GetAdapterCount", "GetAdapterIdentifier", "GetDeviceCaps", "GetAdapterMonitor", "CreateDevice",
    "GetDirect3D", "CreateAdditionalSwapChain", "Present", "GetBackBuffer", "CreateTexture",
    "CreateVolumeTexture", "CreateCubeTexture", "CreateVertexBuffer", "CreateIndexBuffer", "CreateRenderTarget",
    "CreateDepthStencilSurface", "CreateImageSurface", "SetRenderTarget", "GetRenderTarget",
    "GetDepthStencilSurface", "SetTransform", "GetTransform", "SetViewport", "GetViewport", "SetRenderState",
    "GetRenderState", "SetTextureStageState", "GetTextureStageState", "EndStateBlock", "CreateStateBlock",
    "CreateVertexShader", "CreatePixelShader", "SetVertexShader", "GetVertexShader", "GetAvailableTextureMem",
    "DrawPrimitive", "DrawIndexedPrimitive", "DrawPrimitiveUP", "DrawIndexedPrimitiveUP", "Reset",
    "ValidateDevice",
}


def null_side(interfaces, path):
    out = ["/* Written by hp2/gen_d3d8.py. */\n"]
    for iface, methods in interfaces.items():
        if iface in ABSTRACT:
            continue
        table = []
        for ret, method, args in methods:
            params = ", ".join([f"{iface} *self"] + [f"{k} {n}" for k, n in args])
            table.append(f"    .{method} = n_{iface}_{method},\n")
            if method in NULL:
                out.append(f"static {ret} n_{iface}_{method}({params});   /* null8.c */\n")
                continue
            uses = "".join(f" (void){n};" for _, n in args)
            out.append(f'static {ret} n_{iface}_{method}({params}) {{ (void)self;{uses} null_call("{iface}::{method}");'
                       + ("" if ret == "void" else " return 0;") + " }\n")
        out.append(f"static {iface}Vtbl n_{iface}_vtbl = {{\n" + "".join(table) + "};\n")
    Path(path).write_text("".join(out))


def main():
    null = sys.argv[1] == "--null"
    if null:
        del sys.argv[1]
    text = Path(sys.argv[1]).read_text()
    out = ["/* Written by hp2/gen_d3d8.py. */\n"]
    interfaces = {}
    for m in re.finditer(r"DECLARE_INTERFACE_\((\w+),\s*\w+\)\s*\{(.*?)\n\};", text, re.S):
        body = re.sub(r"/\*.*?\*/", "", m.group(2), flags=re.S)
        methods = []
        for q in re.finditer(r"(?:STDMETHOD\((\w+)\s*\)|STDMETHOD_\((\w+)\s*,\s*(\w+)\s*\))\s*\((.*?)\)\s*PURE;",
                             body, re.S):
            methods.append((q.group(2) or "HRESULT", q.group(1) or q.group(3), split_args(q.group(4))))
        interfaces[m.group(1)] = methods
    if len(interfaces) != 12 or len(interfaces["IDirect3DDevice8"]) != 97:
        raise SystemExit("unexpected interfaces: %s" % {k: len(v) for k, v in interfaces.items()})
    if null:
        return null_side(interfaces, sys.argv[2])
    names = [n for n in interfaces if n not in ABSTRACT]
    for iface in names:
        rows = []
        for ret, method, args in interfaces[iface]:
            shim = f"{iface}_{method}_g"
            if method in SHARED:
                shim = f"object_{method}"
            rows.append(f'    {{ "{iface}::{method}", {shim} }},\n')
            argc = len(args) + 1
            if method in SHARED:
                continue
            if f"{iface}.{method}" in MANUAL:
                out.append(f"static void {shim}(void);   /* d3d8.c */\n")
                continue
            before, after, call = [], [], []
            for i, (kind, name) in enumerate(args, 1):
                base = kind.replace("const ", "").replace("*", "").strip()
                stars = kind.count("*")
                if base in interfaces and stars == 2:
                    before.append(f"    {base} *o{i} = NULL;\n")
                    call.append(f"A32({i}) ? &o{i} : NULL")
                    after.append(f"    if (A32({i})) MEM32(A32({i})) = wrap_{base}(o{i});\n")
                elif base in interfaces and stars == 1:
                    call.append(f"({base} *)host_of(A32({i}))")
                elif kind in ("REFIID", "REFGUID"):
                    call.append(f"({kind})APTR({i})")
                elif stars:
                    call.append(f"({kind})APTR({i})")
                elif kind == "float":
                    call.append(f"as_float(A32({i}))")
                elif kind in ("HWND", "HMONITOR"):
                    raise SystemExit(f"{iface}.{method} takes a window: handle it in d3d8.c")
                else:
                    call.append(f"({kind})A32({i})")
            out.append(f"static void {shim}(void) {{\n")
            out.append(f"    {iface} *self = ({iface} *)host_of(A32(0));\n")
            if iface == "IDirect3DDevice8" and method.startswith("Draw"):
                out.append("#ifdef HP2_COUNT_DRAW\n    HP2_COUNT_DRAW();\n#endif\n")
            out.extend(before)
            invoke = f"self->lpVtbl->{method}({', '.join(['self'] + call)})"
            if ret == "void":
                out.append(f"    {invoke};\n")
                result = "0"
            elif ret == "HMONITOR":
                out.append(f"    (void){invoke};\n")
                result = "1"
            else:
                out.append(f"    uint32_t r = (uint32_t){invoke};\n")
                result = "r"
            if ret == "HRESULT":
                out.append(f'    if ((int32_t)r < 0) failed("{iface}::{method}", r);\n')
            out.extend(after)
            out.append(f"    RET({result}, {argc});\n}}\n")
        out.append(f"static const win32hle_shim {iface}_shims[] = {{\n" + "".join(rows) + "    { 0, 0 } };\n")
    Path(sys.argv[2]).write_text("".join(out))
    print("d3d8:", ", ".join(f"{n} {len(interfaces[n])}" for n in names))


if __name__ == "__main__":
    main()
