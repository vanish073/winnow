# edge/: the vehicle-side runtime (C++20)

Replays recorded dashcam footage at real speed through the same steps a car would run, on a
CPU-limited box, and logs what it could keep up with.

```
reader thread    packets at real speed ─ GOP assembler ─ Stage 0: decode this GOP?
                 (compressed sizes + speed only: microseconds, so recording never falls behind)
                        │  2-GOP queue; when full the oldest GOP is discarded (overrun)
analysis thread  decode (FFmpeg) ─ sample detect_fps frames ─ letterbox 640
                        │  each frame released one GOP after its capture time
detector thread  latest-frame mailbox ─ ONNX Runtime INT8 ─ boxes ─ tracker
```

- **Stage 0** decides per GOP, before decoding. A GOP is decoded when its inter-frame bytes are well
  above the rolling median (activity), during warm-up, or after `max_skip` skipped GOPs. A stopped
  vehicle (from `--speed-csv`) needs more activity and may skip longer. Skipping is per GOP because
  decoding can only restart at a keyframe (PLAN D5).
- **Release delay.** A GOP's frames are known only when the GOP is complete. Each sampled frame is
  handed to the detector at its capture time plus one GOP, so the detector sees a steady stream
  instead of a burst every second. End-to-end latency therefore includes about 1 s by design.
- **Recording never waits for analysis.** In a car, packets must reach the ring buffer (S8) however
  slow decoding is. The reader only assembles GOPs and runs Stage 0; decoding has its own thread. If
  analysis falls two GOPs behind, the oldest waiting GOP is skipped and counted as an overrun.
- **Latest-frame mailbox (PLAN D9).** One slot. If the detector is still busy when the next frame is
  due, the waiting frame is replaced and counted as dropped. Nothing queues, so latency can't grow.
  With `--speed 0` (as fast as possible) each stage waits for the next instead, so the run measures
  throughput and drops nothing.
- **Tracker** (`tracker.hpp`, written by hand: `kalman.hpp`, `hungarian.hpp`). Per track a Kalman
  filter on `[cx, cy, s=√(wh), r=w/h, vx, vy, vs]` with real time steps, so frames skipped by
  Stage 0 count as time, not as misses; `s / vs` is the time-to-contact used by the S7 risk rules.
  Association by IoU (with a centre-distance fallback for fast lateral motion, not for people),
  solved with the Hungarian algorithm, only within class families (people, four-wheelers,
  two-wheelers, animals), after NMS within each family. SORT-style lifecycle; a track's class is a
  score-weighted vote. Settings were tuned on KITTI tune sequences only: `results/README.md`.
  It takes about 0.01–0.04 ms per frame.
- **No telemetry.** ONNX Runtime's Linux builds ship Microsoft telemetry, on by default. The
  detector turns it off before ORT starts (`ORT_DISABLE_TELEMETRY=1` and `DisableTelemetryEvents()`).
  A ctest checks that no telemetry store appears (docs/BUGS.md #27).

## Model

`models/winnow_yolo11n_int8.onnx`: YOLO11n fine-tuned on IDD, static INT8, 3.3 MB, IDD val mAP50
0.491. **Non-commercial** (IDD licence). See `models/MODEL_CARD.md`.

## Build and test

Needs CMake ≥ 3.25, a C++20 compiler, pkg-config and FFmpeg development libraries
(`libavformat-dev libavcodec-dev libavutil-dev libswscale-dev`; the tests also need the `ffmpeg`
command). CMake downloads ONNX Runtime 1.32.0 (Microsoft's NuGet package, checked by SHA-256) and
GoogleTest.

```
cmake -S edge -B edge/build -DCMAKE_BUILD_TYPE=Debug -DWINNOW_SANITIZE=ON
cmake --build edge/build -j
ctest --test-dir edge/build --output-on-failure
```

## Run

```
docker build -t winnow-edge edge
docker run --rm --network none --cpus=1 --memory=1g -v /path/to/videos:/data:ro winnow-edge \
  replay --video /data/drive.mp4 --model /models/winnow_yolo11n_int8.onnx --detect-fps 5 --log /data/run.jsonl
```

Options are listed at the top of `apps/winnow_edge.cpp`. The log has one JSON object per line: a
first `video` line (size, fps, class names), `gop` (Stage-0 decision), `det` (boxes for one detected
frame in source pixels, logged exactly, plus the tracks after it) and a final `summary`.
`--tracks-out tracks.csv` also writes the tracks as CSV. Exit code 3 means replay fell more than
1 s behind real time.

`winnow_edge track --log run.jsonl --tracks-out tracks.csv [tracker options]` re-runs only the
tracker on a log's detections. With the same options it reproduces the replay's tracks exactly
(a ctest checks this), so tracker settings can be tuned without re-running the detector.
