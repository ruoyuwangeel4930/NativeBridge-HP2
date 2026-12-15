# Working on NativeBridge HP2

Use English for documentation, comments, diagnostic messages and commit descriptions. Keep changes independently testable and explain the behavior you observed.

## Before submitting changes

1. Run `bash scripts/check.sh` with Python 3.11 and Clang. It uses synthetic fixtures only.
2. For runtime changes, run the [full build](docs/BUILD.md) with a local installation. The build checks ARM64 linking, file extraction, controls, JNI and signatures.
3. Run the relevant checks below. Some host tests also require `brew install sdl3`.
4. Stage specific source files and run `python3.11 -B scripts/audit_index.py` and `git diff --cached --check`. Read the staged diff before committing.

| Change | Additional checks from the repository root |
| --- | --- |
| Imports and runtime | [IAT audit](mobile/check/README.md), `bash mobile/imports/check.sh`, `bash mobile/wait/check.sh` |
| Controls and frame capture | `bash mobile/phone/check_pad.sh`, `bash mobile/phone/check_meter.sh` |
| Audio | `bash mobile/mixdiag/check.sh` |
| Projection and UI | `python3.11 -B mobile/wide/check.py` |
| D3D8 and DXVK | `bash mobile/renderdiag/check.sh`, `bash mobile/renderdiag/check_stream.sh`, `python3.11 -B mobile/renderdiag/check_constants.py` |
| Translation | `out/upstream/.venv/bin/python -B oss/port/selftest.py` |

## Report a bug

Include the source revision, Android version, GPU and driver version, resolution, graphics settings, controller type, scene and steps. For performance issues, give the test duration, slowest interval and [frame measurements](mobile/phone/README.md). Distinguish actual display timestamps from the in-game counter. Check display-only artifacts directly on hardware.

Keep personal details, raw device dumps, serial numbers, profile names, paths, credentials and signing files private. Share small sanitized summaries. Use synthetic fixtures for tests. Never attach the game, an APK, extracted files, audio, translated game functions or compiled symbols.

## Before publishing a release

- Audit the complete Git history, tags, release attachments and any build artifacts. The index checker only inspects the currently staged snapshot.
- Include the [MIT license](LICENSE) with project-owned code. Review [third-party notices](THIRD_PARTY.md), attribution and source rights.
- Build from a clean checkout and verify the documented command. Keep all APKs and game-derived outputs local.
