# Bug log

Every bug, wrong assumption or environment problem met during the shifts, in the order found.
Rule: each entry names its fix, and code bugs get a regression test where one is possible.

| # | Shift | Area | Summary | Severity | Status |
|---|---|---|---|---|---|
| 1 | S1 | env | Angular CLI 22 refuses Node 24.13.1 | blocker | fixed |
| 2 | S1 | env | First push failed: SSH remote, no SSH key | blocker | fixed |
| 3 | S1 | test | Bitrate test asserted the wrong property | test bug | fixed |
| 4 | S1 | env | `ng new` writes AI-tool config files by default | policy risk | avoided |
| 5 | S1 | infra | Official PostGIS image is amd64-only | deploy blocker | fixed |
| 6 | S1 | infra | MinIO community edition archived | deploy blocker | fixed |
| 7 | S1 | docs | DoTA licence stated without being checked | doc bug | fixed |
| 8 | S2 | docs | Nexar licence summarised from a search snippet, wrongly | doc bug | fixed |
| 9 | S2 | eval | Nexar events mapped to `near_miss` | data bug | fixed |
| 10 | S2 | eval | Curve runner reported NaN instead of refusing | code bug | fixed |
| 11 | S2 | perf | Reference encoding 0.5x real time | performance | fixed (spec 1.1) |
| 12 | S2 | perf | Preparation thrashed: swap and slow cross-drive I/O | performance | fixed |
| 13 | S2 | eval | Segment count off by one at a second boundary | code bug | fixed |
| 14 | S2 | env | Kaggle CLI 2.2.5 crashes; `kaggle.json` no longer read | blocker for S3 | workaround |
| 15 | S2 | ops | A process-kill pattern matched its own shell | ops slip | noted |
| 16 | S3 | env | Kaggle runs ignored the GPU and internet settings | blocker for S3 | fixed |
| 17 | S3 | ops | Hidden-input prompt can't work in `!` commands | ops slip | fixed |
| 18 | S2 | eval | Chart labels drawn on top of data | chart bug | fixed |
| 19 | S3 | ops | Kaggle API rate limit from fetching a 40k-file output | ops slip | fixed |
| 20 | S4 | ml | ONNX export failed: weights on a read-only mount | code bug | fixed |
| 21 | S4 | ml | Naive INT8 quantization scored mAP 0.000 | design bug | fixed |
| 22 | S4 | ml | Latency bench: duplicated lines, then run-to-run noise of 35%+ | measurement bug | fixed (protocol) |
| 23 | S3/S4 | docs | Results text: a mis-ranked gain and an unmeasured file size | doc bug | fixed |
| 24 | S4 | ml | Percentile calibration out of memory; ORT's chunk option drops data | code bug + upstream bug | fixed |
| 25 | S4 | ml | INT8 accuracy depends on the CPU (saturation without VNNI) | correctness bug | fixed |
| 26 | S4 | ml | Bench busy flag counted its own load; laptop timings drift between sessions | measurement bug | fixed (flag), documented (drift) |

---

### 1. Angular CLI 22 refuses Node 24.13.1
- **Symptom:** `ng new` exits with "requires a minimum Node.js version of v22.22.3 or v24.15.0".
- **Cause:** installed Node was older than Angular 22's floor. After `nvm install`, the shell PATH still picked the old version.
- **Fix:** `nvm install 24 && nvm use 24` (24.23.0). `web/.nvmrc` pins 24 for CI.
- **Lesson:** check toolchain floors before scaffolding; source nvm *and* `nvm use` in scripts.

### 2. First push failed: SSH remote, no SSH key
- **Symptom:** `gh repo create --push` created the repo but the push failed with "correct access rights".
- **Cause:** git protocol defaulted to SSH, and this machine has no SSH key registered on GitHub.
- **Fix:** remote set to HTTPS and `gh auth setup-git` (uses the existing CLI login).

### 3. Bitrate test asserted the wrong property
- **Symptom:** the 3 s, 1440p60 test clip re-encoded at 4.49 Mbps, failing "average ≤ 4.4 Mbps".
- **Cause:** the encoder's VBV allows spending one buffer (8 Mbit) above the 4 Mbps line. Over 3 s that's large; over 40 s it's negligible. Average bitrate is the wrong check on short clips.
- **Fix:** the test asserts the VBV guarantee instead: total bits ≤ 4 Mbps × span + 8 Mbit (+ container allowance). `eval/tests/test_reencode.py`.
- **Lesson:** test the guarantee the encoder actually makes, not an approximation of it.

### 4. `ng new` writes AI-tool config files by default
- **Symptom:** the CLI offers `--ai-config` and would generate assistant config files in the repo.
- **Fix:** always pass `--ai-config=none`. `web/` was checked for stray files after generation.

### 5. Official PostGIS image is amd64-only
- **Symptom:** `docker manifest inspect postgis/postgis:18-3.7` lists only amd64; the free cloud VM is arm64.
- **Fix:** own image `infra/postgres/Dockerfile` on multi-arch `postgres:18` plus PGDG `postgresql-18-postgis-3`.
- **Lesson:** check image architectures before choosing a deploy target.

### 6. MinIO community edition archived
- **Symptom:** the brief's local S3 store no longer publishes free images and is in maintenance mode (2025).
- **Fix:** SeaweedFS 4.56 (Apache-2.0, multi-arch). Verified with a 12 MB multipart round trip.

### 7. DoTA licence stated without being checked
- **Symptom:** `docs/DATA_LICENCES.md` first said "research use, per the authors' repository" before anything was read.
- **Fix:** marked "not yet checked", then filled in from the authors' README in S2.
- **Lesson:** never write a licence term that hasn't been read at its source.

### 8. Nexar licence summarised from a search snippet, wrongly
- **Symptom:** docs said Nexar clips may not be redistributed, so the demo plan excluded them.
- **Cause:** the summary came from the dataset card's gating prompt, not the full LICENSE file.
- **Fix:** the full LICENSE (read in S2) allows non-profit redistribution with notice and attribution. Docs and plan corrected.
- **Lesson:** same as 7. Read the licence file itself.

### 9. Nexar events mapped to `near_miss`
- **Symptom:** a taxonomy row mapped Nexar's combined collision-or-near-miss label to `near_miss`.
- **Cause:** Nexar doesn't distinguish the two, so every collision would have been reported as a near-miss.
- **Fix:** row removed before any result existed. Per SPEC 6 these events count toward overall recall only.

### 10. Curve runner reported NaN instead of refusing
- **Symptom:** a smoke run on clips with no events printed `nan` recall and an empty chart without complaint.
- **Fix:** `run_curve` exits with "no events among the loaded videos: recall is undefined".
- **Lesson:** undefined metrics must fail loudly, not render.

### 11. Reference encoding 0.5x real time
- **Symptom:** 76 s to encode one 39 s clip at preset `medium`: about 32 h for all Nexar clips.
- **Fix:** spec 1.1, preset `superfast`. Total bytes change by 1% (rate control sets the size), encoding is 5x faster, and no method gains because all share the encoding. Logged in the SPEC changelog.

### 12. Preparation thrashed: swap and slow cross-drive I/O
- **Symptom:** load average 30, 1.8 GB swap used, about 1 clip per minute.
- **Cause:** 3 parallel x264 encoders (about 18 threads each) on a 3.9 GB WSL VM, all reading and writing through the Windows drive mount.
- **Fix:** encode and analyse in a local temp dir, copy only the finished file to D:, 2 workers.
- **Lesson:** on WSL, keep hot I/O on the Linux filesystem, and size worker counts to RAM, not core count.

### 13. Segment count off by one at a second boundary
- **Symptom:** clip `01289` failed preparation: "39 GOPs for 39.010s".
- **Cause:** the check expected `ceil(duration)` segments. The last frame started at 38.977 s and overhung 39.0 s, but no frame *starts* in second 39, so 39 segments was correct.
- **Fix:** expect `floor(last_frame_start) + 1` segments. Tests cover both sides of the boundary (1170 and 1171 frames at 30 fps). `eval/tests/test_prepare.py`.
- **Lesson:** define segment membership by frame start time, as the spec does, everywhere.

### 14. Kaggle CLI 2.2.5 crashes; `kaggle.json` no longer read
- **Symptom:** `kaggle` fails at import (`kaggle_api_extended` → `UploadFile`). After that, it ignores `~/.kaggle/kaggle.json`.
- **Cause:** the release is missing its `six` dependency, and newer versions authenticate differently.
- **Workaround:** run `uvx --with six kaggle ...`. Log in with `kaggle auth login`, or a token string saved to `~/.kaggle/access_token` (mode 600).

### 15. A process-kill pattern matched its own shell
- **Symptom:** `pkill -f "winnow_eval.prepare"` also killed the shell running it, so the cleanup after it never ran.
- **Fix:** cleanup rerun separately.
- **Lesson:** use `pgrep`/`pkill` patterns that can't match the invoking command line, or kill by PID.

### 16. Kaggle runs ignored the GPU and internet settings
- **Symptom:** a pushed check script reported no GPU (CPU-only torch) and blocked internet, with `enable_gpu` and `enable_internet` set to true.
- **Cause (part 1, confirmed):** CLI 2.x chooses hardware with `kaggle kernels push --accelerator NvidiaTeslaT4`; `enable_gpu` alone no longer does.
- **Cause (part 2, confirmed):** with the accelerator set, GPU and internet were still off until the phone was verified. Afterwards the same push got 2x Tesla T4, internet and CUDA torch.
- **Fix:** push with `--accelerator NvidiaTeslaT4`, verify the phone in Kaggle settings, rerun `ml/kaggle/env-check`.
- **Lesson:** verify the hardware a job actually got. The settings requested aren't proof.

### 17. Hidden-input prompt can't work in `!` commands
- **Symptom:** the suggested `! read -s L && printf ... > ~/.idd_detection_url` gave no response, so the pre-signed IDD link was pasted into the chat instead.
- **Cause:** `!` commands don't attach an interactive terminal, so `read -s` waits for input that never arrives.
- **Fix:** the link was saved to `~/.idd_detection_url` (mode 600), injected only into the scratch Kaggle build, and never committed. It expires 24 h after creation.
- **Lesson:** for secrets, have the user write the file from their own terminal or editor, not through `!`.

### 18. Chart labels drawn on top of data
- **Symptom:** in the first real curve, "Upload everything" sat on the frame-differencing points near 80–90%, and the "Frame differencing" label in the detail panel sat on its own step line.
- **Cause:** labels were placed at fixed offsets from a point, not where no data can be. A step line continues to the right of its last point.
- **Fix:** the upload-all label goes left of the diamond on the 100% row, which curves reach only at the diamond. Detail-panel labels go just outside the right edge, at each curve's value there, at least 0.04 recall apart. Re-rendered and inspected in both themes.
- **Lesson:** the colour validator doesn't check layout. Look at every rendered chart.

### 19. Kaggle API rate limit from fetching a 40k-file output
- **Symptom:** after the IDD conversion, `kaggle kernels output --file-pattern ...` returned only `data.yaml`. Every later output call was rate-limited for more than 24 minutes.
- **Cause:** the filter runs on the client side, so the CLI pages through the list of every output file (about 42k images and labels) to apply it. With 30 s status polling on top, that used up the API quota.
- **Fix:** read job results with `kaggle kernels logs <kernel>` (one request), and have jobs print their summaries to the log. Status is polled every 90 s. Large outputs are never downloaded; later jobs mount them with `kernel_sources`.
- **Lesson:** for a job with a large output, read its log, not its files.

### 20. ONNX export failed: weights on a read-only mount
- **Symptom:** the export job's pipeline test (run on the smoke-test weights) failed with `OSError: [Errno 30] Read-only file system: .../run/weights/last.onnx`.
- **Cause:** Ultralytics writes the exported file next to the weights, and Kaggle mounts other kernels' outputs read-only.
- **Fix:** copy `last.pt` to `/tmp/export` and export from there. Caught by running the full job on throwaway weights before the real ones existed.
- **Lesson:** dry-run each pipeline step on cheap stand-in inputs before its real inputs exist.

