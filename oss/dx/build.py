#!/usr/bin/env python3
"""Build the native D3D8/9 Android pair from verified source archives, offline."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import shutil
import subprocess
import struct
import venv
from zipfile import ZipFile

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "out/dx-local"
SRC = OUT / "dxvk-2.6.1"
BUILD = OUT / "build"
DEST = OUT / "arm64-v8a"
PREFIX = ROOT / "out/deps/prefix"
SDK = Path(os.environ.get("ANDROID_SDK_ROOT") or os.environ.get("ANDROID_HOME") or Path.home() / "Library/Android/sdk")
NDK = Path(os.environ.get("ANDROID_NDK_HOME", SDK / "ndk/27.1.12297006"))
HOST = {"Darwin": "darwin-x86_64", "Linux": "linux-x86_64"}[platform.system()]
BIN = NDK / "toolchains/llvm/prebuilt" / HOST / "bin"
WHEEL = "meson-1.12.1-py3-none-any.whl"
MESON_SHA256 = "930bc7542cbd9f57009e182fd014eba48cf1a0180a7b9006d2d32d8f168d8b02"
# Project name, upstream commit, content-tree SHA-256 and extraction target.
TREES = [
    ("dxvk", "2b1a284f8453baa2bd193709b67e5183074c74ba",
     "e84d9b6c87b91bdcfe6a50463d5304c16d936a9ad63fe2829ab63c738d9a049d", SRC),
    ("libdisplay-info", "275e6459c7ab1ddd4b125f28d0440716e4888078",
     "26a171c5a642f0a43c3d12046796c5c194cbf89fe7e47147a596d58d10d572a2", SRC / "subprojects/libdisplay-info"),
    ("Vulkan-Headers", "234c4b7370a8ea3239a214c9e871e4b17c89f4ab",
     "d8d8fd9c41626883b2b864f6a54b1501dea5e12222a737713d5371e8f369c511", SRC / "include/vulkan"),
    ("SPIRV-Headers", "8b246ff75c6615ba4532fe4fde20f1be090c3764",
     "346aa181867be934d0583e2dbfbdec633a1119b6b1ac402b4374549ffca92037", SRC / "include/spirv"),
    ("mingw-directx-headers", "9df86f2341616ef1888ae59919feaa6d4fad693d",
     "1c05db06d26b638bb43a2db354145d4e0f758e5088d4a10b3011417395a9316e", SRC / "include/native/directx"),
]


def check(condition, reason):
    if not condition:
        raise SystemExit(reason)


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def save(path, data):
    data = data.encode() if isinstance(data, str) else data
    if not path.is_file() or path.read_bytes() != data:
        path.parent.mkdir(exist_ok=True, parents=True)
        path.write_bytes(data)


def replace_once(s, pattern, replacement):
    s, count = re.subn(pattern, lambda _: replacement, s, flags=re.MULTILINE)
    check(count == 1, f"Unexpected DXVK source ({count} matches): {pattern}")
    return s


def patch(name, data):
    if name == "meson.build":
        # Meson normally emits DT_SONAME=lib*.so.0. Android packages unversioned names.
        s = replace_once(data.decode(), r"^  dxvk_so_version = \{'version'.*$", "  dxvk_so_version = {}")
        s = replace_once(s, r"^  lib_sdl3 = dependency\(.*$", "  lib_sdl3 = dependency('sdl3', method: 'pkg-config', required: true)")
        s = replace_once(s, r"^  lib_sdl2 = dependency\(.*$", "  lib_sdl2 = disabler()")
        s = replace_once(s, r"^  lib_glfw = dependency\(.*$", "  lib_glfw = disabler()")
        s = replace_once(s, r"^  link_args \+= \[\n    '-static-libgcc',\n    '-static-libstdc\+\+',\n  \]$", "")
        return s
    if name == "src/wsi/meson.build":
        s = data.decode()
        return replace_once(s, r"^    lib_sdl2\.partial_dependency.*\n    lib_glfw\.partial_dependency.*$", "")
    if name == "src/wsi/sdl3/wsi_platform_sdl3.cpp":
        return replace_once(data.decode(), r'"libSDL3\.so\.0"', '"libSDL3.so"')
    if name == "src/d3d9/d3d9_swapchain.cpp":
        # For Android's SDR surface prefer RGBA8 directly. A BGRA8 request
        # can skip supported RGBA8 and fall forward to packed RGB10A2.
        # This only affects the presentation target, never the D3D buffers.
        return replace_once(data.decode(),
                            r"^        return \{ VK_FORMAT_B8G8R8A8_UNORM, m_colorspace \};$",
                            "        return { VK_FORMAT_R8G8B8A8_UNORM, m_colorspace };")
    if name == "src/d3d9/d3d9_common_buffer.h":
        # Do not lose the current mapping when the driver cannot rename it.
        # Leave the ordinary synchronized lock available for a retry.
        return replace_once(data.decode(), r"^      m_allocation = GetMapBuffer\(\)->allocateStorage\(\);$",
                            """      try {
        auto next = GetMapBuffer()->allocateStorage();
        if (unlikely(!next || !next->mapPtr()))
          return nullptr;
        m_allocation = std::move(next);
      } catch (const DxvkError&) {
        return nullptr;
      } catch (const std::bad_alloc&) {
        return nullptr;
      }""")
    if name == "src/d3d9/d3d9_device.cpp":
        # Work on the real device state under LockDevice, after validation,
        # clipping and state-block recording. An identical float packet must
        # not force another constant buffer allocation on the next draw.
        before = "      constSet.maxChangedConstF = std::max(constSet.maxChangedConstF, StartRegister + Count);"
        s = replace_once(data.decode(), r"^      auto bufferSlice = pResource->DiscardMapSlice\(\);$",
                         """      auto bufferSlice = pResource->DiscardMapSlice();
      if (unlikely(!bufferSlice))
        return D3DERR_OUTOFVIDEOMEMORY;""")
        check(s.index("return m_recorder->SetShaderConstants<") < s.index(before), "Shader recording changed")
        return replace_once(s, "^" + re.escape(before) + "$", """      // Keep the original path for any extension of the uploaded range.
      // No shadow cache. Existing dirty bits, including those set by shader
      // changes, must survive even when this write is redundant.
      const Vector4* regs = ProgramType == DxsoProgramTypes::VertexShader
        ? m_state.vsConsts->fConsts : m_state.psConsts->fConsts;
      if (StartRegister + Count <= constSet.maxChangedConstF
       && std::memcmp(regs + StartRegister, pConstantData, sizeof(Vector4) * Count) == 0)
        return D3D_OK;

