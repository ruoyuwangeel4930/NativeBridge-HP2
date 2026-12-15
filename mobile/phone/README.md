# Android input, pacing and diagnostics

[Player controls](../README.md) · [0.7.8 results](../PERFORMANCE-v078.md)

The SDL thread owns the window, Android events and gamepad updates. A worker prepares the data cache and enters the compiled guest. The launch panel is dismissed on a successful primary Present. The viewport is shared by display scaling and inverse touch mapping.

The event loop disables SDL 3.4.10's polling sentinel on this platform to avoid self-induced wakeups. It waits up to 8 ms and drains queued events in bounded batches. Recheck this behavior before changing SDL versions.

## Reproduce a frame-time issue

Use a test device with ADB authorized. Open the game, tap the **upper-right corner** to enable the meter and keep the app in the foreground. Record the course, mirror setting, traffic, graphics settings and the moment of the hitch. For a 20-second sample, run from the repository root.

```bash
export ANDROID_SERIAL="your-test-device"
mkdir -p out/captures
NB_DETAIL=2 bash mobile/phone/capture_frames.sh out/captures/run 20
```

The script queries the foreground app and the SurfaceView layer. It writes `runpre.csv`, `run.csv` and `run.lat`. Layer naming depends on Android and the vendor. If no layer matches, inspect the local SurfaceFlinger output before changing the selector. Keep raw device logs private.

Use the interior of a run to avoid capture overhead at the boundaries. The following example selects seconds 4 through 18.

```bash
python3.11 -B mobile/phone/frame_report.py out/captures/run.csv \
  --after out/captures/runpre.csv --surface out/captures/run.lat --range 4 18
```

The meter keeps the latest 4,096 frames in memory. Switching off the meter or leaving the foreground clears the history. For long tests, save display samples throughout the run and request the detailed game history after driving. A query can perturb frame timing.

## Interpret the data

| NB_DETAIL | Query | Fields |
| --- | --- | --- |
| 0 | `nb-frames` | 14 fields with frame ID, elapsed time, Present, lock reacquisition, waits, CPU, draws, first draw, I/O, pacing, worker I/O and end time |
| 1 | `nb-frames-detail` | 23 fields, adding input phase, yield times and count, context switches, CPU before the first draw and CPU/wall time before Present |
| 2 | `nb-frames-render` | 31 fields, adding vertex locks, successful discard requests, fallbacks, total and maximum lock times, bytes and logical CPU IDs at first draw and before Present |

- `phase` is 1 for driving, 0 for menus and other states, and 2 for binding capture. It does not encode traffic density.
- Times ending in `_us` are microseconds. Yield and lock intervals may overlap. Their sum can overstate the total wait. CPU IDs only sample two points in the frame.
- The app measures intervals between completed Presents. SurfaceFlinger timestamps describe actual screen delivery. Deduplicate overlapping samples and split gaps before computing rolling windows.
- Successful DISCARD requests count API calls. They do not prove that the driver allocated new storage.

## Exit audio

The `nb-status` diagnostic reports playback and buffer counters without recording audio. Sample it before and during a normal game exit, while the process is alive.

```bash
mkdir -p out/captures
adb shell dumpsys activity dev.nativebridge.nfshp2/dev.nativebridge.racer.MainActivity nb-status \
  | grep NB_STATUS >> out/captures/exit.audio
python3.11 -B mobile/phone/exit_report.py out/captures/exit.audio
```

Repeated nonzero output after music writes stop warrants inspection. Verify the audible result on hardware.

## Local checks

After a full build, run `bash mobile/phone/check_meter.sh` and `bash mobile/phone/check_pad.sh` with the NDK and host SDL3 available. Run `python3.11 -B mobile/phone/check_report.py` with only the Python standard library.
