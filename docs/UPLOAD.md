# Uploads: protocol, scheduler and the S9 gate

Written on 2026-12-07, at the start of S9, before any of it was built or run. Decisions D11, D12
and D16 in `PLAN.md`.

## 1. Protocol (D11, tus-style)

Shared by the edge client (`edge/`) and the ingest service (`ingest/`).

- **Upload id = lowercase hex SHA-256 of the clip file.** The same clip always has the same id, so
  one clip can never become two stored objects, however often the client retries or restarts.
- `POST /v1/uploads` with JSON `{"id", "length", "meta": {...}}` creates the upload, or returns the
  existing one: `201` (new) or `200` (exists), body `{"offset": n, "length": L, "complete": bool}`.
  Creating twice is harmless.
- `HEAD /v1/uploads/{id}`: headers `Upload-Offset` and `Upload-Length`; `404` if unknown.
- `PATCH /v1/uploads/{id}` with `Upload-Offset: n`, `Upload-Checksum: sha256 <base64 of the chunk's
  SHA-256>`, `Content-Type: application/offset+octet-stream` and the chunk as the body.
  - `n` is not the server's offset: `409`, with the server's `Upload-Offset`. Nothing is written.
  - The body arrives incomplete (connection cut) or doesn't match the checksum (`460`): nothing is
    written. **A chunk is stored whole or not at all.**
  - Otherwise the chunk is appended and synced to disk, then the offset advances: `204` with the new
    `Upload-Offset`. When the offset reaches the length, the server hashes the whole file. It must
    equal the id (`204`, upload complete); if not, the upload is deleted and `422` returned, and the
    client starts it again.
- The client never trusts its own idea of the offset after a failure: it asks with `HEAD` (or the
  `409` tells it) and continues from the server's offset.

## 2. Scheduler (D12)

Runs on the edge. It decides which clips are uploaded within a byte budget per day (the data plan),
and in which order.

- **Value and size.** A clip's value `v` is its peak frame risk; its size `w` is the blurred file's
  bytes plus the estimated protocol overhead. Value density `d = v / w`.
- **Admission: online knapsack threshold** (Zhou, Chakrabarty and Lukose, WINE 2008). With `z` the
  fraction of the day's non-reserved budget committed (wire bytes sent today plus an upper bound on
  the wire bytes admitted clips still need), a normal clip is admitted when `d >= psi(z)` and it fits
  in the non-reserved budget. `psi(z) = L` for `z <= 1 / (1 + ln(U/L))`,
  and `(U e / L)^z (L / e)` above, where `[L, U]` bounds the densities. With arrivals in any order,
  this gets at least `1 / (1 + ln(U/L))` of the best possible value in hindsight.
- **Time left.** When spending is behind the day's schedule (`z < t / T`, `t` the time into the
  day's driving window `T`), the threshold uses `z - (t/T - z)` in place of `z`, so it admits more
  while budget would otherwise go unused. Never below `L`.
- **Severity lane.** A clip is severe when the driver pressed the button or its peak risk is at
  least `severity_risk` (default 0.8; not tuned). Severe clips skip the threshold and go to the head
  of the upload queue. A reserve can only be used by severe clips: 10% of the budget, but never less
  than one clip (12 MiB) nor more than the budget (S16, section 6; bug 61).
- **Hard cap: never over budget.** The ledger counts wire bytes: every byte handed to the network,
  including headers and chunks that were cut off and must be sent again. Before each chunk is
  sent, the client checks that `sent_today + chunk + headers <= budget`; if not, it waits for the
  next day. This holds whatever the scheduler admitted, so the cap doesn't depend on any estimate.
- **Order.** Severe clips first (oldest first), then admitted clips by density, highest first.
- **Persistence (D16).** SQLite on the edge: queue, admitted state, ledger per day. The server's
  offset is the truth for how much of a clip is uploaded; the local copy is only a hint.

## 3. Network traces

- **Own logs** (`tools/netlog/netlog.sh`: upload throughput every 15 s, failures = dead zones) are
  the target. None recorded yet.
- **Until then: published traces, labelled proxy.** D. Raca, D. Leahy, C. J. Sreenan and
  J. J. Quinlan, "Beyond Throughput, The Next Generation: A 5G Dataset with Channel and Context
  Metrics", ACM MMSys 2020 (github.com/uccmisl/5Gdataset, GPL-3.0). 16 driving traces with
  continuous file downloads in Cork, Ireland, at one sample per second (5G, LTE and 3G).
  - They measure **downlink** throughput. There is no uplink capacity in them. The replayer uses
    each trace's shape (when the link is good, weak or dead), scaled so its median during downloads
    equals a stated uplink rate. Results are reported for each stated rate.
  - Seconds in idle state (between downloads) carry the last measured value forward.
  - A downlink of 0 during a download is a dead zone: connections stall and are cut.
  - The data is not committed; it is downloaded to `/mnt/d/winnow-data/nettrace` and checked by SHA-256.
