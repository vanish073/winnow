# Winnow evaluation specification

**Spec version: 1.1** (1.0 frozen 2026-12-03; changes listed at the end). Any change bumps the version (in this file and in
`winnow_eval/spec.py`, which a test keeps in step) and invalidates every result produced under an
older version. Results files record the spec version they were made with.

The spec is written before the system exists so that no definition can drift toward a result.

---

## 1. Objects

| Term | Definition |
|---|---|
| **Source video** | One continuous recording, identified by `(dataset, video_id)`. All times are seconds from its first frame. |
| **Reference encoding** | Each source video is re-encoded once to H.264 High profile, 4 Mbps target bitrate (VBV maxrate 4 Mbps, bufsize 8 Mbps), **closed GOP of exactly 1.0 s** (a keyframe at the first frame of every whole second), no B-frames, audio removed, original resolution capped at 1920x1080 and original frame rate capped at 30 fps. Every method is measured on this encoding. The exact ffmpeg command lives in `eval/reencode.sh` and is part of the spec. |
| **Segment** | The bytes of one GOP in the reference encoding: the unit of upload. A segment covers `[k, k+1)` seconds. |
| **Event** | An annotated window `[t_start, t_end]` on one source video, with a `type` (section 6) and the dataset it came from. Instantaneous events have `t_start == t_end`. |
| **Clip** | A set of consecutive segments of one source video that a method chooses to upload. |
| **Method** | Anything that maps source videos to a set of clips: Winnow or a baseline. Every method exposes one scalar **knob** (threshold, rate or budget) that is swept to draw its curve. |

## 2. Ground truth per dataset

| Dataset | Window | Notes |
|---|---|---|
| Nexar collision prediction | Positive clip: `[time_of_alert, time_of_event]`. If `time_of_alert` is missing: `[time_of_event - 2.0, time_of_event]`. Negative clips contribute no events. | The loader **asserts** that these fields exist. If the released fields differ, the spec is amended (version bump) before any result is produced. |
| DoTA | `[anomaly_start, anomaly_end]`, with frame indices converted to seconds using the video's own fps. | Type is taken from the DoTA anomaly category (mapped in `eval/taxonomy.csv`). |
| Own footage (India) | Labelled `[t_start, t_end]` per section 7. | The only set where the bytes axis and false-alarm rates are realistic. |

**Event density warning:** about half of Nexar's clips contain an event, and DoTA is curated around
anomalies. Real driving has rare events. The curve is reported **separately per dataset**, and only the
own-footage curve is presented as a bandwidth claim.

## 3. Capture and recall

- An event is **captured** by a method if the union of that method's clips on the same source video
  covers the whole window `[t_start, t_end]`. With 1 s segments, coverage is checked on segment indices:
  every segment `floor(t_start) ... ceil(t_end) - 1` must be uploaded (for an instant event, the segment
  containing it).
- **Recall** = captured events / all events in the split.
- Secondary, reported separately and never mixed with recall:
  - **Lead-up recall:** captured *and* the segments covering `[t_start - 5 s, t_start)` are also uploaded.
  - **Partial capture:** at least 50% of the window's segments are uploaded.

## 4. Bytes

- **Bytes fraction** = sum of the sizes of the distinct uploaded segments / sum of the sizes of all segments in the split.
  Both are measured in the reference encoding.
- A segment uploaded twice is counted once. Merging overlapping clips is free for every method, so no method gains or loses from how it overlaps.
- Blur re-encoding, protocol overhead and retries are **not** on this axis. They are the same in kind for
  every method and are reported in the operations numbers (section 9).

## 5. Methods and the common clip shape

Every trigger-based method (Winnow, frame differencing, accelerometer) turns a trigger at time `t`
into the clip `[t - 15 s, t + 5 s]`, snapped outward to segment boundaries and clipped to the video.
That makes 20 s, matching the ring buffer. Overlapping clips merge.

| Method | Knob | Definition |
|---|---|---|
| Upload all | none | Every segment. A single point at (1, 1). |
| Random | bytes budget `B` | Choose 20 s windows uniformly at random (segment-aligned, no repeats) until the next would exceed `B`. Report the mean recall over **100 seeds** with a 95% interval. |
| Frame differencing | threshold | Decode at 2 fps, grayscale, resize to 160x90, compute the mean absolute difference between consecutive sampled frames, trigger when it exceeds the threshold. Minimum 5 s between triggers. |
| Accelerometer jolt | threshold (m/s²) | Own footage only. Magnitude of the high-passed (0.5 Hz) 3-axis acceleration with gravity removed. Trigger above the threshold, at least 5 s apart. |
| Winnow | score threshold (and the daily budget in scheduler experiments) | Defined by the system. |

