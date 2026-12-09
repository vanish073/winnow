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

- **Stage 0** (off by default since S7; `--stage0` turns it on) decides per GOP, before decoding. A GOP is decoded when its inter-frame bytes are well
  above the rolling median (activity), during warm-up, or after `max_skip` skipped GOPs. A stopped
  vehicle (from `--speed-csv`) needs more activity and may skip longer. Skipping is per GOP because
  decoding can only restart at a keyframe (PLAN D5). On the Nexar tune split, skipping GOPs broke
  the tracks the risk rules depend on and cost recall, so it is now opt-in. Every GOP line still logs
  what Stage 0 would have decided (`"stage0"`), so one full-decode log can be replayed either way.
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
- **Risk rules** (`risk.hpp`, S7). Per confirmed track and per rule, a danger value in [0, 1] each
  frame, and a hysteresis state machine (enter after 2 frames above 0.2, leave after 3 below 0.1)
  that turns it into events: `closing_fast` (time-to-contact s / vs of an object in the ego corridor),
  `cut_in`, `pedestrian_in_path`, `animal_on_road`, `wrong_side` (needs ego speed and the camera's
  field of view) and `two_wheeler_weave`. Without lane detection, the ego corridor is a trapezoid
  from the image bottom to a horizon line. The frame's risk is the highest score among active events;
  Winnow uploads when it crosses the score threshold. The defaults were tuned on the Nexar tune split
  (`eval/results/NOTES.md`): only `closing_fast`, scaled by proximity, raises the risk; the other rules
  run and log their events with weight 0, because no labelled data exists for them yet.
- **Clips** (`clip.hpp`, S8, with `--clips DIR`). The reader keeps the last GOPs of compressed
  packets in a ring buffer (32 MiB by default, about 64 s at 4 Mbit/s). When the frame risk rises past
  the threshold (at least 5 s after the last trigger), a clip of [t - 15 s, t + 5 s] is cut once its
  end is recorded, snapped outward to keyframes and written by stream copy (no re-encode, so cutting
  costs almost nothing). Requests that overlap an open clip merge into it; one that overlaps a clip
  already cut starts a new clip at the next GOP, logged as `continues` (its lead-up is in the other).
  If the ring no longer holds the lead-up, the clip logs `missing_lead_up_s`.
- **Blur before upload** (`privacy.hpp`). A low-priority worker (nice 19) decodes each cut clip,
  pixelates faces (YuNet) and plates (a YOLOv9-t plate model on two square tiles), plus bands on
  two-wheelers and auto-rickshaws from the vehicle detector, and re-encodes it with libx264. Only the
  blurred file is kept unless `--keep-raw`. Detection runs at 5 per second; each detection covers the
  frames up to the next one, and boxes moving between detections are bridged. Settings and the visual
  check on IDD drives: `results/blur_spot_check.md`; models: `models/README.md`.
- **Uploads** (`scheduler.hpp`, `uploader.hpp`, S9; protocol and rules in `docs/UPLOAD.md`). Clips wait
  in a SQLite queue (`upload-add`). The scheduler admits a clip when its value per MiB clears an
  online-knapsack threshold that rises as the day's byte budget fills and falls when spending is
  behind schedule; severe clips (driver button or peak risk >= 0.8) skip it, may use a 10% reserve and
  go first. The client sends admitted clips in 256 KiB chunks with the resumable protocol (upload id =
  the clip's SHA-256), asks the server for its offset after any failure, and books every request's
  worst-case bytes in the ledger before sending it, so the daily budget holds across crashes.
  `upload-sim` runs the same scheduler against network traces for many simulated days.
- **Queueing from the replay and the server's config** (S10, S11; `docs/INGEST.md`,
  `docs/VERIFIER.md`). `replay --upload-db` queues each finished blurred clip with its value (peak
  risk) and meta (window, triggers, button, risk events and tracks in it). The clip threshold comes from
  the newest edge config in that queue, which the uploader (or `config-sync`) fetches from the server;
  each clip's meta names the config version it was cut under.
