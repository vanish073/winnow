# ingest/: the cloud side (Go)

Receives clip uploads from vehicles. The protocol is in `docs/UPLOAD.md` section 1.

| Endpoint | |
|---|---|
| `GET /healthz` | status and version |
| `POST /v1/uploads` | create an upload `{id, length, meta}` (id = SHA-256 of the clip), or get the existing one |
| `HEAD /v1/uploads/{id}` | `Upload-Offset`, `Upload-Length`, `Upload-Complete` |
| `PATCH /v1/uploads/{id}` | append one chunk at `Upload-Offset`, checked by `Upload-Checksum: sha256 <base64>` |

A chunk is stored whole or not at all: the body is read and checked in full before anything is
written, the offset advances only after the bytes are synced, and a finished upload must hash to its
id. Until S10 moves them to S3 and Postgres, uploads live on the local filesystem
(`WINNOW_INGEST_DATA`, default `data/`): `partial/` for open uploads, `objects/<id>` for finished ones.

```
WINNOW_INGEST_ADDR=127.0.0.1:8080 WINNOW_INGEST_DATA=/tmp/winnow-ingest go run ./cmd/ingest
```

**Trace replayer** (`cmd/tracereplay`, `internal/netem`): a TCP proxy that passes upload bytes at a
network trace's rate (a CSV `t_s,kbps` from `eval/winnow_eval/nettrace.py`), shared by all connections
like one radio link, and cuts connections after 5 s in a dead zone. `-speed` replays faster than real
time.

```
go run ./cmd/tracereplay -listen 127.0.0.1:9090 -upstream 127.0.0.1:8080 -trace trace.csv -speed 2
```

Tests: `go test -race ./...`.
