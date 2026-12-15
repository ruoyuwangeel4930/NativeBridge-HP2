# 0.7.8 rendering and frame delivery

[How to capture](phone/README.md) · [Previous version](PERFORMANCE-v077.md)

**The measured drives averaged 59.96 FPS. Some refreshes still had no new frame.** These numbers describe a local test build on one RedMagic 10 Pro at 2394 × 1083 with Car Detail, Special Effects and World Detail at maximum. Other phones, drivers and scenes may differ.

| Driving sample | Duration | Mean delivered FPS | Estimated missed refreshes |
| --- | ---: | ---: | ---: |
| 1 | 389.68 s | 60.04 | 9 |
| 2 | 64.34 s | 59.81 | 16 |
| 3 | 17.35 s | 58.91 | 20 |
| Combined | 471.37 s | 59.96 | 45 |

The sample contained 28,265 actual display intervals. Of those, 41 exceeded 25 ms. The longest was 66.62 ms and the worst rolling second delivered 52 frames. A separate transition reached 83.25 ms. Each estimated miss uses the nearest 60 Hz period count minus one, bounded below by zero. A longer interval can account for multiple missed refreshes.

## What changed

- A complete overwrite of an eligible dynamic vertex buffer can request DISCARD. The fallback keeps the previous mapping on failure.
- DXVK compares float shader constants before marking a register range dirty. Repeated writes with identical bits avoid redundant uploads.
- Frame pacing, graphics settings and queue depth were unchanged.

In the synthetic host run, 21,000 poisoned discard buffers matched all 215,348,000 expected bytes. Register comparisons matched on 176,053 simulated draws. Dirty marks fell from 141,754 to 16,599. These checks isolate data correctness. They cannot establish a mobile speedup.

## Remaining work

The matched on-device subset covered 8,845 frames and 440,498 vertex locks. There were 1,132 successful DISCARD requests (about 0.26%) and zero recorded fallbacks. The optimization applied much less frequently than in the synthetic drive.

| Mean per frame | 8,808 regular frames | 37 slow frames |
| --- | ---: | ---: |
| Draw calls | 570 | 773 |
| Vertex lock time | 1.67 ms | 5.40 ms |
| Guest lock yield time | 0.86 ms | 6.01 ms |

The timing categories can overlap. Their correlation with slower frames does not identify a single cause. Repeat traffic, cornering, pursuit and collision scenarios on the same course, record mirror settings and separate transitions. Inspect real-time reflections, tire contact and exhaust directly on the display. Compare like-for-like samples before crediting the changes with a performance gain.
