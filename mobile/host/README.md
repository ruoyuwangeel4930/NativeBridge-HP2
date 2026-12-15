# ARM64 host runtime

[build.sh](build.sh) compiles the PCRecomp Windows runtime and the [game adapters](../../hp2/) into `out/mobile/host/libhp2host.a`. It also links an API 28 test target, checks the resulting AArch64 ELF and verifies 16 KiB segment alignment. The final link supplies the real dispatch table.

Use the same guest memory base and x87 flags in all linked objects. The Android runtime reserves a 4 GiB guest address range starting at `0x2000000000`. The host test uses a separate range on macOS. Guest pointers are 32-bit values and must be translated at the boundary.

After building the dependencies, use `HOST_TEST=1 bash mobile/host/build.sh` for a synthetic host check. It needs a host SDL3 installation. The test uses a fixture and does not launch the PC program. See [runtime internals](../WIN32_RUNTIME.md) for import handling.