### 21. Naive INT8 quantization scored mAP 0.000
- **Symptom:** in the pipeline test, the fp32 ONNX scored mAP50 0.066 (1-epoch weights, 500 val images) and the INT8 model scored exactly 0.000 on every class.
- **Cause (confirmed):** the YOLO head joins box coordinates (0–640 px) and class scores (0–1) into one output tensor. One INT8 scale over that range (about 2.5 per step) rounds every score to 0.
- **Fix:** `head_exclusions()` keeps the head's decode step in float (DFL, Sigmoid, Concat, Mul) and still quantizes its convolution branches (cv2, cv3). Both variants are scored, and the naive one is reported as a finding. Confirmed on the same weights and 500 val images: fp32 0.066, naive INT8 0.000, head-excluded INT8 0.044. The 24 float nodes are exactly the decode ops, at a cost of +60 KB.
- **Lesson:** quantization output must be scored end to end, not judged by file size.

Related slowness in the same test: building ground truth took 23 min, because 10,225 image headers were read one at a time over Kaggle's input mount (about 0.13 s each, latency-bound). Sizes are now read with 32 threads, and the val split is copied to local disk in parallel before scoring.

### 22. Latency bench: duplicated lines, then run-to-run noise of 35%+
- **Symptom:** every result line was printed twice. After that was fixed, the same configuration measured 141 ms in one run and 192 ms in the next, with a 3.5 s p99, and fp32 was no faster on 2 CPUs than on 1.
- **Cause:** `tee /dev/stdout` duplicated the output. The noise came from a busy laptop (load average 3.4: editor, this session, Windows apps outside WSL) and from a hybrid CPU: the i5-1235U has 2 performance and 8 efficiency cores, and threads move between them.
- **Fix:** output goes to a file only. Containers are pinned (`--cpuset-cpus`). Rounds are interleaved (every configuration once per round), and results are reported as the median p50 with its min–max range. Load average is recorded before each run, and results taken above 1.5 are flagged "busy". WSL's virtual CPUs aren't fixed to physical cores, so pinning reduces migration but can't choose a P-core: the reported range shows what remains.
- **Lesson:** one timing run on a laptop isn't a measurement. Report spread and machine state with every latency number.

