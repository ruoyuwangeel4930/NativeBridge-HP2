# How the PC program runs on Android

The [translator](../oss/port/README.md) turns supported x86 functions into C on the Mac. The Android NDK compiles that code for ARM64. The local package also contains a copy of the input image for PE mapping and game data. A dispatch table maps 32-bit guest addresses to compiled functions.

## From a Windows call to a host function

1. The PE loader reads the import address table (IAT). The host registers PCRecomp handlers, game-specific adapters and [additional imports](imports/README.md).
2. The resolver binds each imported name or ordinal to a guest-visible entry. The call adapter decodes arguments from guest registers and memory.
3. For example, `nb_CreateFileW` converts a UTF-16 path and uses the runtime's file handling. The host wraps the file descriptor in a guest handle. A subsequent read copies bytes into guest memory.
4. The adapter returns through the emulated register and stack conventions. Graphics and input objects expose COM method tables with guest addresses. The adapters retain the corresponding native objects.

Windows system DLLs are not bundled. The runtime implements the subset of their interfaces needed for the supported game, with fixed responses for some desktop behavior. Direct3D 8 calls traverse the [COM adapter](../hp2/d3d8.c) and [DXVK](../oss/dx/README.md) before Vulkan.

## Static import coverage

| Module | Slots | Host behavior |
| --- | ---: | --- |
| KERNEL32 | 147 | Files, memory, threads and clocks |
| USER32 | 71 | Messages, pointer and keyboard state, partial desktop emulation |
| WS2_32 | 29 | Ordinal bindings with networking disabled in the Android build |
| IMM32 | 15 | Limited input method support |
| WINMM | 12 | Multimedia timers and callbacks |
| ADVAPI32 | 6 | In-process registry values including installation paths |
| GDI32 | 5 | Device capabilities and in-memory gamma tables |
| SHELL32 | 2 | Private documents paths |
| DSOUND | 2 | SDL audio mixing and playback |
| DINPUT | 1 | DirectInput object creation and gamepad methods |
| d3d8 | 1 | D3D8 factory and methods |

The supported image has 291 static imports and the translated table has 30,032 entries including aliases. [Binding checks](check/README.md) can verify registration. Dynamic lookup, unseen branches and the behavior of individual methods still require testing.
