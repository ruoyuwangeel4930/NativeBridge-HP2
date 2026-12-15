# Standalone Windows runtime check

After preparing PCRecomp, run `python3.11 oss/port/hle/build.py` from the repository root to cross-compile the runtime subset for Android API 28. The output under `out/isoport-hle/` includes objects, provided and required symbols and validation reports.

The runtime implements guest memory, handle tables, file operations, kernel services, messages, input and other Windows APIs in portable host code. Graphics and input need game-specific adapters. [extra.py](extra.py) handles additional modules for the standalone static checks. The phone build uses [mobile/host](../../../mobile/host/README.md) and [mobile/imports](../../../mobile/imports/README.md).

A static link check cannot assess actual file paths, controller behavior, audio or frame delivery. See [runtime internals](../../../mobile/WIN32_RUNTIME.md) for the Android integration.