### 23. Results text: a mis-ranked gain and an unmeasured file size
- **Symptom:** `ml/results/README.md` listed the largest gains as truck, two_wheeler and bus, leaving out bicycle (1.95x, above two_wheeler's 1.89x). The quantization table gave the PyTorch model a size (5.4 MB) that was never measured.
- **Fix:** ranking corrected from the computed ratios. The size cell now reads "not measured".
- **Lesson:** every number in a results file must come from a command output in the same session. Typical values from memory don't belong there.

### 24. Percentile calibration out of memory; ORT's chunk option drops data
- **Symptom:** the calibration ablation was `Killed` during Percentile calibration. The first fix, ORT's `CalibMaxIntermediateOutputs=16`, didn't stop it, and it changed the MinMax result (gap 0.055 → 0.043).
- **Cause 1:** ORT's histogram calibrators (Percentile, Entropy) keep every intermediate activation of every calibration image before building histograms, and they ignore `CalibMaxIntermediateOutputs`.
- **Cause 2 (upstream, onnxruntime 1.32.0):** with that option, `MinMaxCalibrater.collect_data` clears each full chunk without computing its range. Only the last partial chunk is used: 500 mod 16 = 4 images. Reproduced: the option's output is byte-identical to calibrating on the last 2 of 8 images. The 0.043 MinMax figure is therefore invalid and is discarded.
- **Fix:** don't use the option. `_chunked_calibration` makes the calibrator's `collect_data` take 16 images per call. MinMax merges ranges across calls and histogram collectors merge histograms. Tests: chunked MinMax is byte-identical to unchunked, every method is fed in chunks of the expected sizes, and a last-chunk-only calibration differs (so the identity test can detect the bug).
- **Related:** onnxruntime was pinned three ways (tests 1.32.0, bench image 1.23, Kaggle unpinned). Now 1.32.0 everywhere.
- **Lesson:** an option that changes a result it shouldn't touch is a bug signal. Read the library source, and reproduce before blaming it.

### 25. INT8 accuracy depends on the CPU (saturation without VNNI)
- **Symptom:** the `ml` CI job failed once and passed on the next run with no code change. A tiny-model INT8 output was off by 0.127 relative (limit 0.05), against 0.005 on the laptop.
- **Cause (confirmed):** ORT's x86 U8S8 kernels multiply u8 activations by s8 weights into int16 intermediates. Without VNNI they saturate. Measured on Kaggle's Xeon @ 2.20 GHz (AVX2, no VNNI): U8S8 0.1273, S8S8 0.1273 (same path on x86), U8S8 + `reduce_range` 0.0147. The failing CI value is the same 0.1273. The passing runner was an AMD EPYC 9V74 with AVX512-VNNI, and the laptop has AVX-VNNI.
- **Impact:** the full-val INT8 scores (0.457, 0.470) and the calibration selection were computed on the no-VNNI Kaggle CPU, so they include saturation error. A deployed model would score differently on different edge CPUs.
- **Fix:** `reduce_range=True` (7-bit weights) is now the default, and a test checks both the default and its accuracy. That test runs on whatever CI runner is assigned, with or without VNNI, so it will catch a regression on either kind. The ablation is rerun with `reduce_range` and logs its CPU. The superseded rows are marked † in `ml/results/README.md`. Result: on the same no-VNNI CPU, deployed INT8 went from 0.470 to 0.491 mAP50 (fp32 0.506).
- **Lesson:** a test that fails intermittently may be telling the truth about some hardware. Record the CPU with every INT8 result.

### 26. Bench busy flag counted its own load; laptop timings drift between sessions
- **Symptom:** every run was flagged busy, even with nothing else running. The deployed INT8 looked 12% slower than the previous INT8 file (58.2 vs 51.9 ms), while fp32 was unchanged.
- **Cause 1:** the flag used the 1-minute load average, sampled right after the previous benchmark container exited, so it mostly measured the benchmark itself.
- **Cause 2:** an interleaved A/B in one session showed the three INT8 files overlapping (61–77 ms). There was no real slowdown; the laptop's absolute speed had moved between sessions (50–53 → 61–72 ms for the same file). WSL can't see Windows host load, power or thermal state.
- **Fix:** the flag now measures background CPU from `/proc/stat` over 2 s before each run. Results now report within-session speed-ups as the headline, and absolute times as a range. Absolute numbers to quote will come from the cloud VM (S10).
- **Lesson:** compare variants interleaved in one session. Don't compare across sessions on a laptop.

### 27. ONNX Runtime telemetry was on, queuing events with local paths
- **Symptom (S5):** the first edge container run printed ORT warnings: "No readable CA bundle was found; telemetry HTTPS uploads will be unavailable" and "Failed to persist telemetry device ID".
- **Cause:** ONNX Runtime 1.32.0's Linux builds (the NuGet C++ package and the Python wheel) include Microsoft's 1DS telemetry client, on by default. It keeps a device ID and an event queue in `~/.cache/Microsoft/DeveloperTools/.onnxruntime/`. This machine had a device ID from 2026-12-01 (the S3 Python ORT work) and 19 queued events from 2026-12-04, many containing local file paths with the username. The container only escaped because it had no CA bundle; the host has one. Events sent before 2026-12-04 would have left the queue, so whether earlier ones were uploaded can't be determined from here. Kaggle jobs had internet, so they may have sent events too.
- **Check:** under strace in a container with a CA bundle, a run without the opt-out created `onnxruntime.db`; with `ORT_DISABLE_TELEMETRY=1` it created nothing and opened no network socket. The Python wheel behaved the same in a fresh HOME: a store without the opt-out, none with it (checked once by hand, not as a test, because a test that switches telemetry on could itself upload).
- **Fix:** off everywhere ORT runs. The C++ detector sets `ORT_DISABLE_TELEMETRY=1` before creating the ORT environment and also calls `DisableTelemetryEvents()`. `winnow_ml/__init__.py` sets it before any onnxruntime import. The Kaggle bootstrap sets it before job code runs. Both Dockerfiles set it. The S5 gate runs with `--network none`. The local queue and device ID were deleted.
- **Tests:** ctest `NoOrtTelemetryStore` (runs `winnow_edge` with a fresh HOME; no ORT store may appear) and `ml/tests/test_telemetry.py` (same for Python inference after importing `winnow_ml`).
- **Lesson:** a dependency can phone home. For a privacy project, check what every runtime library writes to disk and to the network; the first warning was the only sign.

### 28. Concatenated drive had irregular GOPs; a probe script picked nothing
- **Symptom:** the first 10-minute drive (15 Nexar tune negatives joined with `-c copy`) had 296 of 563 keyframe gaps not equal to 1 s (0.002 s, 1.2 s, and three gaps of 33–84 s). The rebuild script then selected no clips at all.
- **Cause 1:** 3 of the sources weren't 30 fps with a 1/15360 time base (28.9, 29.6 and 28.7 fps). The concat demuxer with stream copy keeps the first file's time base, so their timestamps came out wrong.
- **Cause 2:** ffprobe prints `-show_entries` fields in its own order, not the order requested; the script unpacked `time_base,r_frame_rate` from CSV positions and compared the wrong values.
- **Fix:** read ffprobe as `key=value` and join only clips with exactly 30/1 fps and a 1/15360 time base (17 clips, 616.6 s). Check: 612 of 625 keyframe gaps are exactly 1.000 s and none is longer; the other 13 are shorter, at joins where a clip ended with a partial GOP.
- **Lesson:** never assume ffprobe field order. Check the GOP structure of anything joined with stream copy before using it.

### 29. Packaging catches before the first S5 commit
- `-Wmissing-field-initializers` (with `-Werror`) rejected the tests' designated initializers, which rely on default member values on purpose. Turned off for the test target only.
- `.gitignore` excludes `*.onnx` and `*.mp4`, so the deployed edge model and the synthetic test clip would have been left out of the commit and CI would have failed. Narrow exceptions added for `edge/models/*.onnx` and `edge/tests/data/*.mp4`.
- **Lesson:** check `git check-ignore` for every new binary file a test depends on.

### 30. Edge replay: decoding held up recording, and frames arrived in bursts
- **Symptom (S5 gate, first runs):** with `--cpus=1`, the 10-minute replay kept pace overall (616.6 s of wall time for 616.6 s of media) but failed the real-time check: the reader fell up to 1.14 s behind with Stage 0 and 2.03 s without. In a 60 s smoke run before that, 5.8% of frames were dropped although inference (64 ms) was well inside the 200 ms frame interval.
- **Cause 1:** the reader thread decoded each chosen GOP itself (p50 181 ms, up to 2.06 s, on one shared core), so packet reading, which stands in for recording, waited for analysis.
- **Cause 2:** frames due during a GOP decode were released only after it, as a burst, and the one-slot mailbox dropped all but the last.
- **Fix:** three threads. The reader only waits on the clock, assembles GOPs, runs Stage 0 (packet sizes only) and releases due frames. Decoding moved to an analysis thread behind a 2-GOP drop-oldest queue, with overruns counted. Result in the same setup: recording lag p99 3.7 ms, max 525 ms, gate passed, 0 overruns (`edge/results/README.md`). As-fast mode (`--speed 0`) now applies back-pressure at each stage, so it measures throughput with no drops.
- **Also fixed in review:** an exception in a worker thread would have called `std::terminate`. Workers now record the first error, keep draining their input so the producer can't block, and the error is rethrown after join. A scope guard joins the threads if the reader throws.
- **Tests:** `DropOldestQueue` and `put_wait` tests, the pipeline accounting tests (no drops when running as fast as possible; every frame counted at real time), and a ThreadSanitizer CI step over the mailbox, queue and pipeline tests.
- **Lesson:** a metric is only as good as the thing it times. "Reader lag" measured recording only once recording did nothing but record.

### 31. Tracker: a long-lost track could be revived
- **Symptom (S6, while writing the tracker):** a track whose last match was older than `max_coast_s` stayed in the list until after association, so a new object appearing where it had been could take over its ID.
- **Cause:** stale tracks were removed after matching, not before.
- **Fix:** tracks past `max_coast_s` since their last match are purged before association.
- **Test:** `Tracker.GapLongerThanMaxCoastEndsTheTrack`.
- **Lesson:** in a lifecycle, decide what is alive before deciding what matches.

### 32. A Kalman test expected the wrong time-to-contact
- **Symptom:** `ApproachTimeToContact` failed: the filter gave TTC 2.47 s for an approach with true TTC 2.0 s, and the test allowed ±0.3 s.
- **Cause:** the test was wrong, not the filter. A constant-velocity model of box scale lags an accelerating scale (a box grows faster and faster as it approaches), so the estimate is late by construction; how late depends on the process noise.
- **Fix:** rewritten as characterisation tests: an exact rate for constant scale growth (`ConstantScaleGrowthGivesTheExactRate`), and for an approach a bounded late estimate that gets closer with more process noise (`ApproachTimeToContactIsLateButBounded`). TTC smoothing vs none is measured in S7.
- **Lesson:** derive a test's expected value from the model, not from what the physics would ideally give.

### 33. Re-tracking from the log did not reproduce the replay's tracks
- **Symptom:** `winnow_edge track` on a replay log gave slightly different tracks from the replay itself.
- **Cause:** the log wrote detection coordinates rounded to 2 decimals, so the re-run tracker saw different inputs; the differences grew through the Kalman filter.
- **Fix:** detections are logged with 9 significant digits (exact for float). Check: byte-identical tracks CSV on KITTI 0004 (851 lines).
- **Test:** `Pipeline.RetrackingTheLogReproducesTheReplayTracksExactly`.
- **Lesson:** a log that feeds a re-run must be lossless.

### 34. Duplicate detections split cars into flickering tracks; the first diagnosis was incomplete
- **Symptom:** with the first defaults, KITTI 0004 Car had 46 ID switches (MOTA 0.648, IDF1 0.522).
- **Wrong claim:** I first said the cause was the same car arriving as both "car" and "truck" (the detector's NMS is per class). That happens, but it explained few of the switches.
- **Cause:** mostly two *same-class* boxes on one small car at IoU 0.6–0.7, just under the detector's per-class NMS threshold (0.7); each fed a track of its own and the IDs swapped between them.
- **Fix:** NMS within each class family at 0.5 before association, chosen by the tune grid search (0004: 9 switches, MOTA 0.854, IDF1 0.911).
- **Test:** `Tracker.SameVehicleDetectedAsCarAndTruckMakesOneTrack`, `Tracker.FamilyNmsKeepsDifferentFamiliesAndSeparateObjects`.
- **Lesson:** count the cases before naming a cause.

### 35. Small catches in S6
- An eval test's hypothesis box had the wrong height (IoU 0.4, not the intended match). Fixed in the test.
- py-motmetrics 1.4.0 uses `np.asfarray` (removed in NumPy 2) in its IoU helper and breaks with pandas 3. Our own IoU is used and pandas is pinned below 3.
- An ffprobe call used a space as the CSV separator, which ffprobe rejects; a `-Wdangling-else` error in a test; a scripted edit that matched nothing and stopped part-way (re-applied and rebuilt; all tests run after).

### 36. With perfect boxes, the tracker still broke fast lateral movers into new tracks
- **Symptom:** run on the KITTI *ground-truth* boxes of 0004 (`eval/winnow_eval/oracle.py`), the tracker still made 30 ID switches on cars, and pedestrians scored MOTA 0.234 with only 15 of 64 objects matched. Perfect detections should leave almost nothing for the tracker to get wrong.
- **Cause 1:** cars crossing the view moved 30–40 px per frame at 10 fps, about a box length. A new track starts with zero velocity, so its prediction stays where the box was and the next box overlaps it below the 0.3 IoU gate: a new track every frame (ids 10, 12, 14, ... one per frame for car 8).
- **Cause 2:** the reported box was the Kalman estimate, which lags a fast mover for its first frames, so even matched tracks fell under IoU 0.5 with the labelled box.
- **Fix:** a centre-distance fallback in association: a pair that doesn't overlap enough may still match if the centres are within `center_gate` × the predicted box's longer side and the sizes are similar. These matches always cost more than an IoU match. Off for the people family, where the nearest box in a crowd is often someone else (tune 0017: mean 0.744 off vs 0.733 on). Matched tracks report the detection's box; coasting tracks report the prediction. Perfect-box 0004 afterwards: cars 4 switches (MOTA 0.960, IDF1 0.975), pedestrians MOTA 0.906, IDF1 0.927.
- **Tests:** `Tracker.FastLateralMoverKeepsItsIdFromBirth`, `CentreFallbackDoesNotJoinDifferentSizesOrFarObjects`, `OverlapIsPreferredOverCentreFallback`, `ReportsDetectionBoxWhenMatchedAndFilteredBoxWhenCoasting`.
- **Lesson:** test the tracker on perfect detections first; that separates its errors from the detector's.

### 37. Family NMS merges people walking together (the risk recorded before testing)
- **Symptom:** on perfect boxes for 0016 (a crowd), NMS at 0.5 left 1,602 of 1,974 pedestrian objects matched; with it off, 1,948. The labels have 365 same-frame pedestrian pairs at IoU > 0.5.
- **Cause:** NMS can't tell two overlapping people from one person with two boxes.
- **Status:** a known cost, not fixed. The people family has its own threshold (`people_nms_iou`), but on the pedestrian tune sequence (0017) 0.5 still scored best with real detections, because duplicate detector boxes cost more there than merged neighbours. Recorded in `edge/results/README.md`.
- **Lesson:** a perfect-box run shows what a setting costs at best; the tune run shows what it buys with a real detector. Both are needed.

### 38. The first S6 gate run measured my own builds, not the edge box
- **Symptom:** the first S6 gate run (tracker on) failed: 94 of 1,061 frames dropped, 2 GOPs skipped for overrun, recording lag up to 1.13 s, inference p99 954 ms (S5 had 310 ms on the same box).
- **Cause:** while it ran I built the C++ code (`cmake --build -j4`) and ran test suites without pinning them away from the container's CPU. The container was limited to one CPU and shared it with those jobs. The tracker was not the cause: its median was 0.016 ms in that run.
- **Fix:** rerun with nothing else running: passed (lag p99 4.6 ms, 0.5% drops, 0 overruns). Both runs are reported in `edge/results/README.md`.
- **Lesson:** during a timing run, run nothing else on the machine; pinning only the measured job is not enough when other jobs are not pinned.

### 39. I looked at the test sequences a second time before a last tuning decision
- **What happened:** the official tracker test (settings frozen after tuning on 0004) ran once on 0011 and 0016. After improving the tracker and re-tuning on 0004 and 0017, I scored the new settings on the test sequences too, saw pedestrians drop on 0016, and then compared `people_center_gate` values. The comparison used only the tune sequences, but it was prompted by a test result.
- **Consequence:** the final tracker's numbers on 0011 and 0016 are not an unbiased test. The results README reports the frozen v1 run as the official test and labels the final tracker's test numbers as a second look.
- **Lesson:** after the one test run, any further look at the test data is a contamination to disclose. For S7 onwards, the next untouched KITTI sequences would be needed for a fresh tracker test.

### 40. A real-time ctest failed because I ran the suite next to the batch replay
- **Symptom:** `Pipeline.RealTimeReplayKeepsUpOnAShortClip` failed in the sanitizer build while five `winnow_edge replay` processes (the Nexar tune batch) and the test-clip download were running.
- **Cause:** the test checks wall time of a 4x real-time replay; under that load the sanitizer build couldn't keep up. Not a code fault: run alone, all 92 tests passed.
- **Fix:** rerun alone. No code change.
- **Lesson:** the same as #38: timing tests only mean something on an otherwise idle machine. Run the suite before or after batch jobs, not during.

### 41. Build output went into a commit
- **Symptom:** the first S7 commit contained `edge/build-dev/` and `edge/build-rel/` (CMake caches and object files). Caught before pushing; the commit was redone without them.
- **Cause:** `.gitignore` listed only `build/`; I created extra build directories (a release build for the batch replay, a separate one for risk tuning, so rebuilding never changes the binary the batch is using) and staged with `git add -A edge`.
- **Fix:** `.gitignore` now also ignores `build-*/`. Checked `git show --stat` before going on.
- **Lesson:** after creating any new output directory, check `git status --short` before `git add -A`.

### 42. I wrote a Kalman-vs-raw comparison that mixed two different settings
- **What happened:** the first draft of the S7 notes said the raw TTC scored AUC@10% 0.0691 "with everything else at round-1's best". 0.0691 was the raw TTC's best over the whole grid (at ttc_safe 6, all rules), not at the Kalman winner's settings.
- **Found by:** checking the claim against the grid file before committing.
- **Fix:** the notes now give matched pairs: at round 1's best settings 0.0745 (Kalman) vs 0.0578 (raw); at the frozen settings 0.121 vs 0.105; and the raw TTC's own best separately.
- **Lesson:** an ablation number must come from a pair that differs in one factor only; take both from the same row filter, never from two separate maxima.

### 43. The first blur settings missed a fast pedestrian between detections
- **Symptom:** on the IDD adjust set (d0_0), a pedestrian walking past close to the camera had his face half outside its pixelated box in a frame between two detections.
- **Cause:** detections run 5 times a second and each box was applied for ±0.2 s at its detected position. Close to the camera, a person crosses several of their own widths in 0.2 s.
- **Fix:** bridging: each box is paired with the nearest box of the same kind in the next detection, and frames in between also get the rectangle holding both (`bridge()` in `edge/src/privacy.cpp`). Test: `Privacy.AFastMoverIsCoveredBetweenDetections`.
- **Lesson:** for a moving camera, a detection at time t says little about where things are at t + 0.2 s; interpolate between detections, don't just hold.

### 44. The plate model missed plates it couldn't see after one resize of the whole frame
- **Symptom:** on d0_0 at t = 17 s, a parked car's plate (about 40 px wide at 1080p, characters partly legible) was not pixelated.
- **Cause:** the plate model ran on the whole 1920 x 1080 frame shrunk to 640 px, where that plate is 13 px wide.
- **Fix:** the plate model runs on two square 1080 px tiles (`plate_tiles()`); the plate keeps 24 px. Test: `Privacy.PlateTilesAreSquaresOfTheFrameHeight`. Detection time per segment rose from 21 s to 33 s.
- **Lesson:** check a detector's input scale against the smallest object that must be found, not just against the model's nominal input size.

### 45. The plate model doesn't see two-wheeler front plates
- **Symptom:** on d0_1500 at t = 13 s, an oncoming scooter's front plate was not pixelated; no plate box above score 0.02 anywhere near it.
- **Cause:** the plate model (trained mostly on car plates) doesn't find the small, sloped plates on scooter aprons.
- **Fix:** the two-wheeler fallback: the edge's own vehicle detector runs on the frame, and a two-wheeler at least 80 px tall with no plate detected inside gets its plate band pixelated (`two_wheeler_bands()`). Test: `Privacy.TwoWheelersWithoutADetectedPlateGetTheirPlateBandBlurred`. It over-blurs close two-wheelers.
- **Lesson:** a plate model trained elsewhere must be checked on the vehicles that dominate the target roads.

### 46. The planned blur spot check on Nexar could not test plates
- **What happened:** S8's spot check was first planned on the Nexar tune drive. The first look showed Nexar's released clips already have their plates replaced by flat grey patches.
- **Fix:** the spot check moved to IDD Multimodal (Hyderabad), with drive d0 to adjust on and drive d1 as the once-only check set (`edge/results/blur_spot_check.md`), written down before any blurred IDD frame was seen.
- **Lesson:** before planning a check on a dataset, look at whether the dataset still contains the thing being checked.

### 47. One missed detection leaves its own frame unblurred
- **Symptom:** on the check set (d1_0 at t = 5 s), a plate detected at 4.8 s and 5.2 s was bare at 5.0 s, where the detector missed it. That plate had no legible character, so it isn't a miss under the protocol; the gap is general.
- **Cause:** the hold (±0.2 s) equals the detection step only on paper. On 15 fps footage, detections land on every third frame, about 0.2002 s apart, so neither neighbour's hold reaches the frame between them. Bridging only joins consecutive detections, and the frame in the middle is itself a detection with nothing to bridge.
- **Fix:** in round 2 (after the d1 check), the hold defaults to one detection step plus one frame, so it always reaches the neighbouring detections (`hold_s` 0 = automatic). Test: `Privacy.TheAutomaticHoldCoversOneMissedDetection`. Checked on the fresh d2 drive.
- **Lesson:** time windows defined as "equal to the step" fail on rounding; make them strictly longer than the largest real gap and test with real frame times, not exact multiples.

### 48. The blur protocol counts plates but not registrations painted on vehicles
- **What happened:** on the check set, two auto-rickshaws had their registration number painted (legible) on their side and rear panels, uncovered. The protocol written before the check counts only plates, so these don't change the verdict, but they identify a vehicle just as a plate does.
- **Fix:** reported next to the d1 verdict. The round-2 protocol (written before d2) counts any legible registration number, and the blur covers autos' painted-number band (`fallback_bands`); on d2 the one legible painted number was covered.
- **Lesson:** define a privacy check by what identifies someone (any registration number), not by the object that usually carries it.

### 49. The clip checker called every first frame a non-keyframe
- **Symptom:** the first dry run of `eval/winnow_eval/clip_gate.py` (on dev clips from the positive drive) failed all four clips with "first frame is not a keyframe".
- **Cause:** ffprobe's CSV output for the first frame of the blurred clips is `1,` (an empty extra field for side data), not `1`. The checker split on whitespace and compared the whole token to `"1"`. The clips were fine: `pict_type` showed `I`.
- **Fix:** `first_field()` takes the first comma-separated field of the first line. Test: `test_first_field_ignores_side_data_fields`.
- **Lesson:** when a new check fails everything at once, suspect the check first, and look at the raw tool output before trusting either.

### 50. The container could not write to a folder the dev user owns
- **Symptom:** a blur smoke test in the image stopped at once with `avio_open: Permission denied`.
- **Cause:** the image runs as an unprivileged user (uid 10001), and the mounted output folder belonged to the dev user with no write permission for others. Earlier gates only wrote logs to a drive (`/mnt/d`) that WSL mounts writable for everyone.
- **Fix:** the output folder must be writable by uid 10001; stated in `edge/README.md` and next to the S8 gate command. Not a code change.
- **Lesson:** a run instruction for a non-root image must say what it needs to write to.

### 51. The trace replayer left cut connections able to send again
- **What happened:** caught on reading the new proxy before its first test. When a dead zone cut connections, they were closed but left in the proxy's connection map. A sender already waiting for bandwidth would never notice the cut, and would forward its bytes upstream once the link came back.
- **Fix:** a cut removes the connection from the map and closes both the client and upstream sides. Test: `TestDeadZoneCutsAndRefusesConnections`.
- **Lesson:** "closed" and "forgotten" are two steps; any state a blocked goroutine re-checks must change when the connection dies.

### 52. kill -9 never cut a chunk: the test's buffers swallowed it
- **Symptom:** the first trial of the kill gate killed the client many times, but the server never saw a chunk cut short (0 of the required 20), and all clips finished.
- **Cause:** on localhost the client hands a whole 256 KiB chunk to the kernel at once, and the proxy read it into its own large receive buffer. Bytes already handed to the kernel still arrive after the process dies (a real kill -9 behaves the same), so every chunk completed on the server and the torn-chunk path was never exercised.
- **Fix:** the replayer reads 4 KiB at a time with a 16 KiB receive buffer, so bytes stay on the client's side until the simulated link can carry them, and the client caps its socket send buffer at 64 KiB (`SO_SNDBUF`), which also keeps its progress honest on a slow uplink. The rerun had 20 of 29 kills land mid-chunk.
- **Lesson:** when a fault-injection test passes, check that the fault actually happened (here, by counting cut chunks on the server) before believing the result.

### 53. Two of my tests checked less than they claimed
- **What happened:** the Go test for a chunk past the end sent it at the wrong offset, so the server (correctly) answered 409 first and the test failed. In the C++ simulation test for the budget, the last assertion was `out || requests > 0`, true in every run that sent anything.
- **Fix:** the chunk is sent at the right offset with one byte too many (expects 413). The budget test now asserts exactly 2 clips admitted, 8 refused for lack of room and 8 requests, all within the budget.
- **Lesson:** read each assertion as "what run would make this fail?"; if no plausible run would, it isn't testing anything.

### 54. The design doc described the threshold against the whole budget
- **What happened:** `docs/UPLOAD.md` first said `z` is the fraction of the day's budget committed. The scheduler measures it against the non-reserved part, which the severity reserve needs (otherwise normal clips could fill the reserve before the threshold reacts).
- **Fix:** the doc was corrected before any simulation ran.
- **Lesson:** after writing code from a spec, reread the spec against the code, not only the other way round.

### 55. A test assumed the synthetic video has no tracks
- **What happened:** the first version of `PipelineClips.FinishedClipsAreQueuedForUploadWithTheirMeta` expected an empty track list in the queued meta, because risk on the synthetic test video is always 0. It failed: the detector tracks one shape of the test pattern as a bus (track 3, seen at 5.5 and 7.5 s inside the clip). Zero risk means no risk event, not no detections.
- **Fix:** the test now expects that one track summary with `max_risk` 0, and the comment on the value says why it is 0 (no risk event).
- **Lesson:** write a test's expected values from what the input contains, checked once by hand, not from what a summary statistic suggests.

### 56. INGEST.md named a variable the code does not read
- **What happened:** `docs/INGEST.md` was written before the code and said the filesystem store is chosen with `WINNOW_INGEST_STORE=fs`. The service picks the store from whether `WINNOW_DATABASE_URL` is set, so there is no such variable.
- **Fix:** the doc now says the filesystem store is used when `WINNOW_DATABASE_URL` is unset, and `ingest/README.md` lists every variable. Caught by rereading the spec against the code (lesson of #54).
- **Lesson:** same as #54: reread the spec against the code.

### 57. The kill gate as written could not reach the windows it was meant to test
- **What happened:** the S10 gate's first trial passed every check, but all 10 random SIGKILLs landed while the service was still reading a chunk body. At 3 Mbit/s a 256 KiB chunk takes most of a second on the wire, while the S3 write and commit take milliseconds, so random kills almost never land between a chunk's S3 write and its commit, or while a finished clip is being recorded. Those windows were covered only by in-process Go tests, which return an error rather than killing the process.
- **Fix:** an env-gated hook (`WINNOW_INGEST_CRASH`) makes the service SIGKILL itself at those two points with a set probability. The gate restarts it whenever it dies and requires at least one self-kill in each window. Recorded in `docs/INGEST.md` section 4 as a change made after trial 1.
- **Lesson:** as in #52, check where the faults landed, not only that they happened. A random fault reaches a window in proportion to how long that window lasts.

### 58. Feedback-rule tests computed precision wrongly by hand
- **What happened:** two new tests of the S11 feedback rule failed on first run, and both expectations were wrong, not the code. With verdicts confirming only 0.7 and 0.8 among {0.40, 0.45, 0.50, 0.60, 0.70, 0.80}, I expected the new threshold to be 0.6. At 0.5 the clips are {0.5, 0.6, 0.7, 0.8}, two confirmed, which meets the 0.5 target, so 0.5 is right. In the store test I set three of six confirmed, which already meets the target, and expected a change. Two comments in the table test had the same slips.
- **Fix:** expectations and comments recomputed clip by clip; the store test now confirms two of six and expects 0.5 over 4 clips.
- **Lesson:** for threshold and precision expectations, count the clips at each candidate explicitly in the test comment before writing the expected value.

### 59. Clips queued with `upload-add` lost their button flag and value on the server
- **What happened:** found by the S11 smoke test. A clip added with `upload-add --button` came out of the server with `button = false`, so it got no driver alert. Clips without their own meta are sent with the uploader's fallback meta, which was still the S9 format (`{"clip": id, "value", "button"}`). Since S10 the server parses only version-1 meta and keeps anything else unparsed, so value and button were dropped. Clips queued by `replay --upload-db` carry v1 meta and were not affected; the S10 gate used only those.
- **Fix:** the fallback is version 1 (`default_meta()`: `{"v":1,"clip":{"value","button"},...}`). Tests: `UploadDb.DefaultMetaIsVersion1WithValueAndButton` (edge) and `TestParseMetaReadsTheEdgeDefaultMeta` (server) pin the same string on both sides.
- **Lesson:** when a format gets a version, check every writer of it, not only the main one; a test that crosses the boundary (same string on both sides) catches the one that was missed.

### 60. `make_drive --kind any` gave a drive of positives only
- **What happened:** building the mixed drive for the S11 feedback iteration, `--kind any --minutes 30` produced 46 clips with 46 events. Nexar's ids put all 225 tune positives before all 234 tune negatives, and `any` took clips in id order, so it never reached a negative. The help text implied a mix. No earlier result used `any`.
- **Fix:** a new `--kind mixed` alternates one positive and one negative in id order (`order_ids()`); the help text says what `any` really does. The 30-min mixed drive has 48 clips and 25 events. Tests: `tests/test_make_drive.py`.
- **Lesson:** check a generated dataset's composition (here, events per clip) before using it; id order can carry structure.

### 61. The severity reserve can be smaller than one clip
- **What happened:** in the S11 M4 shakedown (25 MiB budget), a clip with risk 0.86 (severe) was refused for `no_room`. The scheduler's reserve is 10% of the day's budget; a blurred 21 s clip is 10.4-11.0 MB (S8). Below about 110 MiB a day the reserve cannot hold even one clip, so once normal clips have used the rest, a severe clip is refused. S9's gate said "no severe clip refused while it fitted", which was true but hid this at small budgets: its grid used 100 and 500 MiB.
- **Fix (for now):** the M4 run sets `--reserve 0.15` (12 MiB at 80 MiB, one clip), written into `docs/VERIFIER.md` before the run. The default is unchanged because changing it changes the S9 simulation results. A minimum reserve of one clip's bytes, re-checked with the S9 simulation, is noted for S16.
- **S16 fix:** the reserve is `min(budget, max(10% of budget, 12 MiB))` (`reserve_min_bytes`, `--reserve-min-mib`), per `docs/UPLOAD.md` section 6. Tests: `Scheduler.OldReserveRefusedASevereClipAtSmallBudgets` (reproduces this bug), `Scheduler.ReserveOfOneClipKeepsRoomForASevereClip`; in the simulation, the S9 grid and budgets of 25 and 50 MiB pass gate 2b in all runs, and the old rule fails it in 144 of 160 (after bug 87).
- **Lesson:** a percentage parameter needs a check against the absolute size of the thing it must hold, at the smallest setting it will be used with.

### 62. The M4 bench let the "cloud" verifier slow the edge
- **What happened:** S11's recorded M4 run 1 failed its real-time check: the pinned edge fell 1.22 s behind and dropped 10.6% of frames. The overruns coincide with the verifier's runs (drive time 492-670 s: detections fell to about 145 a minute against 300). The gate gave the verifier 4 threads on cores 4-7 of the same 15 W laptop. Under that load it took 108-177 s per clip, no faster than one thread alone (140 s), while taking power and memory bandwidth from the package the edge core shares.
- **Cause:** the thread count was set from one standalone timing (4 threads 1.5x faster than 1 on an idle machine), not from a run next to the edge. The bench put a cloud component on the edge's hardware without checking that it left the edge alone.
- **Fix:** run 2 gives the verifier one thread on core 11, written into `docs/VERIFIER.md` before it ran. Run 1 is kept in the results as a failure.
- **Lesson:** when one machine stands in for two, check that the stand-in for the second does not change the measurement of the first. A speed-up measured alone can turn into a loss under shared power limits.

### 63. A severe clip lost its value when blurring fell 10 minutes behind
- **What happened:** in S11's M4 run 2, the clip cut at drive time 920.4 s (trigger risk 0.904, severe) was queued with value 0, no events and no tracks. The scheduler took it for a worthless clip and refused it (`no_room`).
- **Cause:** the pipeline builds a clip's value and meta when the blurred clip is queued, from a history of frame risks, tracks and events that kept 600 s of media time. The comment said that was "far longer than a clip's window plus its blur". On the loaded core of run 2 the blur backlog reached 782 s (one clip waited 13 minutes to be blurred), so the history for the clip's window was gone.
- **Fix:** `ClipHistory` (now `include/winnow/clip_history.hpp`) holds a clip's start from the cut until its meta is read; pruning never passes the oldest held start. Tests: `ClipHistory.KeepsAWaitingClipsWindowPastTheRetention` (the run-2 case: hold at 905, prune at 900 + 782, the 0.9 peak is still there) and `ClipHistory.ReleaseRemovesOneHoldOnly`. Checked every queue from S11's runs: only run 2 had a value-0 clip that was not a button clip.
- **Lesson:** a retention window justified by "longer than the work normally takes" is a timeout in disguise. Keep data for as long as something that needs it is still pending.

### 64. The player sat on a fraction of a pixel
- **What happened:** the S12 sync gate's first check refused to start: the player's stage was at y = 172.59 px. At a fractional position the browser resamples the video and the overlay canvas, so boxes and video edges blur; the gate needs 1 CSS px = 1 video px on whole pixels to compare colours exactly.
- **Cause:** the design system set font sizes for its type scale (12-30 px) but kept Tailwind's default line heights, which are ratios (`text-xl` = 24 px × 1.4 = 33.6 px). Every heading above the player added a fraction.
- **Fix:** every step of the type scale has a line height on the 4 px grid (16-36 px), and the root line height is 24 px. The gate checks that the stage is on whole pixels before it starts.
- **Lesson:** in a design system, overriding one half of a paired token (size without line height) silently keeps the library's other half. Define both.

### 65. Frame stepping never reached the clip's last frame, and the 1:1 player was clipped
- **What happened:** the first full run of the S12 sync gate hung. It stepped about 600 frames, then waited 90 minutes for frame 599 and timed out. In the frames it stepped, 88% failed. The overlay boxes were within 0 px of the truth, but the barcode at the bottom right could not be read.
- **Causes:** two.
  - **Last frame and frame rate.** The edge's blurred clips have a duration that ends at the last frame's start: 600 frames read as 19.967 s. The demuxer took `avg_frame_rate`, frames over duration, so the edge read the clip as 30.05 fps and wrote that rate into the replay's `video` line. The player did frame arithmetic with it, so a one-second jump landed one frame late after 10 s. Its last frame was `round(duration × fps) − 1` = 598, so frame 599 could not be stepped to. On the edge, the same rate set the frame numbers in the tracks CSV and the blur encoder's frame rate.
  - **Layout.** At a 1920 px viewport the clip page's main column is 1176 px wide. The 1280 px stage at 1:1 was clipped under the details column, which hid the last three barcode blocks.
- **Fixes:**
  - **Edge demuxer:** uses `r_frame_rate` when it agrees with the average to within one frame's skew over the stream plus 1%. Test: `Privacy.BlurredClipReadsBackAtItsOwnFrameRate`, which read 30.337 before the fix.
  - **Player:** a step clamps its target to `floor(duration × fps)` and never seeks past the duration. A seek to the duration shows the last frame, whichever way the file counts its duration (`stepSeekTime`, unit-tested for both). The frame index comes only from `requestVideoFrameCallback`; the `seeked` fallback runs only in browsers without it.
  - **Layout:** at 1:1 the details column moves below the player.
  - **Fixture builder:** refuses a `video` line whose rate isn't the drive's 30.
  - **Gate:** checks the stage's corners are visible, and records a frame that never arrives as a failure instead of waiting.
- **Lesson:** a frame rate derived from a duration is only as exact as the container's idea of where the last frame ends. Prefer the stream's own base rate when the two agree. And a gate that waits needs its own timeout, so one stuck frame is a failure, not 90 lost minutes.

### 66. The dashboard spec put the second barcode in the wrong corner
- **What happened:** `docs/DASHBOARD.md` section 5 said the second barcode copy is at the top right. `make_sync_drive.py` draws it at the bottom right (x 640, y 680), and the gate reads it there.
- **Fix:** the spec now says bottom right.
- **Lesson:** when the code settles a detail the spec described first, re-read the spec against the code before the gate runs.

### 67. The gate's playback check measured its own capture delay
- **What happened:** the S12 gate rerun after bug 65 passed stepping: 600 of 600 frames, box offset 0 px. Playback failed on 7 of 85 callbacks: the overlay's sample was 1-2 frames behind the barcode. Only 85 of the clip's 600 frames were presented at 1×.
- **Cause:** the check, not the player. In all 7 the sample drawn is exactly the one for the frame at the callback's `mediaTime` (for example mt 0.1 is frame 3, source 453, and 453 was drawn). The barcode came from `drawImage(video)`, which copies the frame on screen when it runs, and by then playback had moved on. The copy was a full 1280×720 frame plus readback on every callback, so it was slow enough to make the lag worse and to starve playback.
- **Fix (declared before the rerun, `docs/DASHBOARD.md` section 5):**
  - The pass test is the player's contract: the sample drawn is the one for the frame at `mediaTime`. Stepping already checks, against the pixels, that `mediaTime` names the frame on screen.
  - The barcode must not be earlier than that frame. A later one is counted as capture lag and reported.
  - Only the two 640×40 barcode strips are copied.
- **Lesson:** in a check that samples a moving system, know when the sample is taken. A reading taken after the event it is compared with measures the delay as well as the thing under test.

### 68. The bug-67 fix copied two strips, which can catch two frames
- **What happened:** the third S12 gate run passed stepping (600 of 600, 0 px) but read no barcode on 93 of 108 playback callbacks, so they failed.
- **Cause:** to cut the cost, the fix for bug 67 copied the two barcode strips with two `drawImage` calls. During play the video can move to the next frame between them, so the two codes disagree and the read is refused. This is the same timing error as bug 67, made inside the fix for it.
- **Fix:** one `drawImage` of the whole frame at a quarter size (320×180). The 40 px blocks become 10 px and are read from their middle 4×4 px, away from the filtered edges. Checked alone, before the gate run: 192 callbacks, every barcode read, capture lag at most 1 frame.
- **Lesson:** when a reading must be atomic, take it in one operation. Check a changed instrument on its own before a gate run depends on it.

### 69. Quick frame steps were lost
- **What happened:** the clip-page e2e test pressed `.` five times quickly and the player moved one frame.
- **Cause:** each step counted from the frame last presented, which only changes when the seek finishes. Presses during a seek all aimed at the same frame.
- **Fix:** the next step counts from the frame being sought until a frame callback reports a frame with no seek running. `seeked` can come before that callback, so a first version that used `seeking` alone still lost presses in the gap: 2 of 10 repeats failed. Seeks other than steps clear the pending frame.
- **A second cause in the same test:** the first press could come before the video's metadata. With no duration to clamp to, the step landed on 0. The player now ignores steps until the metadata is in. The test had waited for the overlay's first draw, which a resize also makes, and now waits for the clock to show the clip's length.
- **Test:** `e2e/inbox.spec.ts`: five presses reach frame 5, then `,` reaches frame 4, then a one-second jump reaches frame 34. It passed 30 of 30 runs (`--repeat-each 10`). The sync gate is rerun on the final player, because this changed the code after run 4 passed: run 5 came after the first version, run 6 after the final one.
- **Lesson:** test controls at the speed people use them, and from the moment they appear. The gate waits for every frame, so it could not see this. A flaky test is a bug report: repeat it until the failure explains itself.

### 70. A gate run's report was nearly recorded from a different run
- **What happened:** after S12 gate run 4 passed, two instrument checks ran (bug 67's lag rows). They reuse the gate's code, so they wrote the same `test-results/sync-gate.json`. That file was then copied into `web/results/` as run 4's report. It held the second check's numbers: 255 callbacks, against run 4's 262. Found before anything was committed.
- **Fix:** run 4's record is the summary line from its own log. From run 5, the gate's report is copied straight after the run finishes.
- **Lesson:** copy a run's output as soon as the run ends, before anything else can write to the same path.

### 71. The S3 server ran out of volume slots in CI (fixed after S13)
- **What happened:** on PR #7's first CI run, the stack job failed `TestListPagesNewestFirstAndFilters` (`internal/clips`). The cause was `s3 put chunk: We encountered an internal error, please try again`, returned by SeaweedFS while the test uploaded its fixture clips. Every other stack test passed, and so did every other job.
- **What was checked:** each stack test has its own Postgres schema and S3 bucket (`internal/testenv`), so the three packages running at once share no data. Three runs of the three packages against a fresh stack (a separate compose project, as in CI) passed, so the failure was not reproduced. SeaweedFS grows volumes per bucket, and this shift added a third package of tests making buckets at the same time, so volume growth under CI load is a suspect. It is unconfirmed.
- **Change:** the CI stack job prints the S3 server's warnings and errors when it fails. The cause is still unknown; this entry stays open until a failure with the server log explains it.
- **Lesson:** a CI failure that does not reproduce locally needs its diagnostics in place before the next run, or the next occurrence teaches nothing.
- **Second failure and cause:** the same test failed the same way on `main` after PR #8 merged (CI run 48466909678). The server log added above said "failed to find writable volumes for collection:t2e4a1cc3 … No writable volumes and no free volumes left". SeaweedFS stores each bucket as its own collection. On a collection's first write it grows several volumes, and `weed server` caps the volume count at free disk divided by the 1 GB volume size. This laptop has about 930 GB free, so it gets 916 slots and never ran short. A CI runner has a few tens of GB free, so a few live test buckets took every slot, and the next bucket's write failed. That is why only CI failed, and only sometimes.
- **Reproduced:** a new test, `TestManyBucketsAtOnceCanAllBeWritten` (`internal/testenv`), writes to 12 buckets at once. Against a fresh server with CI's settings and a CI-sized cap (`-volume.max=20`), 9 of the 12 writes failed with CI's "internal error". With the same cap and one volume per collection, all 12 passed.
- **Fix:** `infra/docker-compose.yml` grows one volume per collection (`WEED_MASTER_VOLUME_GROWTH_COPY_1=1`) and fixes the cap at `-volume.max=100`, so it no longer depends on the disk. Volumes are not preallocated, so empty slots cost nothing. With exactly these settings, two runs of the full stack suite (the new test plus `upload`, `verify` and `clips` at once, under `-race`) passed. All 100 slots were free afterwards, so a deleted test bucket gives its volume back. CI and `make stack-check` run the new test. Production uses R2, not SeaweedFS, so this only affects local and CI runs.
- **Second lesson:** when a server sizes itself from the machine it runs on, the laptop and CI are different configurations. Pin the setting, or test with the CI value.

### 72. A verifier test depended on finishing within 50 ms
- **What happened:** in S13, `TestAWorkerThatDiesLeavesNoResultAndTheJobIsTakenAgain` (S11) failed once with "a leased job was claimed before its lease ran out". The stack tests were running three packages at once under `-race`.
- **Cause:** the test, not the lease logic. It leased a job for 50 ms, then checked that a second claim was refused. Under load the second claim can run more than 50 ms later, after the lease has really expired, so the refusal it expected was no longer correct.
- **Fix:** the lease is 1 s and the retake comes after 2.1 s, so both checks have about a second of margin. The other short-lease test (`TestAnExpiredLeaseAfterTheLastAttemptFailsTheJob`, 10 ms leases) only asserts after waiting 1.1 s for each lease to run out, and load only delays that further, so it is safe.
- **Lesson:** a test that asserts something is still true must give itself a margin far larger than the scheduling noise of a loaded CI machine. 50 ms is less than one slow `-race` step.

### 73. The demo spec named a Nexar split we do not have
- **What happened:** in S13, docs/SEARCH.md (commit b09ecf8) said the demo uses Nexar clips "from the **train** split, never the frozen test split". Our split file, `eval/splits/nexar.csv`, has only `tune` (459 videos) and `test` (1041). Both are parts of Nexar's released *train* set, the only part we downloaded. `make_drive --split train` would have found no clips.
- **Cause:** I wrote the dataset's own split name where the spec needed ours. The intent, keeping the frozen test split out of the demo, was right; the name was wrong.
- **Fix:** found while writing `demo_run.py`, before any demo run. The spec now says our `tune` split and explains why. `demo_run.py` passes `--split tune` and asserts that every clip in the drive is `tune` in the split file.
- **Test:** `eval/tests/test_demo_run.py` checks that the drive's clips, the held-back clip and the split file agree.
- **Lesson:** a protocol must use the names the code uses. Before freezing a spec, check each name it gives against the file or flag it refers to.

### 74. Selecting a track highlighted a different object
- **What happened:** found in S13 while writing the M5 walkthrough. The clip page (S12) listed the tracks from the clip's meta, which are the **vehicle's** tracks. Selecting one highlighted the overlay box with the same number. But the overlay draws the **verifier's** detections (`dets.jsonl`), and the verifier runs its own tracker on its own model, so its track 12 and the vehicle's track 12 are unrelated. Selecting a track could highlight the wrong object, or nothing. The M5 spec's step 4 ("overlay shows the event's track") made the same mistake.
- **Cause:** S12 treated a track id as if it named one object across the system. Each tracker numbers its own tracks, and nothing links the vehicle's ids to the verifier's.
- **Fix:** the clip page's track list now shows the verifier's confirmed tracks, summarised from its detections (`verifierTracks` in `web/src/app/core/dets.ts`). Those are the boxes the overlay draws, so a selection highlights the object listed. The events say "vehicle's track N". Each event can show its peak frame. The M5 step 4 now checks that the overlay draws a confirmed verifier track of the event's class at the peak, and the change is written in docs/SEARCH.md section 7 with its reason.
- **Test:** `dets.spec.ts` ("verifierTracks") and walkthrough step 4.
- **Lesson:** an id only means something inside the system that issued it. Before joining on an id across two components, check that both issued it from the same source.

### 75. Two readers of the snapshot's search index assumed the wrong shape
- **What happened:** in S13, `demo_run.py` (its position count) and `web/e2e/snapshot-equivalence.spec.ts` read `search.json` as a bare list of rows. `winnowctl export-snapshot` writes `{"rows": [...]}`, and the app's `SnapshotSource` reads it that way. The first M5 data run would have crashed after the verifier batch, and its cleanup would have stopped the API the live walkthrough needs.
- **Cause:** I wrote the two readers from memory of the format, not from the writer (`export.go`) or the existing reader (`source.ts`).
- **Fix:** found while checking the reader and the writer against each other, about six minutes into the first data run. That run was stopped with SIGINT, so its cleanup stopped its processes and dropped its schema, and no result came from it. Both readers now take `.rows`. The count is a function, `placed()`, tested on the exported shape. The equivalence spec asserts the shape.
- **Test:** `eval/tests/test_demo_run.py::test_counts_positions_in_the_exported_index_shape`.
- **Lesson:** a new reader of a file format starts from its writer's code. The S12 lesson about measurement code applies here too.

### 76. The eval chart drew recalls no method can reach
- **What happened:** in S13 the first eval chart joined each method's operating points with straight lines. On screen, frame difference passed about 2.8% recall at a 2% byte budget, but its own Recall@2% is 1.0%, and its interval marker sat well below its line. `eval/SPEC.md` defines Recall@B as "the highest recall among the swept points whose bytes fraction ≤ B. No interpolation, so every number corresponds to a real operating point." A sloped line between two points shows values that match no operating point.
- **Cause:** I drew a line chart by habit instead of drawing what the frozen spec defines.
- **Fix:** found by rendering the chart and looking at it, before commit. Each curve is now the step-wise upper envelope (`envelope` in `web/src/app/core/chart.ts`), held flat to the end of the axis, and the random band is stepped the same way. The markers sit on the curves, and a note under the chart says how to read it.
- **Test:** `chart.spec.ts` checks that the envelope at every budget equals the spec's Recall@B on the same points.
- **Lesson:** a chart of a protocol's metric draws that metric's definition, not the default chart shape. Check the drawing against a number in the results table.

### 77. The M5 demo drive was too short to hold a confirmed clip
- **What happened:** M5 data run 2 (S13) replayed the 8-minute demo drive at 1×. The edge raised 10 risk events, and one crossed the clip threshold. That one clip was cut, uploaded and verified, and the verifier rejected it, so the walkthrough had no confirmed clip to show. The replay also dropped 13.2% of frames (lag max 1.58 s), this laptop's known real-time limit (M4).
- **Cause:** the protocol's "about 8 minutes" was not checked against the system's measured rate. At the same threshold, S11's 30-minute mixed `tune` drive gave 6 clips and 3 confirmed, about one confirmed clip per 10 minutes, so 8 minutes would often give none. The system behaved as measured; the protocol asked too little of it.
- **Fix:** after run 2, and decided by the project owner before run 3, the protocol (docs/SEARCH.md section 7) uses a 30-minute drive replayed with `--speed 0`. The threshold, models, clip selection and walkthrough are unchanged. `demo_run.py` defaults to 30 minutes and speed 0.
- **Test:** M5 data run 3.
- **Lesson:** a demo protocol needs the expected count of the thing it shows, from an earlier measurement, before its length is fixed. Here that was the number of confirmed clips per minute of drive.

### 78. The search page's map never loaded in the built app
- **What happened:** the first demo-mode M5 walkthrough (on data run 3's snapshot) failed at step 7. The map said "The map could not load: e.Map is not a constructor". With that fixed, the map's container was 0 px high.
- **Cause:** two mistakes, and one missing check.
  - `maplibre-gl` is a UMD bundle. A dynamic `import('maplibre-gl')` in the production build gives the library as the module's `default` export, and the code used the module object itself.
  - MapLibre's stylesheet sets `.maplibregl-map { position: relative }`. On the container, that overrode Tailwind's `absolute inset-0`, so the container lost its size.
  - I had built the page and run unit tests, but had not opened it in a browser before the gate. A passing build does not show either fault.
- **Fix:** the map takes `mod.default ?? mod`. The container's position is set inline, so a class cannot override it. The search page was then checked in a browser in demo mode: 6 points drawn, no page errors.
- **Test:** M5 walkthrough steps 7 and 8.
- **Lesson:** a lazily imported third-party library is tested in the production build, in a browser, before a gate uses it. When a library brings its own stylesheet, check the computed style of the element it styles.

### 79. Screen-reader announcements were visible on the page
- **What happened:** found in S13 on the search page's screenshot. The text the app announces to screen readers ("6 clips found", and since S12 the inbox's "Driver report from ...") was shown at the bottom of the page.
- **Cause:** Angular CDK's `LiveAnnouncer` puts its text in an element with the class `.cdk-visually-hidden`, whose CSS ships in `@angular/cdk/a11y-prebuilt.css`. The app never loaded that file, so the element was ordinary visible text.
- **Fix:** `styles.css` imports the CDK's a11y stylesheet. The announcer element is now 1 px and clipped, and its text is unchanged for screen readers.
- **Test:** checked in a browser (position absolute, width 1 px). Walkthrough step 2 still reads the announcement from the element.
- **Lesson:** a library component that relies on a stylesheet needs that stylesheet loaded. Look at screenshots for stray text, not only at the part being built.

### 80. The live walkthrough's step 2 checked the wrong element
- **What happened:** the live M5 walkthrough on data run 3 failed at step 2: "element(s) not found" when finding the driver report's row. The page snapshot shows the app had done everything the step requires: the row was there, marked New and "driver report", and "Driver report from demo-car" was announced.
- **Cause:** the test. It found the row with `{ has: link }`, where `link` was the page-level selector `[data-testid=clip-row] a[...]`. Playwright resolves `has` inside each row, and no row contains another row.
- **Fix:** `has` takes the link selector relative to the row. The run is recorded as failed in `web/results/README.md`. Step 2 cannot be repeated on the same stack, because the held-back clip is uploaded by then and a second upload is a no-op by design, so the gate needs a new data run.
- **Lesson:** a locator nested in `has` must be written relative to its parent. A step that changes server state cannot be retried on that state, so its locators need checking before the run.

### 81. DoTA was planned on a download link nobody had opened
- **What happened:** in S14 the first DoTA encoding kernel failed with "Failed to retrieve folder contents". Every Google Drive link in the authors' README (the 55 GB archive, the split folder, both auxiliary folders) returns 404. The repo's issues show access requests going unanswered from 2024 to today.
- **Cause:** `docs/DATA_LICENCES.md` (S1, "checked 2026-12-03") recorded the access route by copying it from the README; the link itself was never opened. The plan then counted on DoTA for S14's per-event-type results.
- **Fix:** DoTA is dropped from S14 by the user's decision, written into `docs/EVALUATION.md` section 3 before any DoTA result. `docs/DATA_LICENCES.md` now says the frames are unavailable. Per-event-type results are reported as "no public data".
- **Test:** none possible; the check is the request itself (`curl` on each link returned 404 on 2026-12-09).
- **Lesson:** "checked" for a dataset means a request to the download link succeeded, with the date. Copying the link from a README is not a check.

### 82. A results note called random's windows 5 seconds long
- **What happened:** `eval/results/NOTES.md` (S7, Nexar test verdict) said "random 5-second windows get 8%". Random windows are 20 s long (SPEC 5: the common clip shape); the 5 there was the 5% budget.
- **Fix:** the sentence now says 20-second windows. Found while rereading the notes for S14; no number changed.
- **Test:** none (wording). A search of the repo found no other copy.
- **Lesson:** when a sentence puts two numbers side by side, check each against its definition, not just the one being reported.


### 83. Windows Update ended the quiet sitting, and the load log was in /tmp
- **What happened:** in S14's quiet sitting, Windows Update restarted the laptop at 00:11, 5 minutes into the first edge-number run. M4 run 4 had finished 5 minutes earlier. The restart also cleared `/tmp`, which held the sitting's script, its Go binaries and its load log, so the load average after M4 run 4 that the protocol promised does not exist.
- **Cause:** "quiet" was defined as plugged in, apps closed and best performance. Nobody checked for an update waiting to restart the machine. The log went to the session's temporary directory although the results went to the data disk.
- **Fix:** the partial edge run is void and both edge runs are repeated (`docs/EVALUATION.md` section 5, changed before any edge number was read). M4 run 4's machine state was recovered from the Windows event log: on mains power from before the start until after the end, power mode on best performance, and no update installed during the run. The new script refuses to start on battery, off best performance or with a restart pending, and logs to the data disk.
- **Test:** the script's checks run at its start and are written to its log.
- **Lesson:** a timing run's preconditions are checked by the script, not by a list in a document. Evidence goes to durable storage from the first line.

### 84. Postgres was reported healthy while it was still setting itself up
- **What happened:** the first `make demo` run failed: the snapshot loader started once Postgres was "healthy" and got "connection refused".
- **Cause:** on its first start, the Postgres image runs a temporary server for its setup scripts (here PostGIS) that listens on the Unix socket only, then restarts. `pg_isready` without a host checks the socket, so the healthcheck passed during setup and the next container connected over TCP to a server that was not listening yet. The development stack had the same healthcheck; it never failed there because the tests start minutes after the stack.
- **Fix:** both compose files check with `pg_isready -h 127.0.0.1`, over TCP, which only the final server answers.
- **Test:** `make demo` from empty volumes, which loads the snapshot seconds after Postgres starts, now succeeds.
- **Lesson:** a readiness check must use the same path as the client that waits for it.

### 85. Restarting one demo service broke the demo
- **What happened:** after changing one setting, `docker compose up -d ingest` on the running demo re-ran the snapshot loader, which refused to import into a database that already held the data. The service depends on the loader succeeding, so it did not start, and the dashboard fell back to demo mode. Found when the walkthrough's step 1 failed ("Live" indicator missing).
- **Cause:** the loader was written for an empty database only, and Compose re-runs a one-shot dependency whenever a service that depends on it is started.
- **Fix:** `import-snapshot -skip-if-loaded` exits 0 when the database already holds uploads, and the demo's loader uses it. That is safe because an import is one transaction: a database with rows holds a complete import. Without the flag, a second import is still refused (`TestImportThenExportReproducesTheSnapshot`).
- **Test:** the walkthrough against `make demo` (steps 1 and 3-9 passed in 24.4 s).
- **Lesson:** a one-shot job in a Compose stack runs again on every start of its dependants, so it has to succeed when its work is already done.

### 86. The dataset card's licence link was a file name, and the Hub refused the upload
- **What happened:** the first upload of the Hugging Face dataset failed before any file was written: "Invalid metadata in README.md: license_link must be a valid https URL".
- **Cause:** the card's `license_link` was `LICENSE-NEXAR`, the file's name in the dataset. The Hub only accepts a full URL there. The card was checked by reading it, never against the Hub's metadata rules.
- **Fix:** `license_link` is the full URL of `LICENSE-NEXAR` in the dataset, and the folder was rebuilt; only `README.md` and `SHA256SUMS` changed (`diff -rq` against the first build).
- **Test:** `test_card_metadata_links_are_https` (fails on the old card, passes on the new one), then the upload itself.
- **Lesson:** metadata that a service validates has to be checked by that service's rules before a release step depends on it.

### 87. The S16 reserve check could not see the bug it was written for
- **What happened:** S16's protocol (`docs/UPLOAD.md` section 6) added gate 2b, "a severe clip may be refused only when severe clips have used the reserve", and run 3 ran the old rule (10% reserve only) at 25 and 50 MiB to show that the check catches bug 61. Run 3 passed every gate. The protocol said that outcome means the check is blind, to be reported rather than counted. The bug is real in those runs: at 25 MiB, 11 severe clips were admitted under the old rule against 37 with the 12 MiB minimum (50 MiB: 30 against 49).
- **Cause:** gate 2b compared a refusal with the scheduler's own reserve, and excused any clip bigger than that reserve. Bug 61 is a reserve smaller than one clip, so under the old rule every refused clip was bigger than the reserve and every refusal was excused. The check judged the scheduler by the setting under test.
- **Fix:** gate 2b now measures against what the protocol requires, not the scheduler's setting: a refusal counts as a violation when `committed_severe + need <= max(reserve_bytes, 12 MiB)`. Written into section 6 before the three runs were made again.
- **Test:** `test_gate_2b_fails_only_when_normal_clips_took_the_severe_room` gains the bug 61 case (a 2.5 MiB reserve and a 10 MiB severe clip refused with nothing severe committed: a violation); run 3 must now fail gate 2b.
- **Lesson:** a check meant to catch a wrong setting must not read its limit from that setting; measure against the requirement, and run it once on the known-bad case before trusting a pass.

### 88. CI on main failed on a package repository the build never uses
- **What happened:** the `main` push after S15's merge (`5b040a3`) failed in `edge (C++)` before building: `apt-get update` stopped on `packages.microsoft.com ... 403 Forbidden ... is no longer signed`. The same code had passed on the pull request 80 minutes earlier, and a rerun passed.
- **Cause:** GitHub's Ubuntu runner image ships with Microsoft's package repository enabled, and `apt-get update` fails when any configured repository does. The steps install only Ubuntu packages (FFmpeg, curl, SQLite), so an outage of a repository we never use could fail the build.
- **Fix:** both steps that run `apt-get update` (`edge`, `ml`) first remove any source file that names `packages.microsoft.com`, found by its contents rather than a file name the image may change.
- **Test:** `actionlint` on the workflows, and CI on this branch; an outage can't be reproduced on demand, so the check is that the steps still install what they need without that repository.
- **Lesson:** a build should depend only on the sources it uses; anything else that ships enabled on the runner is a failure path with no benefit.

### 89. S17's drive-length rule could not give 10 clips
- **What happened:** S17's protocol (`docs/RELEASE.md` section 9) chose the demo drive's length as `ceil((end of the 10th clip + 60 s) / 60)` minutes of whole Nexar clips, from a 60-minute sizing replay. The sizing log showed the 11th trigger at 2962.2 s, 27 s after the 10th clip ends (2935.0 s), so that rule would have cut 11 clips. Caught before the data run.
- **Cause:** the rule assumed the next trigger was more than a minute later, and that a whole-clip boundary would fall between the two. Both triggers are in one 40 s Nexar clip (00245), so a drive of whole clips gives 9 or 11, never 10. The protocol only noted that an extra trigger "would be reported", without checking the sizing log for it.
- **Fix:** `make_drive --exact` cuts the drive to exactly `--minutes` (stream copy; the last clip is shortened, and its event dropped from the JSON if the cut falls before the event ends), and `demo_run --exact` passes it on. The drive ends at the whole second nearest the midpoint between the 10th clip's end and the 11th trigger: 2949 s. Written into section 9 before the data run.
- **Test:** `test_make_drive` cuts a two-clip drive inside the second clip and checks the length and the dropped event; the data run must give exactly 10 clips, the first 6 identical to run 4's.
- **Lesson:** a length rule for a count has to be checked against the event times it can see, not only against the count it hopes for.

### 90. S17's live walkthrough record was deleted before it was copied
- **What happened:** the live walkthrough on S17's data run passed (Playwright: "passed, 20.6 s"; steps 1-9). The demo-mode walkthrough and the equivalence test then ran in a new Playwright run, which empties `test-results/` first, so `test-results/m5-live.json` was gone when it was copied to `web/results/`. The live step cannot be repeated on that stack: step 2 uploads the held-back clip, which is now uploaded.
- **Cause:** the same as bug 70: the report was written into a folder the next run clears, and copied after starting that run. `demo.spec.ts` has `WINNOW_M5_OUT` for this, and it was not used.
- **Fix:** `web/results/m5-s17-live.json` is a partial record, marked as such: the result and time from Playwright's output and steps 1-7 as printed from the file before it was lost; the timings of steps 8 and 9 are recorded as missing. From now on, walkthrough runs that are kept set `WINNOW_M5_OUT` to a path outside `test-results/`; the commands in `docs/RELEASE.md` section 9 say so.
- **Test:** the later walkthroughs of this shift (`make demo` from a fresh clone, the public link) write with `WINNOW_M5_OUT`, and their files are checked to exist before the next run starts.
- **Lesson:** a result that must be kept goes straight to where it is kept; copying it afterwards depends on nothing running in between.

### 91. The public walkthrough failed twice right after the S17 deploy
- **What happened:** after the merge of S17 (`a202aee`) and the switch of Neon to the 10-clip snapshot, the walkthrough against `https://winnow-kohl.vercel.app` failed twice and then passed. Run 1: 121.8 s against the 120 s limit, with step 1 (open the inbox) taking 103.2 s; the step's own checks wait at most 15 s each, so most of it was the page load. Run 2: step 3 failed because the clip's event span on the timeline was still hidden after 5 s; the span is drawn once the video's duration is known. Run 3, three minutes later: passed in 20.4 s.
- **Cause (probable, not confirmed):** a cold cache after the deploy. Vercel serves the new build's files from its edge cache, and the first request for each file goes to the origin. Just before run 3 the page loaded in under 1 s and the clip in about 2.5 s, and Vercel reported that clip first cached during run 2. What took about 90 s in run 1 was not captured (the test records step times, not request times), so the cause of run 1 is not shown.
- **Fix:** none in the app or the data, since nothing changed between the failing and the passing runs. The procedure changes: the public walkthrough is a check of the deployment, so all runs are recorded, failures included, and a pass is not reported without them. A run that fails on time also needs its slow requests: for the next deploy, the public walkthrough runs with Playwright's trace on, so a slow request is captured.
- **Test:** run 3 passed; the hourly health check covers the page, the API and the database from then on.
- **Lesson:** a check run straight after a deploy measures the deploy's cold start as well as the site; record it, and capture enough to tell the two apart.
- **Update (S19, 2026-12-21):** the first public walkthrough after the next deploy (`8f4ac16`) failed the same way, at step 3, and this time had a trace. One request for a clip file not fetched since the deploy got no response in 14.7 s, and the other requests to the site waited while it hung (the clip page's code took 25.2 s). The same request took 0.8 s a few minutes later, and run 2 passed. This supports the cold cache, for the clip files at least; the cause stays probable, since what Vercel did with the request is not visible from the client.

### 92. The evaluation chart's text grew with the window
- **What happened:** found in S18's design audit (`docs/DASHBOARD.md` section 7). On a 1440 px wide window the evaluation page's tick labels rendered at about 21 px and the end labels at about 24 px, next to 14 px body text, and the chart was about 680 px tall. Section 1 promises a type scale from 12 to 30 px used the same way everywhere.
- **Cause:** the chart's SVG has a fixed 720 × 360 viewBox and is drawn at `w-full`, so every size inside it, text included, is multiplied by the card's width over 720. Screenshots were taken since S13, but at widths where the factor was small enough not to stand out, and no test measured the text.
- **Fix:** the chart's width is the container's measured width (a `ResizeObserver`), so one viewBox unit is one CSS pixel; the height stays 360 and the margins are unchanged.
- **Test:** an e2e check in `eval.spec.ts` that a tick label's rendered font size is the size the code sets, at two window widths.
- **Lesson:** an SVG with a fixed viewBox scales its text with it; text in a chart that fills its container needs the chart drawn in real pixels.

### 93. The Inbox link was marked as the current page on every page
- **What happened:** found in S18's screenshots: on the evaluation and search pages, both "Inbox" and the page's own link were highlighted, and both carried `aria-current="page"`, so a screen reader announced two current pages.
- **Cause:** `app.html` gave the Inbox link `routerLinkActiveOptions: { exact: false }`. Its path is `/`, and every URL starts with `/`, so it was active everywhere.
- **Fix:** the new shell (`docs/DASHBOARD.md` section 7.1) matches `/` exactly and the other pages by prefix.
- **Test:** `eval.spec.ts` checks that on `/eval` exactly one link has `aria-current="page"`, and that it is "Evaluation".
- **Lesson:** a prefix match on the root path matches everything; the root link needs an exact match.

### 94. The product-site look (section 7.2) clipped the video at 1:1
- **What happened:** the first full run on the 7.2 look failed the frame-sync gate at its first check: hit-testing the stage's corners at 1:1 found `WN-PLAYER` at the top left and `WN-ROOT` at the top right and bottom right, not the video. All other tests passed.
- **Cause:** two changes in 7.2. The content column was capped at 1200 px, narrower than the 1280 px video at 1:1, so its right side ran past the column; and the shared `--radius-lg` token, which the player's frame uses, went from 12 to 18 px. The top-left result was not isolated between the two, because both were fixed together.
- **Fix:** the content column is capped at 1360 px, which holds the 1:1 video and its frame; `--radius-lg` is 12 px again (the player's frame, as in S12), and cards use a new `--radius-xl` of 18 px. The player's code is not changed.
- **Test:** the frame-sync gate's corner check (`sync.spec.ts`), rerun: passed, 600 of 600 frames; then the full suite.
- **Lesson:** the gate's 1:1 view needs the column to be at least the video's width; a design pass that narrows the page, or changes a token the player shares, must run the sync gate before anything else.

### 95. Moving the inbox to `/inbox` missed a test and old links
- **What happened:** section 7.3 moved the inbox from `/` to `/inbox` and said every link and test that meant the inbox at `/` would move. The first full run on it failed one test: "the clip page, keyboard only" opened `` `/?snapshot=/snapshots/sync` `` and found no clip rows, because `/` is now the home page. Reviewing that, a second gap: inbox links shared before the move (`/?filter=driver`, section 2 says the URL holds the filter so a view can be shared) would open the home page and drop the filter.
- **Cause:** the search for tests that open `/` looked for `goto('/')` and missed a template string with a query. Old links were not considered.
- **Fix:** the test opens `/inbox?snapshot=…`. A guard on `/` sends any URL with a `filter` query to `/inbox` with the same query.
- **Test:** the inbox suite passes; `home.spec.ts` opens `/?filter=confirmed` and checks it lands on `/inbox?filter=confirmed` with that filter pressed; a search of `web/e2e`, `web/src`, `docs`, `tools` and the README for every form of a root URL with a query finds none left.
- **Lesson:** a route move needs a search for the old path in every form it can be written (quotes, template strings, with a query), and a thought for links already out in the world.

### 96. A live check counted the inbox rows before they had loaded
- **What happened:** after section 7.4, the check that every thumbnail draws on the stack's API printed "drawn: 1 of 0". It read the number of rows right after opening the page, before the list had loaded, so it compared against zero and proved nothing.
- **Cause:** a one-off script in the gate waited for nothing before counting; the e2e test of the same thing (`home.spec.ts`) waits for the first row, the script did not.
- **Fix:** the script waits for the first row, then for every row's thumbnail to be drawn. It was rerun on a fresh `make demo` stack: 10 of 10 drawn, no video left open.
- **Test:** the rerun's output is recorded in `web/results/README.md`; the first run is recorded there as invalid.
- **Lesson:** a check that can pass with nothing to check is not a check. Make it fail on zero.

### 97. The home page tests needed the demo clips, which CI does not have; CI failed for three pushes before it was noticed
- **What happened:** CI's web job on PR #16 failed at `36b9463` (the home page gate), `cd3ab6f` (the dashboard pages gate) and `6103449` (the no-dots screens). "The home page shows … a confirmed clip" waited for the home video and "every inbox thumbnail draws a frame" waited for a row; neither came. Every local run passed (16/16, 17/17), and the gates were reported from those local runs while CI was still pending; its result was not read until the S19 work, three pushes later.
- **Cause:** both tests need clips, and with no API the app's only clips are the bundled demo snapshot in `web/public/demo`, which is fetched, never committed. Locally it was there; in CI it is not. `demo.spec.ts` already skips for exactly this reason; the new tests did not.
- **Fix:** the home test is split: the committed figures, the navigation's current page and the link to the evaluation are checked everywhere; the confirmed clip, its credit and the link into the inbox are a second test that skips without the demo snapshot, as does the thumbnail test, with the same reason `demo.spec.ts` gives.
- **Test:** with `web/public/demo` moved aside and the app rebuilt, as in CI: 14 passed, 4 skipped (the demo walkthrough, the two home tests that need clips, snapshot equivalence), none failed. With it back and rebuilt: 18 of 18 passed (walkthrough 26.4 s, sync 600/600, 58 queries identical). CI on the push is read before the gate is reported.
- **Lesson:** a test that passes here can depend on something only here; run the suite once without the uncommitted data before calling it a gate. And a gate is not passed until CI's result has been read, not just started.

### 98. Footage thumbnails downloaded megabytes each, and on the public site slowed every page after them
- **What happened:** after S18's merge (`4947be7`), the public walkthrough (bug 91's procedure, with a trace) failed twice at step 9: the evaluation page's label was not there within 5 s, because the page's code (`chunk-ByRLsWbX.js`, 20 KB, 0.4 s with curl) did not arrive. A probe on the same path timed a small fetch at 0.3 s on the clip page, then 10.9 s and 5.8 s on the search page, and the evaluation label 16.7 s after the click. On the inbox, counted with the browser's own network events at about 10 Mbit/s: each thumbnail read 0.1 to 4.9 MB of its clip (21 MB in all), 7 of 10 drew in 45 s, and 3 never drew.
- **Cause:** section 7.4's thumbnail is a hidden `<video>` that loads the clip and seeks to 1 s. The browser reads ahead on its own schedule, so a thumbnail costs whatever the browser chooses to buffer before the seek ends, and on a slow line that crowds out everything else on the connection. Locally the clips come from another port and the line is fast, so every local gate (17/17, 10 of 10 drawn in 14 s) passed. Section 7.4 said "only a small range is read" without ever measuring it.
- **Fix:** section 7.4's second amendment. A thumbnail asks for the first 256 KB of its clip, decodes the first frame from memory and draws it, once its row is near the viewport. Every clip the edge has cut so far has its first frame inside 87 KB.
- **Test:** the e2e thumbnail test counts the bytes of every clip response on the inbox (at most 256 KB a thumbnail, no other clip requests) and runs again throttled to 10 Mbit/s, where every row must draw within 15 s. After the merge the public walkthrough is run again with a trace.
- **Lesson:** a feature that moves bytes needs its bytes counted, and a test on a slow line, before it ships; localhost hides both. A claim about how much a browser downloads is a measurement, not a reading of the spec.

### 99. The thumbnail traffic check only recognised demo-mode clip URLs
- **What happened:** bug 98's new e2e check, run live against `make demo`, failed with "expected 10 clip requests, found 0" although all 10 thumbnails had drawn.
- **Cause:** the check counted requests whose URL ends in `.mp4`. Live, the API redirects to the store's presigned URL, `…/clips/<id>.mp4?X-Amz-…`, which ends in its query string. The check had only been run in demo mode.
- **Fix:** a clip request is one whose path ends in `.mp4`, with or without a query; rows are told apart by the path without the query.
- **Test:** live against `make demo`, the throttled check then counted 10 requests of exactly 262,144 bytes and passed.
- **Lesson:** a check meant for both modes has to be run in both before it is trusted, as the walkthrough already is.

### 100. The dataset card still said "the six demo clips" after S17 put ten in it
- **What happened:** found in S19 while updating the card for 30 clips. The licence section of the
  published card (`eval/release/CARD.md`, dataset commits `defe7ab` and later) named "the six demo
  clips" as derived from Nexar's dataset, while the same card's file table and the dataset itself
  held ten since S17.
- **Cause:** S17 updated the counts it searched for as numerals ("10", "6") and missed the one
  written as a word.
- **Fix:** the card names thirty everywhere (the S19 release); every count in it was read by eye,
  numerals and words.
- **Test:** before the S19 upload, the built card is searched for every count of demo clips, in
  numerals and in words (`six|ten|\b6\b|\b10\b`), and each hit read.
- **Lesson:** when a number changes, search for it written both ways.

### 101. "No other field different" for S19's first 10 clips was too strong
- **What happened:** `docs/RELEASE.md` (S19 results) said that in the snapshots S17's 10 clips came
  back in S19 "with no other field different". While pinning the dataset, only 15 of S17's 43
  snapshot hashes matched S19's, which that sentence cannot explain.
- **Cause:** which fields the earlier comparison covered was not recorded, and the sentence was
  written as if it covered every field. Every run writes its own
  timings, timestamps and row ids, and the report quotes the alert's time and id.
- **Fix:** the sentence now says what is the same and what differs. A script compared all 10 clips'
  metadata, reports and detection files ignoring only timing fields, timestamps and row ids: the only
  remaining differences are the alert sentence's time and its `alert:<id>` source, in 5 reports.
- **Test:** that comparison, and the hashes: the 10 videos are byte-identical (their ids are their
  hashes).
- **Lesson:** "identical" names its scope; say which fields were compared.

### 102. A process listing printed the Neon database URL
- **What happened:** during S19's scratch-schema check on Neon, `pgrep -af` was run to see which
  step the check was on. The check's script passed the database URL to `docker run` with `-e`, so
  the full command line, password included, appeared in the release session's output. It was not
  written to the repository, a log file or any outside service.
- **Cause:** the scripts put the secret on a command line, where any process listing shows it, and
  a full listing was run while one of them was running.
- **Fix:** the Neon scripts write the URL to a mode-600 env file and pass it with `--env-file`;
  progress is checked with `docker ps` and `pgrep` without arguments. The user is advised to reset
  the Neon password (then update `~/.config/winnow/neon_url` and Render's `WINNOW_DATABASE_URL`).
- **Test:** the row-replacement script for S19 uses `--env-file`; its command lines carry no URL.
- **Lesson:** a secret on a command line is visible to every process listing; keep it in a file.

### 103. After a deploy, links in an open tab did nothing
- **What happened:** the user reported that buttons on the deployed site did not work, on the day of
  three deploys (PRs #17, #18, #20). On a fresh load every control worked (navigation, theme, play,
  events, report actions, filters, at 1280 and 390 px). But a code file from the morning's build,
  `chunk-DZF6_hdl.js`, was answered with `index.html` (200, `text/html`).
- **Cause:** each page's code is loaded when it is first opened, from a file whose name changes with
  every build. The catch-all rewrite in `web/vercel.json`, meant for page URLs, also answered paths of
  files that no longer existed with the page. In a tab opened before a deploy, following a link to a
  page not yet opened asked for the old file, got HTML, and the navigation failed without a word: the
  URL stayed where it was. The local test server answers missing files with 404 and the app is always
  freshly built in tests, so no test could see it.
- **Fix:** `docs/DASHBOARD.md` section 7.6. The rewrite skips paths with a file extension (a missing
  file is a 404), and when the router cannot load a page's code the app opens that URL with a full
  page load, at most once per URL within 10 s.
- **Test:** `e2e/stale-tab.spec.ts` makes the next page's code file answer 404, and in a second case
  `index.html`, then follows the Evaluation link: the page opens by a full load. With the handler
  removed both cases fail with the URL still `/`, the reported symptom. Unit tests for the error
  wordings, the once-only rule and the rewrite's pattern.
- **Lesson:** a deploy changes the site under open tabs; a test of the deployed site has to include a
  tab that was opened before it.
- **Update (same day):** after the merge (`e21533d`) the app's reload was live, but the public site
  still answered missing files, even names that had never existed, with `index.html`. The rewrite's
  file-extension lookahead was tested only as a JavaScript regular expression, and Vercel did not
  apply it the same way, so the PR's "a missing file is a 404" was not true on the site. The rewrite
  now lists the app's pages (`/inbox`, `/search`, `/eval`, `/clips/<id>`) and nothing else
  (`docs/DASHBOARD.md` 7.6, amended); the unit test checks those patterns stay plain names and cover
  every route in `app.routes.ts`. Lesson: a config read by another system is checked on that system;
  the after-merge check caught it.
- **Update 2 (same day):** with the listed routes merged (`a68615f`), made-up paths still answered
  `index.html`. The cause of the fallback was never the project's rewrite: Vercel detects the project
  as Angular and its Angular preset adds default routes after the project's, sending `/(.*)` to
  `/index.html`. `web/vercel.json` now sets `"framework": null` (7.6, amended again), and a unit test
  asserts it. Lesson: before changing a rule, find what produces the behaviour; the first two changes
  were made on an assumption about which rule answered.
- **Update 3 (same day), open:** after `"framework": null` merged (`4a32030`, Vercel reported the deployment
  complete), every path, made-up ones included, still answered `index.html` (200). Why is not known: the
  project's Vercel settings and which deployment the domain serves are not visible from here. What the
  user saw is fixed regardless: `stale-tab.spec.ts` run against the public site passes both cases (the
  page's code answering 404, and answering `index.html`), and the public walkthrough passed in 26.3 s.
  The 404 for missing files stays open, a defence in depth rather than the fix.
