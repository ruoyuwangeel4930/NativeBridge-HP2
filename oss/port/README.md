# Static translation pipeline

This directory extends a pinned [PCRecomp](../../THIRD_PARTY.md) source tree. The normal build starts with [mobile/build.sh](../../mobile/build.sh). No translated game functions are tracked.

| Stage | Responsibility |
| --- | --- |
| PCRecomp disassembler | Discover x86 functions, branch targets and aliases in the local PE32 image |
| [lift.py](lift.py) and [lower.py](lower.py) | Generate C, handle additional instruction forms and stop explicitly at unsupported sites |
| [math](math/README.md) and [recip](recip/README.md) | Implement packed numeric operations |
| [extend.py](../../mobile/extend.py) | Recover extra indirect targets and merge the dispatch table |
| [guest.py](../../mobile/guest.py) | Compile ARM64 objects and key the object cache by source, flags and compiler |
| [link.sh](../../mobile/link.sh) | Join the runtime, wrappers and translated code, then inspect symbols |

The supported revision starts with 29,903 entries. Additional targets bring the table to 30,032 entries including aliases. A discovered target may still reach an unsupported instruction or an untested indirect call.

## Diagnostics

After the regular build, use `out/upstream/.venv/bin/python -B oss/port/selftest.py` for synthetic instruction tests. [Symbol validation](validation/README.md) and the [standalone Windows runtime build](hle/README.md) cover separate stages.

The optional `bash oss/port/build.sh "/path/to/local-i386-program.exe"` path performs static analysis and a link check only. It writes local analysis products under `out/`. Keep those files private. It cannot produce a playable package by itself.
