# ingest/: the cloud side (Go)

Receives clip uploads from vehicles. The protocol is in `docs/UPLOAD.md` section 1.

| Endpoint | |
|---|---|
| `GET /healthz` | status and version |
| `POST /v1/uploads` | create an upload `{id, length, meta}` (id = SHA-256 of the clip), or get the existing one |
| `HEAD /v1/uploads/{id}` | `Upload-Offset`, `Upload-Length`, `Upload-Complete` |
| `PATCH /v1/uploads/{id}` | append one chunk at `Upload-Offset`, checked by `Upload-Checksum: sha256 <base64>` |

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
| `WINNOW_INGEST_DATA` | filesystem mode only: directory, default `data/` (`partial/` open uploads, `objects/<id>` finished) |
| `WINNOW_INGEST_ADDR` | listen address |

Against the local stack (`make stack-up`):

```
WINNOW_INGEST_ADDR=127.0.0.1:8080 WINNOW_DATABASE_URL=postgres://winnow:winnow-dev@127.0.0.1:5432/winnow \
  WINNOW_S3_ENDPOINT=127.0.0.1:8333 WINNOW_S3_ACCESS_KEY=winnow-dev WINNOW_S3_SECRET_KEY=winnow-dev-secret go run ./cmd/ingest
```

`cmd/winnowctl` reads the same variables: `objects` lists objects with their SHA-256, `rows` dumps the
tables as JSON (both used by the S10 gate).

**Trace replayer** (`cmd/tracereplay`, `internal/netem`): a TCP proxy that passes upload bytes at a
network trace's rate (a CSV `t_s,kbps` from `eval/winnow_eval/nettrace.py`), shared by all connections
like one radio link, and cuts connections after 5 s in a dead zone. `-speed` replays faster than real
time.

```
go run ./cmd/tracereplay -listen 127.0.0.1:9090 -upstream 127.0.0.1:8080 -trace trace.csv -speed 2
```

Tests: `go test -race ./...`. The S3 + Postgres store's tests (`TestCloud*`) run only with the stack
up: `WINNOW_TEST_PG=postgres://winnow:winnow-dev@127.0.0.1:5432/winnow WINNOW_TEST_S3=127.0.0.1:8333`
(each test gets its own schema and bucket); CI's stack job runs them.
