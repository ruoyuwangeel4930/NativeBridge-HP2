# Third-party components

The [MIT license](LICENSE) covers the project's own source code and documentation. The build downloads the following upstream components separately. Each component retains its own license and notices.

| Component | Role | Pinned reference |
| --- | --- | --- |
| [PCRecomp](https://github.com/sp00nznet/pcrecomp) | x86 translation and Windows API runtime | [f7aa4db](https://github.com/sp00nznet/pcrecomp/tree/f7aa4db1528c87ef63e4877f619307913e577944) |
| [Capstone](https://pypi.org/project/capstone/5.0.9/) and [pefile](https://pypi.org/project/pefile/2024.8.26/) | Disassembly and PE parsing | 5.0.9 and 2024.8.26 |
| [SDL](https://github.com/libsdl-org/SDL/tree/8e37db5e797b6167f3a00d697d816a684bd259c7) | Window, audio, controller and Android integration | 3.4.10 |
| [glslang](https://github.com/KhronosGroup/glslang/tree/1464ad159135ddc44e9c0a398d29e29ef833061f) | Host shader compiler | 1464ad1 |
| [DXVK](https://github.com/doitsujin/dxvk/tree/2b1a284f8453baa2bd193709b67e5183074c74ba) | Direct3D 8 and 9 to Vulkan | 2.6.1 with [local changes](oss/dx/README.md) |
| [libdisplay-info](https://github.com/doitsujin/libdisplay-info/tree/275e6459c7ab1ddd4b125f28d0440716e4888078) | Display information | 275e645 |
| [Vulkan-Headers](https://github.com/KhronosGroup/Vulkan-Headers/tree/234c4b7370a8ea3239a214c9e871e4b17c89f4ab) and [SPIRV-Headers](https://github.com/KhronosGroup/SPIRV-Headers/tree/8b246ff75c6615ba4532fe4fde20f1be090c3764) | Graphics API headers | 234c4b7 and 8b246ff |
| [MinGW DirectX headers](https://github.com/Joshua-Ashton/mingw-directx-headers/tree/9df86f2341616ef1888ae59919feaa6d4fad693d) | Native DirectX declarations | 9df86f2 |
| [Meson](https://pypi.org/project/meson/1.12.1/) | DXVK build system | 1.12.1 |

The authoritative hashes are in [oss/prepare.py](oss/prepare.py), [oss/deps/source.py](oss/deps/source.py) and [oss/dx/build.py](oss/dx/build.py). [The downloader](scripts/dependencies.py) uses GitHub archive URLs and PyPI wheel metadata. It accepts only matching source trees and wheel digests. Toolchain inputs such as the Android SDK, NDK and JDK are installed separately.

The local build collects notices in `out/dx-local/notices/` and includes them with the PCRecomp license under the APK's `assets/notices/`. Review the exact upstream terms and the files being distributed before any release. Game files, generated translations, music, screenshots and original game artwork are excluded from this repository. The source build uses a simple vector NB launcher mark.
