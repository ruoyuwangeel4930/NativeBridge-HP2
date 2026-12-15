# SDL3 and shader tools

The CLI caches [pinned dependencies](../../THIRD_PARTY.md) under `out/archives/` by default. To rebuild this stage manually from that cache, run

```bash
ARCHIVES="$PWD/out/archives" bash oss/deps/build.sh
```

[source.py](source.py) hashes each sorted relative filename, a NUL separator and the file's raw SHA-256. Archive compression and the outer folder name may differ. Unexpected file trees are rejected.

SDL3 is cross-compiled for Android ARM64 at API 28. The stage checks Vulkan and JNI exports and 16 KiB ELF alignment. glslang runs on the Mac. It compiles [a synthetic vertex shader](../../vk/color.vert) and the NDK validates the resulting SPIR-V. All outputs stay under `out/deps/`.
