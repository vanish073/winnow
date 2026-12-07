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
  of the upload queue. A reserve (default 10% of the budget) can only be used by severe clips.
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
