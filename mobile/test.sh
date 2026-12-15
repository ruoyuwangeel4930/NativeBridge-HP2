#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
d="$PWD/out/mobile/mac"
data="$PWD/out/mobile/data/game"
test "$(shasum -a 256 "$data/NFSHP2.exe" | cut -d' ' -f1)" = "2cc7ccc3d68e375a40c02439a062ceb54b614926d3f1dfbc86d6fd6770c9cc47"
test -z "$(find "$data" -type l -print -quit)"
run=$(mktemp -d "$d/test.XXXXXX")
mkdir -p "$run/save" "$run/input"
echo "$run"
# Keep soundtrack files out of host tests. Only a placeholder is used in the scratch tree.
rsync -a --exclude='*.[aA][sS][fF]' "$data/" "$run/input/"
: > "$run/input/audio/music/Track0.asf"
status=0
cd "$run"
env -i PATH=/usr/bin:/bin HOME="$run" TMPDIR="$run"  HLE_REGTRACE=1 ${NB_SCRIPT:+NB_SCRIPT=1} SDL_AUDIO_DRIVER=dummy SDL_VIDEO_DRIVER=dummy \
 ${NB_TRACE:+NB_TRACE=1} ${HLE_FILETRACE:+HLE_FILETRACE=1} "$d/host" "$run/input" "$run/save" "${1:-10}" > "$run/trace.log" 2>&1 || status=$?
tail -35 "$run/trace.log"
exit "$status"