## 6. Event taxonomy

`collision`, `near_miss`, `closing_fast` (TTC below threshold on the lead vehicle), `cut_in`,
`pedestrian_in_path`, `wrong_side`, `animal_on_road`, `two_wheeler_weave`.
The last three are the India-specific events and are **always reported separately**.
Dataset-native categories map to these in `eval/taxonomy.csv`. Unmapped categories count toward the
overall recall but not toward any per-type row.

## 7. Own-footage labelling protocol

1. **Blind:** all rides are labelled before Winnow or any baseline is run on them. Label files are
   committed with their hash before the first run.
2. Each event type has a written observable criterion in `eval/LABELLING.md` (for example, `cut_in`: a
   vehicle crosses into the ego lane within an estimated 2 s headway).
3. A second person labels a random 10% of rides (chosen by the split hash, section 8). Agreement is
   reported as Cohen's kappa on 1-second bins per event type. Disagreements are resolved, and the
   resolution is logged.
4. Events marked `unsure` are **ignored**: they count in neither recall nor its denominator, and a clip
   that overlaps only `unsure` events is not a false alarm. Their number is reported.
5. Faces and number plates are blurred before release. Raw video is never committed or published.

## 8. Splits

- Each source video goes to `tune` or `test` by
  `int(sha256(f"{dataset}:{group_id}").hexdigest()[:8], 16) % 100 < 30` → `tune` (30%), else `test` (70%).
- `group_id` is the video id for Nexar and DoTA, and the **ride id** for own footage, so adjacent
  segments of one ride never land in different splits.
- Split files are written to `eval/splits/<dataset>.csv`, and their sha256 is recorded in
  `eval/splits/LOCK`. A test fails if a split file no longer matches its lock.
- Every threshold, rule constant and model choice is made on `tune`. `test` is run only to produce
  reported numbers, and each such run is appended to `eval/results/TEST_RUNS.md` with the commit hash.

## 9. Reported numbers

| Group | Metric | Definition |
|---|---|---|
| Curve | Recall vs bytes fraction | One curve per method per dataset, from the knob sweep. Linear axes, plus a log-x inset for 0-10%. |
| Curve summary | Recall@B | For B in {1%, 2%, 5%, 10%}: the highest recall among the swept points whose bytes fraction ≤ B. No interpolation, so every number corresponds to a real operating point. |
| Curve summary | AUC@10% | Area under the step-wise upper envelope on [0, 0.10], divided by 0.10. |
| Uncertainty | 95% CI | Bootstrap over source videos (groups), 1,000 resamples, for Recall@B and AUC@10%. |
| False alarms | FA/vehicle-day | Own footage only. A clip that overlaps no event window is a false alarm. A vehicle-day is 8 h of footage. Also reported: recall at FA ≤ {1, 3, 5} per vehicle-day. |
| Detector | mAP50, mAP50-95 | On the IDD validation set with the class mapping in `ml/classes.yaml`, per class and overall, before and after fine-tuning, fp32 and int8. |
| Edge | fps, latency, drops, size | fps = frames processed by the detector / wall seconds. Per-stage latency p50/p95/p99. Drop rate = frames skipped because the detector was busy / frames decoded. Model file size in MB. Each run states its CPU budget, and x86 CPU-limited runs are labelled **proxy**. |
| Tracking | MOTA, IDF1 | On the labelled sequence named in `eval/tracking/README.md`. |
| Operations | Event-to-alert | Replay-clock time from `t_end` to the alert being visible in the API, p50/p95, over the network-trace replay. |
| Operations | Wire bytes | Actual bytes sent, including blur re-encode, chunk headers and retries, against the section 4 bytes. |

## 10. What counts as "beats a baseline"

Winnow beats a baseline on a dataset when its Recall@5% is higher **and** the 95% bootstrap intervals
of the two do not overlap. Otherwise the result is reported as "no significant difference". Both outcomes are published.

---

## Changelog

| Version | Date | Change | Why | Results affected |
|---|---|---|---|---|
| 1.0 | 2026-12-03 | First frozen version. | | none |
| 1.1 | 2026-12-03 | Reference encoding preset `medium` → `superfast` (`eval/reencode.sh`). | On a Nexar clip, total bytes differ by 1% (19.70 vs 19.92 MB) but encoding is 5x faster (76 s vs 15 s per 39 s clip). Only segment sizes enter the score and every method shares them, so no method gains. Low-complexity encoding is also closer to dashcam hardware encoders. | none (no results existed) |
