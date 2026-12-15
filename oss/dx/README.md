# Native DXVK for Android

[build.py](build.py) builds DXVK 2.6.1's D3D8 and D3D9 paths with SDL3 window integration. The device must support Vulkan 1.3 and the features used by this path, including BC textures, geometry shaders, clip and cull distances, robustBufferAccess2 and nullDescriptor. No software fallback for missing BC textures is included.

## Build and validation

The [main build](../../docs/BUILD.md) runs this stage automatically. To repeat it after preparing [SDL3 and glslang](../deps/README.md), use `python3.11 oss/dx/build.py "$PWD/out/archives"`.

| Output under out/dx-local | Contents |
| --- | --- |
| `arm64-v8a/` | D3D8, D3D9, SDL3 and the shared NDK C++ runtime |
| `verified.json` | ABI, API, ELF alignment, symbols, hashes, patch checks and shader validation |
| `notices/` | Dependency notices and modification summary |

The checks cover 60 shader modules, SDL entry points and 16 KiB ELF alignment. APK alignment is checked again after packaging.

## Local changes

- Synchronize the resource allocation pool in three concurrent entry points. See the [related upstream change](https://github.com/doitsujin/dxvk/commit/0847af33b77bf4006667530d0929b04a69864bdf).
- Prefer opaque RGBA8 for the Android SDR surface, preserve a supported format fallback and write full opacity in the final presentation pass. Offscreen blending is unchanged.
- Fix sampler sentinel handling, guard factory initialization, and use native SDL3 handles. The adapter translates guest COM pointers before entering the 64-bit library.
- Preserve the current mapping on a failed discard and skip identical float constant updates. See [rendering measurements](../../mobile/PERFORMANCE-v078.md).

The native layer uses an SDL Vulkan window and the SDL3 WSI driver. Keep Vulkan initialization, window recreation and real-time display checks in the device test plan.
