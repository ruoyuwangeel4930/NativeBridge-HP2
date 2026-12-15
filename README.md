# NativeBridge HP2

Build a signed **Android ARM64 APK** from a compatible local installation of *Need for Speed: Hot Pursuit 2* (PC, 2002). The build translates the x86 game code locally and runs it with a native Android runtime, SDL3 and DXVK.

**Source only. This repository provides no EXE, game files, music, translated game code or APK.** The build downloads open-source dependencies. It never downloads the game. Use only files you are authorized to use and keep your resulting APK private.

## Build an APK

On an Apple silicon Mac with the [prerequisites](#prerequisites) installed, run this from the repository root.

```bash
./build-apk "/path/to/NFSHP2" -o "$HOME/Desktop/HP2.apk"
```

The first run checks your files, fetches pinned dependencies, creates a local signing key, compiles the game and verifies the signed APK. It prints the output path and SHA-256 on success. It leaves the PC installation untouched and does not install anything on your phone.

### Check your game version first

**Only one revision of `NFSHP2.exe` is supported.** The filename, region and box edition alone cannot identify it. Other retail executables can have different code layouts. The supported image is a third-party modified build whose provenance has not been independently verified. The hash identifies the revision and does not establish trust.

| File | Required SHA-256 |
| --- | --- |
| `NFSHP2.exe` | `2cc7ccc3d68e375a40c02439a062ceb54b614926d3f1dfbc86d6fd6770c9cc47` |

Use Python 3.11 to check the **whole installation** before setting up the Android toolchain. This command is offline and writes no files.

```bash
./build-apk "/path/to/NFSHP2" --check
```

A matching install reports `Compatible local input: 1198 files, 549810361 bytes.` You need the original data folders, language files and soundtrack as well as the supported executable. See [input layout and common errors](docs/BUILD.md#game-directory) if the check fails.

### Prerequisites

| Where | Requirements |
| --- | --- |
| Build machine | Apple silicon macOS, Xcode Command Line Tools, native Python 3.11, JDK 17, CMake, Ninja, pkg-config and curl |
| Android SDK | Platform 35, Build Tools 35.0.0 and NDK 27.1.12297006 |
| Phone | ARM64, Android 9 (API 28) or newer, Vulkan 1.3 with the [features DXVK requires](oss/dx/README.md) |

**[Follow the setup guide](docs/BUILD.md)** for install commands, offline builds, signing, updates and troubleshooting. The first compilation takes longer than subsequent builds. Keep the repository path free of spaces. Quoted game and output paths can contain spaces.

## Install and play

Transfer the APK to your phone, or use ADB with the intended device selected.

```bash
adb install -r "$HOME/Desktop/HP2.apk"
```

**Keep your signing directory** at `~/.config/nativebridge-hp2/signing` backed up privately. Android requires the same key to update an existing install. If another signature is already installed, stop and check your backup. Uninstalling can erase your saves.

- **Drive** with the left stick, RT for throttle, LT for brake, X for handbrake and Y for camera. A connected controller hides the touch buttons.
- **Adjust the display** under Options → Customize Graphics → Screen Resolution. Native, widescreen and 4:3 modes preserve aspect ratio.
- **Show frame timing** by tapping the upper-right corner. Version 0.7.8 targets 60 Hz. Some busy scenes still miss refreshes.

[Controls and graphics](mobile/README.md) · [Performance measurements](mobile/PERFORMANCE-v078.md) · [Known limitations](docs/BUILD.md#known-limitations)

## For developers

Start with `bash scripts/check.sh` to run synthetic tests without game files, the Android SDK or a phone. The checks need Python 3.11 and Clang.

| Area | Start here |
| --- | --- |
| CLI, dependency cache and signing | [scripts](scripts/) and [build pipeline](docs/BUILD.md#build-pipeline) |
| Static x86 translation and CPU helpers | [oss/port](oss/port/README.md) |
| Windows imports and D3D8 adapters | [Runtime overview](mobile/WIN32_RUNTIME.md) and [hp2](hp2/) |
| Android UI, input, timing and diagnostics | [mobile/app](mobile/app/) and [mobile/phone](mobile/phone/README.md) |
| Data validation and extraction | [mobile/data](mobile/data/README.md) |
| Upstream projects and release checks | [Third-party components](THIRD_PARTY.md) and [contributing](CONTRIBUTING.md) |

## License

The project's own source code and documentation, including the v0.7.8 source snapshot, are available under the [MIT License](LICENSE). Keep the copyright and license notice with copies or substantial portions of this software.

[Third-party components](THIRD_PARTY.md) retain their own licenses. The MIT license does not cover the original game, its executable, music, artwork or other game assets. A locally built APK contains game files. Keep it private.

This is an unofficial experimental port, independent of EA.
