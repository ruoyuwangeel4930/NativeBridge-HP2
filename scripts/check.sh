#!/bin/bash
# No device, game data, SDK, installed dependencies or network needed.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
export PYTHONDONTWRITEBYTECODE=1

for source in mobile/phone/test.c mobile/phone/frame_test.c mobile/fixa/test.c \
    mobile/renderdiag/vehicle_test.c oss/port/math/test_nb3d.c oss/port/recip/test.c; do
    echo "Testing $source"
    clang -std=gnu11 -O2 -Ihp2 -ffp-contract=off -fno-fast-math "$source" -lm -o "$work/test"
    "$work/test"
done
python3.11 -B mobile/phone/check_report.py
python3.11 -I -B scripts/test_cli.py
echo "All offline checks passed."
