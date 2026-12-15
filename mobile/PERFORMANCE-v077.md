# 0.7.7 event loop and thread waits

[Current measurements](PERFORMANCE-v078.md) · [Capture procedure](phone/README.md)

On the test phone, the SDL polling sentinel could wake the same event loop that queued it. Idle Win32 workers also retried infinite event waits every 200 µs and repeatedly competed for the guest lock. Version 0.7.7 disables the sentinel on Android and changes the infinite wait path. Real input and event wakeups remain enabled.

## Baseline on 0.7.6

The second row excludes the two explicit data exports and one second after each. It overlaps the first row. The choice of exclusion window cannot establish that export caused the stalls.

| Sample | Seconds | Display intervals | Over 25 ms | Estimated missed refreshes | Longest |
| --- | ---: | ---: | ---: | ---: | ---: |
| First drive | 399.45 | 23,967 | 51 | 53 | 66.51 ms |
| Same drive, exports excluded | 397.19 | 23,840 | 42 | 44 | 66.51 ms |
| Second drive | 90.51 | 5,438 | 4 | 4 | 33.27 ms |

## Results and limits

In one paired 700-frame Mac test, infinite-wait polls fell from 340.45 to zero per frame, mean thread CPU time from 1.387 to 1.250 ms and active time p99 from 2.154 to 1.785 ms. Separate runs did not consistently improve. The host uses a synthetic graphics device.

The first marked 25.75 seconds on the phone delivered 1,548 intervals without a missed refresh. A longer 256.63-second window averaged 58.17 FPS with a worst rolling second of 38 frames. A 4.03-second portion averaged 42.73 FPS. The measurements do not establish a thermal cause. The next change focused on rendering work.