- **Replayer.** A TCP proxy between client and server that passes bytes at the trace's rate (a
  token bucket refilled every 100 ms) and holds or cuts connections in dead zones. Replay can run
  faster than real time, with every time in the trace divided by the same factor.

## 4. S9 gate

From `PLAN.md`: *simulated run: never over budget, severity jumps the queue, kill -9 mid-upload
resumes without a duplicate.* Concretely, all must hold:

1. **Never over budget.** In the scheduler simulation (the real scheduler code, link from the traces,
   days of clip arrivals) over every trace, seed and budget, no day's wire bytes exceed its budget.
   Checked at every chunk, not only at the end of the day.
2. **Severity jumps the queue.** In the same runs, a severe clip that arrives while normal clips are
   waiting starts uploading before any of them starts after it arrives, and none is refused while
   its budget (reserve included) has room.
3. **kill -9 resumes without a duplicate.** The real client uploads clips to the real server through
   the replayer. It is killed with SIGKILL in the middle of a chunk, at least 20 times at random
   moments, and restarted each time. At the end, the server holds each clip exactly once,
   byte-identical (SHA-256), with no upload left open. Wire bytes stay within one chunk plus headers
   per kill of the clip bytes.

Reported as well, not part of the pass: value uploaded against the offline optimum (a knapsack per
day solved exactly with full hindsight), wire bytes against clip bytes, and time from a severe clip's
trigger to its upload finishing.

## 5. Simulation protocol (written before the first simulated day)

- **Days.** Each simulated day drives all 16 proxy traces in a random order (about 7.8 h). Three days
  per run, so unfinished clips carry over and the ledger resets. The link is down between days.
