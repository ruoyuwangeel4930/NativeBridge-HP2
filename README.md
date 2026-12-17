<h1 align="center">NativeBridge HP2</h1>

<p align="center"><strong>Need for Speed: Hot Pursuit 2 on Android</strong><br>
Race with a gamepad or touch controls, in widescreen or classic 4:3.</p>

<p align="center">
  <a href="#watch-the-demo">Watch the demo</a> ·
  <a href="#what-you-need">What you need</a> ·
  <a href="#build-an-apk">Get started</a> ·
  <a href="#install-and-play">Controls</a>
</p>

NativeBridge HP2 is a **native Android port** of the 2002 PC game. Your Mac recompiles your copy for the phone’s ARM64 processor and builds an Android installer (APK). Once installed, you can race offline without a PC emulator.

**Bring your own PC game files.** This unofficial project provides the tools. There is no game, EXE or ready-made APK to download here.

<table>
  <tr>
    <td width="50%" align="center"><img src="https://github.com/user-attachments/assets/6608aa40-7f59-4062-98b0-0a893ffcd79d" alt="The Championship event tree with completed and upcoming races"><br><strong>Choose a championship</strong></td>
    <td width="50%" align="center"><img src="https://github.com/user-attachments/assets/cf83233d-cb1b-45b7-a3d8-25a5e4187044" alt="A red HSV Coupé GTS with Manual selected for the transmission"><br><strong>Pick a car and transmission</strong></td>
  </tr>
  <tr>
    <td align="center"><img src="https://github.com/user-attachments/assets/690f5f11-7325-488f-bea5-010757152b4b" alt="The game's graphics menu with 2394 × 1083 selected"><br><strong>Fit the game to your screen</strong></td>
    <td align="center"><img src="https://github.com/user-attachments/assets/61082e19-8caa-44ca-b99d-d4a396d8d77e" alt="A yellow Lotus races along the coast in full screen with on-screen steering, shift, brake and gas buttons"><br><strong>Drive with touch controls</strong></td>
  </tr>
</table>

## Watch the demo

Jump to **1:12** for the race countdown or watch the full **2:10** demo.

https://github.com/user-attachments/assets/9c31deab-af76-41cd-b904-3d2a36cb7398

**0:00** Menus and settings &nbsp; · &nbsp; **1:06** Car selection &nbsp; · &nbsp; **1:12** Race countdown

### Test setup

The video shows a gamepad race. We captured all four screenshots directly on the phone.

| | What we used |
| --- | --- |
| **Phone** | REDMAGIC 10 Pro (NX789J) running Android 16, with a 2688 × 1216 display |
| **Gamepad** | REDMAGIC Shadow Blade Gamepad 3. Android lists it as `REDMAGIC Blade Gamepad 3`. |
| **Video demo** | The game runs at the phone’s full **2688 × 1216** resolution without stretching. |

For [three separate performance tests](mobile/PERFORMANCE-v078.md), we used **2394 × 1083** with Car Detail, Special Effects and World Detail at maximum. Version 0.7.8 averaged **59.96 FPS** over nearly eight minutes of driving. The slowest second delivered 52 frames. Results vary by phone and race.

## What you need