""" + before)
    if name == "src/dxvk/shaders/dxvk_present_common.glsl":
        # Presenter uses VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR. Do not forward
        # the game's intermediate alpha to the display plane.
        return replace_once(data.decode(), r"^vec4 sc_rgb_to_output\(vec4 color\) \{$",
                            "vec4 sc_rgb_to_output(vec4 color) {\n  color.a = 1.0f;")
    if name == "src/dxvk/dxvk_memory.cpp":
        # The node pool has a single non-atomic free list. allocateMemory,
        # allocateDedicatedMemory and freeAllocation already hold m_mutex.
        # Imports and sparse-only allocations can race those paths.
        s = data.decode()
        for fn in ("importBufferResource", "importImageResource", "createAllocation"):
            pattern = (r"^  [^\n]+ DxvkMemoryAllocator::" + fn +
                       r"\(\n(?:[^{}\n]+\n)*[^{}\n]+\{\n"
                       r"(?=    (?:auto|Rc<DxvkResourceAllocation>) allocation = m_allocationPool.create\(this, nullptr\);)")
            matches = list(re.finditer(pattern, s, re.MULTILINE))
            check(len(matches) == 1, "Review DXVK allocation locking: " + fn)
            at = matches[0].end()
            s = s[:at] + "    std::lock_guard<dxvk::mutex> lock(m_mutex);\n" + s[at:]
        check(s.count("m_allocationPool.create(this, nullptr)") == 3, "Unexpected allocation path")
        return s
    if name == "src/d3d8/d3d8_d3d9_util.h":
        # -1u is out of range for this enum. Clang can discard both non-sampler paths.
        return replace_once(data.decode(), r'D3DSAMPLERSTATETYPE\(-1u\)', 'D3DSAMP_FORCE_DWORD')
    if name == "src/d3d8/d3d8_device.cpp":
        s = data.decode()
        check(s.count('stateType != -1u') == 2, "Sampler dispatch changed")
        return s.replace('stateType != -1u', 'stateType != d3d9::D3DSAMP_FORCE_DWORD')
    if name == "src/d3d8/d3d8_interface.cpp":
        return replace_once(data.decode(), r'(?=    if \(FAILED\(m_d3d9->QueryInterface)',
                            '    if (m_d3d9 == nullptr) throw DxvkError("D3D9 initialization failed");\n')
    if name == "src/d3d8/d3d8_main.cpp":
        return replace_once(data.decode(), r'dxvk::CreateD3D8\(&pDirect3D\);',
                            'try { dxvk::CreateD3D8(&pDirect3D); }\n'
                            '    catch (const dxvk::DxvkError& e) { dxvk::Logger::err(e.message()); return nullptr; }\n'
                            '    catch (...) { dxvk::Logger::err("Direct3DCreate8 failed"); return nullptr; }')
    return data


def prepare(cache):
    check((cache / WHEEL).is_file() and digest(cache / WHEEL) == MESON_SHA256, f"Missing or unexpected {WHEEL}")
    for name, commit, expected, target in TREES:
        path = cache / f"{name}-{commit}.zip"
        if name == "dxvk" and not path.is_file():
            path = cache / "dxvk-2.6.1.zip"
        check(path.is_file(), f"Missing {path}")
        with ZipFile(path) as archive:
            check(archive.comment == commit.encode(), f"Commit mismatch in {name}")
            check(sum(item.file_size for item in archive.infolist()) < 128 * 1024**2, "Unexpected archive size")
            tree = hashlib.sha256()
            files = []
            for item in sorted(archive.infolist(), key=lambda x: x.filename):
                if item.is_dir():
                    continue
                rel = item.filename.split("/", 1)[1]
                check((target / rel).resolve().is_relative_to(target), "Invalid zip path")
                data = archive.read(item)
                tree.update(rel.encode() + b"\0" + hashlib.sha256(data).digest())
                files.append((rel, data))
            check(tree.hexdigest() == expected, f"Content mismatch in {name}")
            for rel, data in files:
                save(target / rel, patch(rel, data) if target == SRC else data)
    (SRC / "subprojects/libdisplay-info/tool/gen-search-table.py").chmod(0o755)


def configure():
    pkg = shutil.which("pkg-config")
    check(pkg, "Install pkg-config")
    pc = PREFIX / "arm64/lib/pkgconfig"
    check((pc / "sdl3.pc").is_file(), "Build Android SDL3 first")
    check((PREFIX / "bin/glslangValidator").is_file(), "Build host glslangValidator first")
    check((BIN / "llvm-readelf").is_file(), f"NDK not found at {BIN}")
    arch = "aarch64-linux-android28"
    flags = ["-Wno-macro-redefined", "-DVK_USE_PLATFORM_ANDROID_KHR", "-DVK_ENABLE_BETA_EXTENSIONS"]
    links = ["-Wl,-z,max-page-size=16384", "-Wl,-z,common-page-size=16384"]
    cross = OUT / "android-arm64.ini"
    save(cross, f"""[binaries]