- **No telemetry.** ONNX Runtime's Linux builds ship Microsoft telemetry, on by default. The
  detector turns it off before ORT starts (`ORT_DISABLE_TELEMETRY=1` and `DisableTelemetryEvents()`).
  A ctest checks that no telemetry store appears (docs/BUGS.md #27).

## Models

`models/winnow_yolo11n_int8.onnx`: YOLO11n fine-tuned on IDD, static INT8, 3.3 MB, IDD val mAP50
0.491. **Non-commercial** (IDD licence). See `models/MODEL_CARD.md`. The face and plate models used
for blurring, their sources and licences: `models/README.md`. The plate model is downloaded at
configure time (pinned SHA-256) and is not stored in the repository.

## Build and test

Needs CMake ≥ 3.25, a C++20 compiler, pkg-config and FFmpeg development libraries
(`libavformat-dev libavcodec-dev libavutil-dev libswscale-dev`), libcurl and SQLite
(`libcurl4-openssl-dev libsqlite3-dev`); the tests also need the `ffmpeg` command. CMake downloads ONNX Runtime 1.32.0 (Microsoft's NuGet package, checked by SHA-256) and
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

With clips and blurring (the image holds all three models in `/models`):

```
docker run --rm --network none --cpus=1 --memory=1g -v /path/to/videos:/in:ro -v /path/to/out:/data \
  winnow-edge replay --video /in/drive.mp4 --model /models/winnow_yolo11n_int8.onnx --detect-fps 5 \
  --log /data/run.jsonl --clips /data/clips \
  --face-model /models/face_detection_yunet_2023mar_dynamic.onnx \
  --plate-model /models/yolo-v9-t-640-license-plates-end2end.onnx
```

The output folder must be writable by the image's user (uid 10001). `winnow_edge blur --in clip.mp4
--out blurred.mp4 --face-model F --plate-model P [--vehicle-model V]` blurs one file on its own.

Options are listed at the top of `apps/winnow_edge.cpp`. The log has one JSON object per line: a
first `video` line (size, fps, class names), `gop` (Stage-0 decision), `det` (boxes for one detected
frame in source pixels, logged exactly, the tracks after it and the frame's `risk`), `event` (one
per finished risk event: type, track, class, start, end, peak time and score), with `--clips` also
`trigger`, `clip` (window, GOP span, lead-up, file) and `blur` (counts and timings per clip), and a
final `summary`.
`--tracks-out tracks.csv` also writes the tracks as CSV. Exit code 3 means replay fell more than
1 s behind real time.

Uploading (the server is `ingest/`; `ingest/cmd/tracereplay` can sit in between to replay a trace):

```
winnow_edge upload-add --db queue.sqlite --file clip_0000.mp4 --value 0.62
winnow_edge upload --db queue.sqlite --server http://127.0.0.1:8080 --budget-mib 200
```

`upload` exits 0 when the queue is empty and 4 when the day's budget is spent (`--wait` keeps it
running). It writes one JSON line per decision and request. It first fetches the latest edge config
into the queue; `winnow_edge config-sync --db queue.sqlite --server URL` does only that.

From a replay straight into the queue (the threshold then comes from the queue's newest config unless
`--clip-threshold` is given):

```
winnow_edge replay --video drive.mp4 --model ... --clips clips/ --face-model ... --plate-model ... \
  --upload-db queue.sqlite --vehicle-id car-7 [--button-at 120]
```

`winnow_edge track --log run.jsonl --tracks-out tracks.csv [tracker options]` re-runs only the
tracker on a log's detections. With the same options it reproduces the replay's tracks exactly
(a ctest checks this), so tracker settings can be tuned without re-running the detector.

`winnow_edge risk --logs list.txt --out risk.jsonl [--stage0] [tracker and --risk-* options]` re-runs
the tracker and the risk rules on many logs in one process and writes, per log, the risk at every
frame and the events. `--stage0` keeps only the frames a Stage-0 run would have seen (exact, from the
logged shadow decisions). This is how the rules were tuned (`eval/winnow_eval/tune_risk.py`).