- **Clips.** Values and sizes come from Winnow on the **Nexar tune split** (never test): the rising
  triggers at the S7 operating threshold (0.393624), each clip `[t - 15 s, t + 5 s]` within its video
  plus one GOP, overlapping clips of a video merged; value = the peak frame risk in the clip; size =
  duration x 4 Mbit/s (the blur encoder's rate). Arrivals: Poisson at a stated rate per driving hour,
  each arrival a random clip from that pool. Nexar tune is half crashes, so its own trigger rate says
  nothing about an ordinary day; the rate is a parameter. Plus 2 driver button presses per day at
  random times (severe by definition).
- **Density bounds** `[L, U]`: the lowest and highest density in the tune pool.
- **Grid:** uplink median {1, 3} Mbit/s x budget {100, 500} MiB per day x arrivals {6, 30} per hour x
  seeds 0-9: 80 runs, 240 days. Link: RTT 100 ms, cut after 5 s of dead, retry after 1 s, chunks of
  256 KiB, 2 KiB of headers per request (upper bound).
- **Pass (gate 1 and 2):** in every run, no request's booking takes the day past its budget; after
  each admitted severe clip, the next request is for a severe clip; a severe clip is refused only
  when its wire estimate didn't fit in the whole budget.
- **Reported:** per grid cell, the value uploaded per day as a fraction of the offline optimum (a 0/1
  knapsack per day over that day's arrivals with the whole budget, solved exactly with hindsight and
  ignoring the link, so an upper bound), the same for a greedy first-come scheduler (the same code
  with `L = U`, which admits whatever fits), budget used, severe clips' time from arrival to upload,
  and clips left queued at the end.

## 6. S16: a reserve of at least one clip (bug 61; written before any run)

**Change.** The reserve severe clips may use becomes
`reserve_bytes = min(budget, max(reserve x budget, reserve_min))`, with `reserve` still 0.10 and a
new `reserve_min` of **12 MiB** by default (`--reserve-min-mib`). One clip is pre 15 s + post 5 s +
about one GOP = 21 s at the blur encoder's 4 Mbit/s: 10.0 MiB nominal, 10.4-11.0 MB measured in S8,
plus about 0.1 MiB of wire overhead. 12 MiB holds that with room for encoder overshoot; it is also the
reserve the M4 run used (`--reserve 0.15` at 80 MiB, `docs/VERIFIER.md`). Chosen from the clip size,
not from any simulation result. Normal clips are admitted only within `budget - reserve_bytes`; when
that is 0 or less, no normal clip is admitted. Above 120 MiB a day nothing changes (10% is already
at least 12 MiB).

**New check (gate 2b): normal clips never take a severe clip's room.** The simulation logs, for
each offer, the wire bytes committed to severe clips (sent today for severe clips, plus the wire
estimate of what queued severe clips still need) and the reserve. A severe clip may be refused only
when `committed_severe + need > max(reserve_bytes, 12 MiB)`, i.e. when severe clips alone have used
the room the reserve must hold (or the clip is bigger than that). The 12 MiB is the requirement (one
clip), fixed here, not read from the scheduler under test. Gates 1 and 2 (section 5) still apply
unchanged.

*Amended 2026-12-17, before the runs were repeated (bug 87):* the first version of gate 2b compared
with `reserve_bytes` alone. Run 3 (the old rule) then passed every gate, because under the old rule
every clip is bigger than the 2.5 MiB reserve and so every refusal was excused. All three runs were
made again with the amended check; the first results are kept in the work folder only.

**Runs** (the real scheduler in `winnow_edge upload-sim`, the section 5 pool, traces, link options
and seeds; the Nexar tune split only):
1. **The S9 grid**, unchanged, with the new default. Pass: gates 1, 2 and 2b in all 160 runs (80
   per policy). Reported against S9 per cell: value against the optimum and budget used. Only the
   100 MiB cells can change (their reserve goes from 10 to 12 MiB).
2. **Small budgets**, where bug 61 lives: the same grid with budgets {25, 50} MiB in place of
   {100, 500} (the S11 shakedown used 25). Pass: gates 1, 2 and 2b in all 160 runs.
3. **The check, against the old behaviour**: run 2 again with `--reserve-min-mib 0`. Expected:
   gate 2b fails in some runs at 25 MiB (its reserve is 2.5 MiB, smaller than every clip). If it does
   not fail, the check cannot see bug 61, and that is reported instead of a pass.

If gate 2b fails in run 1 or 2, the cause is found and written in `docs/BUGS.md` before anything is
changed; a known way it could fail is resent bytes (chunks cut off by the link), which the ledger
books against the day but the admission estimate does not include. No parameter is tuned on these
runs. Results go to `eval/results/upload-sim-s16.json` (run 1) and `upload-sim-s16-small.json`
(runs 2 and 3); the S9 file `upload-sim.json` stays as it is.

**Results (2026-12-17, with the amended gate 2b).** `winnow_edge` built from this branch; the
section 5 pool (42 clips from Nexar tune), traces, link options and seeds.

1. **The S9 grid: pass.** Gates 1, 2 and 2b hold in all 160 runs (`eval/results/upload-sim-s16.json`).
   Only the 100 MiB cells changed, as expected; the 500 MiB cells are identical to S9.

   | Uplink, budget, arrivals/h | Value / optimum, S9 | S16 | Budget used, S9 | S16 |
   |---|---|---|---|---|
   | 1 and 3 Mbit/s, 100 MiB, 6 | 0.781 | 0.778 | 0.94 | 0.94 |
   | 1 and 3 Mbit/s, 100 MiB, 30 | 0.708 | 0.706 | 0.94 | 0.93 |
   | 1 Mbit/s, 500 MiB, 6 / 30 | 0.900 / 0.828 | 0.900 / 0.828 | 0.84 / 0.99 | 0.84 / 0.99 |
   | 3 Mbit/s, 500 MiB, 6 / 30 | 0.901 / 0.829 | 0.901 / 0.829 | 0.84 / 0.99 | 0.84 / 0.99 |

2. **Small budgets: pass.** Gates 1, 2 and 2b hold in all 160 runs.
3. **The old rule: gate 2b fails in 144 of 160 runs**, and no other gate fails, so the check sees
   bug 61 (`eval/results/upload-sim-s16-small.json` holds runs 2 and 3). The two uplinks give the
   same counts to within one clip; 1 Mbit/s shown, Winnow's policy:

   | Budget, arrivals/h | Severe clips admitted, old rule | With the 12 MiB minimum | Value / optimum, old | new | Runs failing 2b, old rule (both policies) |
   |---|---|---|---|---|---|
   | 25 MiB, 6 | 11 of 250 | 37 | 0.732 | 0.823 | 20 of 20 |
   | 25 MiB, 30 | 6 of 924 | 33 | 0.654 | 0.784 | 20 of 20 |
   | 50 MiB, 6 | 30 of 250 | 49 | 0.692 | 0.727 | 17 of 20 |
   | 50 MiB, 30 | 32 of 924 | 49 | 0.662 | 0.688 | 15 of 20 |

**What the reserve does not do.** It holds room for about one severe clip a day on top of what
normal clips leave. At high arrival rates most severe clips still do not fit any small budget: at
100 MiB and 30 arrivals an hour, 69 of 924 severe clips were admitted (about 31 a day are offered, at
10 MiB each, against 100 MiB). That is the budget, not the scheduler; gate 2 confirms each refusal
was for lack of room in the whole budget.