c = '{BIN}/{arch}-clang'
cpp = '{BIN}/{arch}-clang++'
ar = '{BIN}/llvm-ar'
strip = '{BIN}/llvm-strip'
pkg-config = '{pkg}'
[properties]
needs_exe_wrapper = true
pkg_config_libdir = '{pc}'
[built-in options]
c_args = {flags}
cpp_args = {flags}
c_link_args = {links}
cpp_link_args = {links}
[host_machine]
system = 'linux'
cpu_family = 'aarch64'
cpu = 'aarch64'
endian = 'little'
""")
    return cross



def shaders():
    validator = NDK / "shader-tools" / HOST / "spirv-val"
    count = 0
    for header in sorted((BUILD / "src").rglob("*.h")):
        if header.name == "version_ignored.h":
            continue
        words = [int(w, 16) for w in re.findall(r"0x[0-9a-fA-F]{8}", header.read_text())]
        check(words and words[0] == 0x07230203, f"Not SPIR-V: {header}")
        result = subprocess.run([validator, "--target-env", "vulkan1.3", "-"],
                                input=struct.pack(f"<{len(words)}I", *words))
        check(result.returncode == 0, f"Invalid shader: {header.name}")
        count += 1
    check(count == 60, f"Expected 60 SPIR-V modules, got {count}")
    return count


def notices():
    notices = {
        "DXVK.txt": SRC / "LICENSE",
        "MinGW-w64.txt": SRC / "include/native/directx/COPYING.MinGW-w64.txt",
        "Vulkan-Headers.md": SRC / "include/vulkan/LICENSE.md",
        "Vulkan-Headers-Apache-2.0.txt": SRC / "include/vulkan/LICENSES/Apache-2.0.txt",
        "Vulkan-Headers-MIT.txt": SRC / "include/vulkan/LICENSES/MIT.txt",
        "SPIRV-Headers.txt": SRC / "include/spirv/LICENSE",
        "libdisplay-info.txt": SRC / "subprojects/libdisplay-info/LICENSE",
        "SDL3.txt": PREFIX / "arm64/share/licenses/SDL3/LICENSE.txt",
        "NDK-NOTICE.txt": NDK / "NOTICE",
        "NDK-toolchain.txt": NDK / "NOTICE.toolchain",
    }
    for name, source in notices.items():
        save(OUT / "notices" / name, source.read_bytes())
    save(OUT / "notices/MODIFICATIONS.txt",
         "DXVK 2.6.1 adapted for Android ARM64 in NativeBridge. Changed build settings, "
         "SDL3 SONAME, sampler sentinel, D3D8 factory error handling, locking for imported and sparse allocations, "
         "opaque RGBA8 SDR presentation, transactional buffer remapping and suppression of identical D3D9 float constant writes. See oss/dx/build.py.\n")


def inspect():
    stage = OUT / "stage/usr/local/lib"
    libs = [stage / f"libdxvk_d3d{i}.so" for i in (8, 9)]
    libs += [BIN.parent / "sysroot/usr/lib/aarch64-linux-android/libc++_shared.so",
             PREFIX / "arm64/lib/libSDL3.so"]
    system = {"libm.so", "libc.so", "libdl.so", "libandroid.so", "liblog.so",
              "libGLESv1_CM.so", "libGLESv2.so", "libOpenSLES.so"}
    available = system | {p.name for p in libs}
    report = {"target": "arm64-v8a", "api": 28, "dxvk": "2.6.1",
              "allocation_pool_locking": True, "prefer_opaque_rgba8_sdr": True,
              "skip_unchanged_float_constants": True,
              "preserve_map_on_discard_failure": True,
              "android_runtime_tested": False, "libraries": {}}
    symbols = {}
    for lib in libs:
        hdr = subprocess.check_output([BIN / "llvm-readelf", "-hlWd", lib], text=True)
        check("ELF64" in hdr and "AArch64" in hdr, f"Bad architecture: {lib}")
        check(re.search(r"\(SONAME\).*\[" + re.escape(lib.name) + r"\]", hdr), f"Bad SONAME: {lib}")
        check(not re.search(r"\((RUNPATH|RPATH|TEXTREL)\)", hdr), f"Bad ELF flags: {lib}")
        deps = re.findall(r"\(NEEDED\).*\[([^\]]+)\]", hdr)
        check(not set(deps) - available, f"Unresolved {lib.name} dependencies: {set(deps) - available}")
        loads = [l.split() for l in hdr.splitlines() if l.strip().startswith("LOAD ")]
        check(loads and all(int(l[-1], 16) >= 16384 and
              (int(l[1], 16) - int(l[2], 16)) % 16384 == 0 for l in loads), f"Bad alignment: {lib}")
        symbols[lib.name] = subprocess.check_output([BIN / "llvm-nm", "-D", lib], text=True)
        report["libraries"][lib.name] = {"sha256": digest(lib), "bytes": lib.stat().st_size,
                                         "needed": deps, "load_alignment": min(int(l[-1], 16) for l in loads)}
    for i, lib in enumerate(libs[:2], 8):
        check(f" T Direct3DCreate{i}\n" in symbols[lib.name], f"Missing Direct3DCreate{i}")
    check(libs[1].name in report["libraries"][libs[0].name]["needed"]
          and " U Direct3DCreate9\n" in symbols[libs[0].name], "D3D9 dependency missing")
    check(b"libSDL3.so\0" in libs[1].read_bytes(), "Android SDL3 lookup missing")
    funcs = (SRC / "src/wsi/sdl3/wsi_platform_sdl3_funcs.h").read_text()
    calls = re.findall(r"SDL_PROC\([^,]+,\s*(SDL_\w+),", funcs)
    exported = set(re.findall(r" T (SDL_\w+)(?:@@[\w.]+)?$", symbols["libSDL3.so"], re.MULTILINE))
    check(calls and not set(calls) - exported, f"Missing default SDL3 exports: {set(calls) - exported}")
    report["sdl_symbols_checked"] = len(calls)
    report["spirv_vulkan13_checked"] = shaders()
    notices()
    for lib in libs:
        save(DEST / lib.name, lib.read_bytes())
    save(OUT / "verified.json", json.dumps(report, indent=2) + "\n")
    print(f"Verified D3D8 -> D3D9, 60 SPIR-V modules, {len(calls)} SDL3 exports, ARM64 and 16 KiB alignment in {DEST}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cache", type=Path, nargs="?", default=Path(os.environ.get("ARCHIVES", Path.home() / "Downloads")))
    parser.add_argument("-j", type=int, default=int(os.environ.get("JOBS", min(6, os.cpu_count() or 2))))
    args = parser.parse_args()
    cache = args.cache.expanduser().resolve()
    OUT.mkdir(exist_ok=True, parents=True)
    prepare(cache)
    meson = OUT / "venv/bin/meson"
    if not meson.exists():
        venv.create(OUT / "venv", with_pip=True)
        subprocess.run([meson.parent / "python", "-m", "pip", "--isolated", "--disable-pip-version-check",
                        "install", "--no-index", "--no-cache-dir", cache / WHEEL], check=True)
    cross = configure()
    env = dict(os.environ, PATH=os.pathsep.join([str(PREFIX / "bin"), str(meson.parent), os.environ["PATH"]]))
    for key in ("PKG_CONFIG_PATH", "PKG_CONFIG_LIBDIR", "PKG_CONFIG_SYSROOT_DIR", "CFLAGS", "CXXFLAGS", "LDFLAGS", "CPATH"):
        env.pop(key, None)
    setup = [meson, "setup", BUILD, SRC, "--cross-file", cross, "--wrap-mode=nodownload",
             "-Dbuildtype=release", "-Doptimization=2", "-Ddxvk_native_wsi=sdl3",
             "-Denable_d3d8=true", "-Denable_d3d9=true", "-Denable_dxgi=false",
             "-Denable_d3d11=false", "-Denable_d3d10=false"]
    if (BUILD / "build.ninja").exists():
        setup.append("--reconfigure")
    subprocess.run(setup, env=env, cwd=OUT, check=True)
    check("-DDXVK_WSI_SDL3" in (BUILD / "compile_commands.json").read_text(), "SDL3 WSI was not configured")
    subprocess.run(["ninja", "-C", BUILD, "-j", str(args.j),
                    "src/d3d8/libdxvk_d3d8.so", "src/d3d9/libdxvk_d3d9.so"],
                   env=env, cwd=OUT, check=True)
    subprocess.run([meson, "install", "-C", BUILD, "--no-rebuild", "--destdir", OUT / "stage",
                    "--tags", "runtime"], env=env, cwd=OUT, check=True)
    inspect()


if __name__ == "__main__":
    main()
