#!/bin/bash
# Collect only the game's numerical frame timings. No system changes or screenshots.
set -euo pipefail
: "${ANDROID_SERIAL:?Select the test phone using ANDROID_SERIAL}"
base=${1:?Supply output prefix}
seconds=${2:-20}
[[ "$seconds" =~ ^[0-9]+$ ]] && ((seconds>0 && seconds<=50)) || exit 2
game=dev.nativebridge.nfshp2
case "${NB_DETAIL:-0}" in
  1) query=nb-frames-detail ;;
  2) query=nb-frames-render ;;
  *) query=nb-frames ;;
esac
front() {
  adb shell dumpsys window | grep -E 'mCurrentFocus=.*dev\.nativebridge\.nfshp2/' >/dev/null
}
capture() {
  front || { echo "Game no longer in foreground" >&2; exit 3; }
  adb shell dumpsys activity "$game/dev.nativebridge.racer.MainActivity" "$query" | sed -n 's/^.*NB_FRAME //p' > "$1"
  if [[ $(wc -l < "$1") -lt 2 ]]; then echo "Enable the in-game FPS display first" >&2; exit 4; fi
}
layer=$(adb shell dumpsys SurfaceFlinger --list | sed -nE 's/^(RequestedLayerState\{)?([^{}]*SurfaceView\[dev\.nativebridge\.nfshp2\/[^{}]*\]\(BLAST\)#[0-9]+).*/\2/p' | head -1)
[[ "$layer" =~ ^[0-9a-fA-F]+\ SurfaceView\[dev\.nativebridge\.nfshp2/dev\.nativebridge\.racer\.MainActivity\]\(BLAST\)#[0-9]+$ ]] || { echo 'Game SurfaceView not found' >&2; exit 5; }
capture "${base}pre.csv"
# The Android 16 test phone retains 192 stamps, with a pending last frame.
# Sample once per two seconds at 60 Hz so adjacent histories overlap.
adb shell "for a in \$(seq 1 $(((seconds+1)/2))); do dumpsys SurfaceFlinger --latency '$layer'; sleep 2; done; dumpsys SurfaceFlinger --latency '$layer'" > "${base}.lat"
capture "${base}.csv"
python3.11 "$(dirname "$0")/frame_report.py" "${base}.csv" --after "${base}pre.csv" --surface "${base}.lat" --seconds
