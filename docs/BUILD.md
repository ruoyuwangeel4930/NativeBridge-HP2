# Build and update guide

[Back to the overview](../README.md) · [Controls](../mobile/README.md) · [Build dependencies](../THIRD_PARTY.md)

## 1. Set up the Mac

Use an **Apple silicon Mac**. Check **Apple menu → About This Mac** for an Apple M-series chip. Allow several GB of free space for tools, temporary files and the finished app.

### Get the tools

1. Press **Command + Space**, type **Terminal** and press Return. Run `xcode-select --install` and finish the installation if prompted. If the tools are already installed, continue.
2. Install [Homebrew](https://brew.sh/) if needed. Follow its **Next steps** to make the `brew` command available.
3. Copy the following lines into Terminal. They install Python, Java and the build tools, then tell the project where to find Java and Android Studio's default developer tools.

```bash
brew install python@3.11 openjdk@17 cmake ninja pkg-config
export JAVA_HOME="$(brew --prefix openjdk@17)/libexec/openjdk.jdk/Contents/Home"
export ANDROID_HOME="$HOME/Library/Android/sdk"
```

### Get the Android tools

Open [Android Studio](https://developer.android.com/studio) and find [SDK Manager](https://developer.android.com/studio/intro/update) under **More Actions** on the welcome screen or **Tools** inside a project. Check **Show Package Details** to see [individual versions](https://developer.android.com/studio/projects/install-ndk).

| Tab | Select |
| --- | --- |
| SDK Platforms | [Android 15, SDK Platform 35](https://developer.android.com/about/versions/15/setup-sdk) |
| SDK Tools | Android SDK Build-Tools 35.0.0 and NDK (Side by side) 27.1.12297006 |

Click **Apply** and wait for installation to finish. If **Android SDK Location** differs from the default above, set `ANDROID_HOME` to that location.

<details>
<summary>Alternative for existing Android command line tools</summary>

If you already use Android command line tools, the equivalent command is

```bash
"$ANDROID_HOME/cmdline-tools/latest/bin/sdkmanager" \
  "platforms;android-35" "build-tools;35.0.0" "ndk;27.1.12297006" "platform-tools"
```

Platform Tools provides `adb` for optional installation and diagnostics.

</details>

### Get the project

Use the same Terminal window. These commands download the project to your home folder and enter the new directory.

```bash
cd "$HOME"
git clone https://github.com/ruoyuwangeel4930/NativeBridge-HP2.git
cd NativeBridge-HP2
```

If you already downloaded the project, open its folder in Terminal instead. Keep the project path free of spaces and separate from your game folder. Your phone can stay disconnected until installation.

**[Return to the game folder picker](../README.md#check-your-game-version-first)** or use the manual commands below.

## Game directory

Pass the directory containing the **PC files**, not a disk image, installer, shortcut, EXE path or save directory. A matching installed layout looks like this.

```text
NFSHP2/
├── NFSHP2.exe
├── AI/          actors/      Cars/         Controllers/
├── EAGL/        FrontEnd/    Particle/     Text/     tracks/
└── audio/
    ├── music/
    ├── sfx/
    └── speech/
```

The [exact executable SHA-256](../README.md#check-your-game-version-first) and original file layout are required. Use a clean copy with the expected capitalization. All 23 original tracks and the music configuration are checked. Extra files with game data extensions inside those folders may change the layout digest. The installed layout needs no manifest. Extracted media with the supported `en-us_filelist.txt` are also recognized. The packer checks the root executable first and understands the older media layout.

```bash
./build-apk "/path/to/NFSHP2" --check
```

The command checks the executable revision, supported file set, size and format boundaries and the soundtrack digest. It does not authenticate arbitrary game data. It never runs the Windows installer or EXE on the Mac.

## 2. Build

```bash
./build-apk "/path/to/NFSHP2" -o "$HOME/Desktop/HP2.apk"
```

The first build downloads missing [pinned sources and Python wheels](../THIRD_PARTY.md) to `out/archives/`. The tools check file or tree digests. Leave `out/` in place for incremental builds. To reuse the cache without any network requests, add `--offline`.

| Option | Use |
| --- | --- |
| `--check` | Check local game files only, without creating a key or using the network |
| `-o FILE.apk` | Select the final file. The default is `HP2-ARM64-v078.apk` in your current directory |
| `--offline` | Fail with a list of missing archives if the cache is incomplete |
| `--force` | Replace a previous output APK only after successful verification |
| `ARCHIVES` | Override the dependency cache directory |
| `NB_SIGNING_DIR` | Use a dedicated, private signing directory outside the checkout |
| `JOBS` | Set the number of parallel guest compilation jobs, for example `JOBS=2` |

For a repeat build with a prefilled cache and a custom output file, run

```bash
ARCHIVES="$HOME/HP2-build-cache" JOBS=4 \
  ./build-apk "/path/to/NFSHP2" --offline -o "$HOME/Desktop/HP2-test.apk"
```

## 3. Install and keep saves

The output is signed for `dev.nativebridge.nfshp2` (version 0.7.8, code 21). Back up your entire signing directory securely. A new directory contains a PKCS#12 key, its local password file and the pinned certificate digest. Keep the directory private to its owner. Never commit or share it.

For a phone with an earlier private build, set `NB_SIGNING_DIR` to the original signing directory **before** building. A new certificate cannot update an app signed with the previous one. The older `dev.nativebridge.racer` package has separate saves.

```bash
"$ANDROID_HOME/platform-tools/adb" devices
"$ANDROID_HOME/platform-tools/adb" install -r "$HOME/Desktop/HP2.apk"
```

Select the correct device if more than one is connected. Launch **NFS HP2** in landscape and allow time for extraction. Keep app data intact across updates.

## Troubleshooting

| Symptom | Next step |
| --- | --- |
| Unsupported input | Compare the displayed SHA-256 with the supported revision. Renaming the EXE will not change it |
| Unexpected installation layout | Check folder names, file case, language files, original music and extra mods. Retry with a clean copy |
| Missing SDK or JDK | Check `ANDROID_HOME`, `JAVA_HOME`, and installed versions. A custom NDK can be selected with `ANDROID_NDK_HOME` |
| Missing archive or hash mismatch | Check the cache location. Move the affected archive aside and retry online with the pinned version |
| Staging area differs | Preserve the old `out/` privately, then use a fresh checkout. Keep your signing directory |
| Signing error or incompatible update | Restore the original signing directory and check its permissions. Avoid uninstalling or clearing app data |
| Vulkan initialization failed | Check [device features](../oss/dx/README.md). A Vulkan 1.3 version string alone is insufficient |

## Build pipeline

1. [build_apk.py](../scripts/build_apk.py) validates the PC installation, host tools and output destination. It prepares a dependency cache and a local signing identity.
2. [mobile/build.sh](../mobile/build.sh) builds PCRecomp tooling, SDL3, glslang and DXVK. [pack.py](../mobile/data/pack.py) stages the local game files.
3. PCRecomp disassembles the image. [The translator](../oss/port/README.md) generates C, resolves additional indirect targets and compiles ARM64 objects.
4. The host and phone layers link those objects with the runtime. Native and Java checks validate data extraction, input, JNI and Android packaging.
5. [package.sh](../mobile/package.sh) verifies APK signatures, certificate, permissions, native libraries, payload hashes and alignment. The CLI exports the verified APK and prints its SHA-256.

## Known limitations

- The executable layout is fixed. Other builds need separate analysis and validation.
- This offline port has no multiplayer. Cinematics are disabled. The app requests vibration access and no Internet permission.
- The renderer targets 60 Hz, with occasional slow frames. 144 Hz gameplay is not enabled. [Measurements and caveats](../mobile/PERFORMANCE-v078.md) describe the current baseline.
- Real-time artifacts on vehicle lights, tires and exhaust were absent in a later driving session. Screenshots could miss them. The responsible change has yet to be isolated.
- Static import coverage cannot guarantee that every indirect path works. A previous native crash still needs a confirmed cause. Keep matching symbols locally when investigating failures.