| | Check before you start |
| --- | --- |
| **Game** | A [compatible PC installation](#check-your-game-version-first) with the original data folders and soundtrack. Only one version of `NFSHP2.exe` works. |
| **Computer** | A Mac with Apple silicon (M-series) and several GB of free space. The setup guide walks you through the tools. |
| **Phone** | A 64-bit ARM Android device running Android 9 or later. Its graphics driver must support Vulkan 1.3 and [these features](oss/dx/README.md). |
| **Controller** | Optional. Plug one in or pair it and the touch buttons hide automatically. |

The game targets 60 Hz. Busy scenes can slow down. Multiplayer and cinematic videos are disabled. [See known limitations](docs/BUILD.md#known-limitations).

## Build an APK

### Set up your Mac

Follow the [one-time setup guide](docs/BUILD.md#1-set-up-the-mac) to install the tools and open the project in Terminal. Keep that Terminal window open for the next two steps.

### Check your game version first

Copy this block into Terminal. A window will open. Choose the **whole game folder** containing `NFSHP2.exe`, `Cars` and `tracks`.

```bash
game_dir="$(osascript -e 'POSIX path of (choose folder with prompt "Choose your Hot Pursuit 2 PC game folder")')" &&
  ./build-apk "$game_dir" --check
```

If you see **Compatible local input**, you can build. If the check fails, compare your folder with the [expected files](docs/BUILD.md#game-directory). This check runs offline and leaves your files unchanged.

<details>
<summary>Which version of NFSHP2.exe works?</summary>

The supported executable is a third-party modification of unverified origin. Only use files you trust and have permission to use. The checker compares the file's SHA-256 fingerprint with this value.

```text
2cc7ccc3d68e375a40c02439a062ceb54b614926d3f1dfbc86d6fd6770c9cc47
```

A matching fingerprint identifies the version. It cannot establish that a file is trustworthy. The project neither supplies nor downloads the executable.

</details>

### Create your installer

In the same Terminal window, run

```bash
./build-apk "$game_dir" -o "$HOME/Desktop/HP2.apk"
```

The first build downloads the open-source tools it needs. When it finishes, look for **HP2.apk** on your Desktop. Keep the APK private because it contains your game files.

[Build with a folder path instead](docs/BUILD.md#2-build) · [Troubleshooting](docs/BUILD.md#troubleshooting)

## Install and play

1. Copy **HP2.apk** to your phone. Open it in the Files app and tap **Install**.
2. Turn the phone sideways and open **NFS HP2**. The first launch takes longer while the game unpacks.
3. Choose **Quick Race** for a first drive or **Championship** to start a career.

| To do this | Use |
| --- | --- |
| Navigate menus | D-pad or left stick, **A** to confirm, **B** to go back |
| Steer, accelerate and brake | Left stick, **RT** for gas, **LT** for braking or reverse |
| Use the handbrake or change camera | **X** for handbrake, **Y** for camera |
| Shift manually | Choose **Manual** on Car Select and confirm with **A**. Use **RB** to shift up and **LB** to shift down. |
| Change the screen shape | **Options → Customize Graphics → Screen Resolution**. Select a mode that fits your phone, or choose **800 × 600** for classic 4:3 with side bars. |
| Toggle touch controls or the frame counter | Tap the upper-left corner for touch controls or the upper-right corner for the yellow frame counter. |

> [!TIP]
> **Keep your saves when updating.** Back up `~/.config/nativebridge-hp2/signing` privately on your Mac. Use the same signing key to install updates over the existing app. Uninstalling can erase your saves.

[Controls and graphics](mobile/README.md) · [Installing updates](docs/BUILD.md#3-install-and-keep-saves) · [Performance measurements](mobile/PERFORMANCE-v078.md)

## For developers

The build translates the PC game code from x86 to ARM64 on your Mac. The Android app uses SDL3 for input and DXVK for graphics.

Use `bash scripts/check.sh` to run the offline tests without game files, the Android SDK or a phone. The checks need Python 3.11 and Clang.

| Area | Start here |
| --- | --- |
| CLI, dependency cache and signing | [scripts](scripts/) and [build pipeline](docs/BUILD.md#build-pipeline) |
| Static x86 translation and CPU helpers | [oss/port](oss/port/README.md) |
| Windows imports and D3D8 adapters | [Runtime overview](mobile/WIN32_RUNTIME.md) and [hp2](hp2/) |
| Android UI, input, timing and diagnostics | [mobile/app](mobile/app/) and [mobile/phone](mobile/phone/README.md) |
| Data validation and extraction | [mobile/data](mobile/data/README.md) |
| Upstream projects and release checks | [Third-party components](THIRD_PARTY.md) and [contributing](CONTRIBUTING.md) |

## Acknowledgments

Thanks to everyone who builds and maintains these open-source projects.

- **[PCRecomp](https://github.com/sp00nznet/pcrecomp)** provides the foundation for static recompilation and implements many of the Windows functions the game calls.
- **[DXVK](https://github.com/doitsujin/dxvk)** translates the game's Direct3D 8 graphics calls to Vulkan.
- **[SDL3](https://github.com/libsdl-org/SDL)** handles the game window, audio and controller input on Android.
- **[pefile](https://pypi.org/project/pefile/)** reads the PC executable, and **[Capstone](https://pypi.org/project/capstone/)** decodes its x86 instructions.

See [dependencies and versions](THIRD_PARTY.md) and [our changes to DXVK for Android](oss/dx/README.md#local-changes).

## License

The project's own source code and documentation, including the v0.7.8 source snapshot, are available under the [MIT License](LICENSE). Keep the copyright and license notice with copies or substantial portions of this software.

[Third-party components](THIRD_PARTY.md) retain their own licenses. The game, its executable, music and artwork remain the property of their respective owners. The MIT license excludes game content, including what appears in the screenshots and video.

This is an unofficial experimental port, independent of EA.
