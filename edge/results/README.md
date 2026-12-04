# Edge results

## S5 gate: a 10-minute drive in real time on one CPU (2026-12-04)

**Input.** `drive10m.mp4`: 17 Nexar *tune* negatives (no events) joined with stream copy. 616.6 s,
1280×720, 30 fps, 1 s GOPs, 18,498 frames. Only clips with exactly 30/1 fps and a 1/15360 time base
were used (docs/BUGS.md #28). It is a synthetic drive, labelled as such. It measures load, not recall.

**Box.** `winnow-edge` image, `docker run --cpus=1 --cpuset-cpus=2 --memory=1g --network none`, on
a laptop (i5-1235U under WSL 2, Docker 29.8.0). Model: `models/winnow_yolo11n_int8.onnx`, 1 ORT thread,
detector offered 5 frames per second. Raw summaries: `gate-2026-12-04.jsonl`.

**Gate:** plays in real time and logs fps, latency and drops. "Real time" here means the reader
(recording) is never more than 1 s behind the replay clock. **Passed** with the three-thread pipeline,
Stage 0 on and off, run back to back:

| | Stage 0 on | Stage 0 off (decode all) |
|---|---|---|
| Wall time for 616.6 s of media | 616.6 s | 617.4 s |
| Recording lag p99 / max | 3.7 / 525 ms | 3.5 / 331 ms |
| GOPs decoded | 217 of 626 (34.7%) | 626 of 626 |
| GOPs skipped for overrun | 0 | 0 |
| Frames offered → detected (dropped) | 1,071 → 1,061 (10, 0.9%) | 3,083 → 3,082 (1, 0.03%) |
| Detection rate | 1.72 frames/s | 5.00 frames/s |
| Decode per GOP p50 / p99 | 142 / 721 ms | 140 / 419 ms |
| Inference p50 / p90 / p99 | 48 / 106 / 310 ms | 48 / 97 / 192 ms |
| End-to-end (capture → boxes) p50 / p99 | 1,049 / 1,427 ms | 1,049 / 1,214 ms |
| CPU time (user + sys) | 92.1 s (14.9% of a core) | 236.7 s (38.4% of a core) |
| Peak memory | 122 MiB | 123 MiB |
| Background CPU before the run | 3% | 7% |

- **Stage 0 cut CPU by 61%** in this session (92.1 vs 236.7 s), by decoding 6,431 of 18,498 frames.
  On these event-free clips it decoded mostly because of its `max_skip` rule (200 GOPs), plus
  warm-up (5) and activity (12). Whether its skips cost recall is measured by the recall-vs-bytes
  evaluation, not here.
- **End-to-end latency is about 1 s by design.** A GOP's frames are known only when the GOP is
  complete, so each frame is handed to the detector one GOP after capture (`README.md`, Release delay).
  Inference itself takes about 50 ms.
- **The rare long stalls look like the host, not the work.** Inference p50 is 48 ms, but the worst frames
  took 0.3–1.2 s, which points to the host pausing the container (WSL can't see Windows host load). Absolute
  times are laptop numbers that drift between sessions (docs/BUGS.md #26); figures to quote will come
  from the cloud VM (S10). Compare only rows taken in the same session.

### First attempt: two threads (kept for the record)

The first gate runs used two threads: the reader also decoded. Both completed (wall time 616.6 and
617.5 s) but failed the gate: the reader fell up to 1.14 s behind with Stage 0 and 2.03 s without,
because a slow GOP decode held up packet reading. In a car that would delay recording itself. Fix:
decoding moved to its own thread behind a 2-GOP drop-oldest queue (docs/BUGS.md #30). These runs
were in a different session (inference p50 67 ms rather than 48), so their CPU and latency figures
can't be compared with the table above. They are in `gate-2026-12-04.jsonl` as `"pipeline":"two-thread"`.

### Reproduce

```
docker build -t winnow-edge edge
docker run --rm --network none --cpus=1 --cpuset-cpus=2 --memory=1g -v <dir>:/data winnow-edge replay \
  --video /data/drive10m.mp4 --model /models/winnow_yolo11n_int8.onnx --detect-fps 5 --log /data/gate.jsonl
# add --no-stage0 for the decode-all row
```
