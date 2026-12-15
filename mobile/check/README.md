# Audit static Windows imports

This optional host check requires a completed Android build and a host SDL3 installation discoverable by pkg-config. Run from the repository root.

```bash
bash mobile/check/build.sh
NB_DISC_DIR="/path/to/NFSHP2" out/upstream/.venv/bin/python -B mobile/check/check.py
```

The test validates the selected PE32 image, parses import ranges and compares the slots with pefile. It compares a baseline resolver with the one that includes [additional imports](../imports/README.md). Baseline misses are expected. The extended resolver must bind all 291 static slots on the supported revision.

The report at `out/mobile/check/iat.json` describes static mappings only. The check runs no game functions and cannot prove API compatibility or cover dynamic lookups.
