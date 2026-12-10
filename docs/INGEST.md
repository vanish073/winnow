# Ingest: storage, schema and the S10 gate

Written on 2026-12-07 at the start of S10, before the code. Deploy is Plan B (PLAN D13): the Go
service runs on Render's free tier, whose disk is wiped on every restart and which sleeps after
15 min idle; Postgres is Neon; clips live in Cloudflare R2. Locally and in CI the same code talks to
Postgres/PostGIS and SeaweedFS (`infra/docker-compose.yml`). The upload protocol is unchanged from
`docs/UPLOAD.md` section 1.

## 1. Where an upload lives

Nothing durable is kept on the service's disk.

- **Chunks:** each accepted chunk is written to S3 at `chunks/<id>/<offset 16 digits>` *before* the
  database records it. The key is deterministic, so a retried chunk overwrites the same object.
- **Offsets:** table `uploads` holds each upload's length and offset; `upload_chunks` one row per
  chunk. A PATCH locks the upload's row (`SELECT ... FOR UPDATE`), checks the offset, writes the
  chunk to S3, then inserts the chunk row and advances the offset in the same transaction. Two
  requests for the same offset can't both succeed; a crash before the commit leaves only an object
  the next attempt overwrites.
- **Finishing:** when the offset reaches the length, the server streams the chunks in order into one
  S3 object `clips/<id>.mp4` (multipart upload, 8 MiB parts), hashing as it goes. The hash must equal
  the id. Then, in one transaction: the upload is marked complete and the clip, its events and its
  track summaries are inserted (`ON CONFLICT DO NOTHING`). The chunk objects are deleted afterwards
  (a leftover chunk is harmless; a sweep can remove chunks of complete uploads).
- **Crash while finishing:** an upload whose offset equals its length but which is not complete is
  finished again on the next HEAD, PATCH or create for it. Every step is repeatable: the final key is
  deterministic and every insert is idempotent.

The filesystem store from S9 stays for tests and quick local runs: the service uses it when
`WINNOW_DATABASE_URL` is unset (`ingest/README.md` lists the variables).

## 2. What the server records

Clip metadata travels in the create request's `meta` (version 1), written by the edge when it queues
a clip:

```
{"v": 1, "vehicle": "...", "drive": "...",
 "clip": {"start": s, "end": s, "triggers": [s, ...], "value": peak_risk, "button": false},
 "events": [{"type", "track", "class", "start", "end", "peak_t", "peak"}, ...],
 "tracks": [{"track", "class", "first", "last", "frames", "max_risk"}, ...]}
```

Times are media seconds of the drive. Events are the risk events (`edge/include/winnow/risk.hpp`)
that overlap the clip; tracks are the confirmed tracks seen in it.

From S13 the meta may also carry where and when (still version 1: the fields are additive, and
`docs/SEARCH.md` section 1 has the rules):

```
 "recorded_at": "2026-11-20T08:17:12.400+05:30",
 "location": {"lat": 12.97, "lon": 77.64}, "location_source": "gps" | "illustrative"
```

`recorded_at` comes from `--start-time`; `location` from `--gps`, at the clip's first trigger, and is
never extrapolated. Without those inputs the fields are absent.

Tables (migrations in `ingest/internal/db/migrations`, applied in order at start-up):

| Table | One row per | Key |
|---|---|---|
| `uploads` | upload (id = SHA-256 of the clip) | `id` |
| `upload_chunks` | accepted chunk | `(upload_id, offset)` |
| `clips` | finished clip: vehicle, drive, media window, value, object key, bytes | `id` (= upload id) |
| `events` | risk event overlapping a clip | `(clip_id, idx)` |
| `track_summaries` | track seen in a clip | `(clip_id, track)` |

`clips` also holds `recorded_at`, `recorded_offset_min`, `local_hour`, `location` (PostGIS
`geography(Point)`) and `location_illustrative` (migration `004_search.sql`), for search
(`docs/SEARCH.md` section 2).

## 3. The edge side

`winnow_edge replay --clips DIR --upload-db PATH` queues every finished (blurred) clip with its value
(the peak frame risk inside the clip), button flag and meta. `--vehicle-id` names the vehicle and
`--button-at T` presses the driver's button at media time T. The drive name is the video's file
name without its extension. The uploader sends the meta with create; queues from S9 get the new
column when opened.

## 4. S10 gate

From `PLAN.md`: *integration test: edge -> ingest over a replayed trace.* All must hold, run against
the local stack (Postgres/PostGIS and SeaweedFS in Docker):

1. **End to end.** `winnow_edge replay` cuts and blurs clips from a drive and queues them; the real
   uploader sends them through the trace replayer to the ingest service (S3 + Postgres mode). Every
   clip the edge wrote is in S3 exactly once and byte-identical, with one `clips` row each, and its
   `events` and `track_summaries` rows equal what the edge put in the clip's meta.
2. **Idempotent under repeats.** Running the uploader again, re-adding the same clips, and replaying a
   chunk that was already accepted change nothing: same rows, same objects.
3. **The server survives kill -9.** The ingest service is killed with SIGKILL at least 10 times at
   random moments during the uploads and restarted each time; the end state is the same as in 1, with
   no upload left open.

   *Added after the first trial (2026-12-07), before the recorded run:* in trial 1 all 10 random kills
   landed while the service was reading a chunk body (the client logged PATCHes cut after 128-192 KiB
   of 256 KiB). The two short windows that matter most, between a chunk's S3 write and its commit, and
   between the finished clip's S3 write and its record, were never hit. So the service can also kill
   itself there: `WINNOW_INGEST_CRASH=chunk_put:P,final_put:P` arms a hook that sends SIGKILL to its
   own process at that point with probability P (refused unless the S3 + Postgres store is in use,
   and logged at start-up). The gate runs with `chunk_put:0.03,final_put:0.6` and requires at least
   one self-kill in each window, on top of the 10 random kills.

Go tests (run in CI against the stack) cover, one by one: creating twice, the same chunk twice, two
concurrent requests for the same offset, a crash between the S3 write and the commit, a crash while
finishing, and content that doesn't match its id.
