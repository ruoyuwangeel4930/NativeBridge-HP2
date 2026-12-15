#!/bin/bash
# Offline host tools and Android dependencies, no global install.
set -euo pipefail
root="$(cd "$(dirname "$0")/../.." && pwd)"
scripts="$root/oss/deps"
work="$root/out/deps"
prefix="$work/prefix"
src="${ARCHIVES:-$HOME/Downloads}"
src="$(cd "$src" && pwd)"
sdk="${ANDROID_SDK_ROOT:-${ANDROID_HOME:-$HOME/Library/Android/sdk}}"
ndk="${ANDROID_NDK_HOME:-$sdk/ndk/27.1.12297006}"
jobs="${JOBS:-5}"
mkdir -p "$work"
cd "$work"
build_sdl() {
  python3 "$scripts/source.py" "$src" SDL
  cmake -S SDL-release-3.4.10 -B sdl-build -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$ndk/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-28 \
    -DANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON -DCMAKE_SHARED_LINKER_FLAGS=-Wl,-z,max-page-size=16384 \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$prefix/arm64" -DCMAKE_INSTALL_LIBDIR=lib \
    -DSDL_TEST_LIBRARY=OFF -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF \
    -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_INSTALL=ON -DSDL_INSTALL_CPACK=OFF
  cmake --build sdl-build -j "$jobs"
  cmake --install sdl-build
  test -e "$prefix/arm64/lib/pkgconfig/sdl3.pc"
  local pcdir="$prefix/arm64/lib/pkgconfig"
  if [[ ! -e "$pcdir/SDL3.pc" ]]; then
    ln -s sdl3.pc "$pcdir/SDL3.pc"
  fi
  "$ndk/toolchains/llvm/prebuilt/darwin-x86_64/bin/llvm-readelf" -hlWd --dyn-syms \
    "$prefix/arm64/lib/libSDL3.so" > sdl3.elf
  python3 - <<'PY'
from pathlib import Path
elf = Path("sdl3.elf").read_text()
loads = [int(line.split()[-1], 0) for line in elf.splitlines() if line.strip().startswith("LOAD ")]
if not loads or min(loads) < 16384:
    raise SystemExit("SDL3 segment alignment check failed")
for item in ["AArch64", "Library soname: [libSDL3.so]", "SDL_Vulkan_CreateSurface", "SDL_GetAndroidJNIEnv"]:
    if item not in elf:
        raise SystemExit("Missing " + item)
print("SDL3 ARM64 checks passed. LOAD alignments", loads)
PY
}
build_glslang() {
  python3 "$scripts/source.py" "$src" glslang
  cmake -S glslang-main -B glslang-build -G Ninja \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$prefix" \
    -DENABLE_OPT=OFF -DENABLE_HLSL=OFF -DGLSLANG_TESTS=OFF \
    -DENABLE_GLSLANG_BINARIES=ON -DGLSLANG_ENABLE_INSTALL=ON
  cmake --build glslang-build -j "$jobs"
  cmake --install glslang-build
  "$prefix/bin/glslangValidator" --version
  "$prefix/bin/glslangValidator" --quiet --target-env vulkan1.3 \
    --vn color --depfile color.h.d "$root/vk/color.vert" -o color.h
  grep -q 'uint32_t color\[\]' color.h
  "$prefix/bin/glslangValidator" --quiet --target-env vulkan1.3 "$root/vk/color.vert" -o color.spv
  "$ndk/shader-tools/darwin-x86_64/spirv-val" --target-env vulkan1.3 color.spv
  echo "Shader header and SPIR-V validation passed."
}
case "${1:-all}" in
  all) build_sdl; build_glslang ;;
  sdl) build_sdl ;;
  glslang) build_glslang ;;
  *) echo "usage: $0 [all|sdl|glslang]" >&2; exit 1 ;;
esac
