# ingest/: the cloud side (Go)

Receives clip uploads from vehicles. The protocol is in `docs/UPLOAD.md` section 1.

| Endpoint | |
|---|---|
| `GET /healthz` | status and version |
| `POST /v1/uploads` | create an upload `{id, length, meta}` (id = SHA-256 of the clip), or get the existing one |
| `HEAD /v1/uploads/{id}` | `Upload-Offset`, `Upload-Length`, `Upload-Complete` |
| `PATCH /v1/uploads/{id}` | append one chunk at `Upload-Offset`, checked by `Upload-Checksum: sha256 <base64>` |
| `GET /v1/config` | the latest edge config `{version, clip_threshold}` (ETag = version; S3 + Postgres mode) |
| `GET /v1/alerts?after=ID` | alerts after an id, in order |
| `GET /v1/alerts/stream` | new alerts as Server-Sent Events (`Last-Event-ID` or `?after=` to resume) |
| `GET /v1/clips?filter=&before=&limit=` | the dashboard's inbox: clips newest first with verdicts (`docs/DASHBOARD.md`) |
| `GET /v1/clips/{id}` | one clip: meta, events, tracks, verification, alerts |
| `GET /v1/clips/{id}/video` | `302` to a presigned S3 URL for the blurred clip |
| `GET /v1/clips/{id}/dets` | the verifier's detections (JSON lines) for the player's overlays |
| `GET /v1/clips/{id}/report` | the incident report: template sentences, each from one row, with its facts (`docs/SEARCH.md` 3) |
| `GET /v1/search?event=&class=&tod=&status=&vehicle=&bbox=&before=&limit=` | faceted search: clips, facet counts, map points (`docs/SEARCH.md` 2) |
| `GET /healthz` | `{"status": "ok"}`; the dashboard falls back to its demo snapshot without it |

A chunk is stored whole or not at all: the body is read and checked in full before anything is
written, the offset advances only once the chunk is durable, and a finished upload must hash to its
id. How uploads are stored, the schema and the S10 gate: `docs/INGEST.md`.

**Storage** is picked from the environment:

| Variable | |
|---|---|
| `WINNOW_DATABASE_URL` | set: chunks and clips in S3, offsets, clips, events and track summaries in Postgres (migrations run at start-up). Unset: the local filesystem |
| `WINNOW_S3_ENDPOINT` | `host:port` (R2: `<account>.r2.cloudflarestorage.com`) |
| `WINNOW_S3_ACCESS_KEY`, `WINNOW_S3_SECRET_KEY` | S3 credentials |
| `WINNOW_S3_BUCKET` | default `winnow-clips`; created if missing |
| `WINNOW_S3_SECURE`, `WINNOW_S3_REGION` | `1` for https; region (R2: `auto`) |
| `WINNOW_CORS_ORIGINS` | comma-separated browser origins allowed to read the API (the dashboard host); none by default |
| `WINNOW_INGEST_DATA` | filesystem mode only: directory, default `data/` (`partial/` open uploads, `objects/<id>` finished) |
| `WINNOW_INGEST_ADDR` | listen address |

Against the local stack (`make stack-up`):

```
WINNOW_INGEST_ADDR=127.0.0.1:8080 WINNOW_DATABASE_URL=postgres://winnow:winnow-dev@127.0.0.1:5432/winnow \
  WINNOW_S3_ENDPOINT=127.0.0.1:8333 WINNOW_S3_ACCESS_KEY=winnow-dev WINNOW_S3_SECRET_KEY=winnow-dev-secret go run ./cmd/ingest
```

**Verifier** (`cmd/verifier`, `docs/VERIFIER.md`): takes verification jobs from Postgres, runs
`winnow_edge replay` on each clip with a larger detector, and records the verdict, a confirmed alert
or a hard example. Same environment as the service:

```
go run ./cmd/verifier -edge ../edge/build-rel/winnow_edge -model verifier.onnx [-once]
```

`cmd/winnowctl` reads the same variables: `objects` lists objects with their SHA-256, `rows` dumps the
tables as JSON (both used by the gates), `feedback [-publish]` runs the feedback rule, and
`config-publish -threshold X -reason R` publishes an edge config by hand, and `export-snapshot -out DIR
[-limit N]` writes the dashboard's static snapshot (clips, videos, detections, reports, the search
index and the API's answers to the equivalence grid; `docs/SEARCH.md` 6).

**Trace replayer** (`cmd/tracereplay`, `internal/netem`): a TCP proxy that passes upload bytes at a
network trace's rate (a CSV `t_s,kbps` from `eval/winnow_eval/nettrace.py`), shared by all connections
like one radio link, and cuts connections after 5 s in a dead zone. `-speed` replays faster than real
time.

```
go run ./cmd/tracereplay -listen 127.0.0.1:9090 -upstream 127.0.0.1:8080 -trace trace.csv -speed 2
```

Tests: `go test -race ./...`. The S3 + Postgres tests (`internal/upload` `TestCloud*` and
`internal/verify`) run only with the stack up: `WINNOW_TEST_PG=postgres://winnow:winnow-dev@127.0.0.1:5432/winnow WINNOW_TEST_S3=127.0.0.1:8333`
(each test gets its own schema and bucket); CI's stack job runs them.
