# Winnow

**Dashcam AI that decides which seconds of video are worth sending.**

Winnow runs a small 8-bit object detector and tracker on the vehicle, uploads only the clips that
matter within a daily byte budget, and has a larger model in the cloud check them. It is judged by one
curve: the share of real safety events captured against the share of video bytes uploaded, compared with
honest baselines (upload everything, random, frame differencing, accelerometer trigger), on public datasets
and on new footage from Indian roads.

> Status: under construction. Results, the curve and the dataset will appear here as they are measured.

## Layout

| Path | What | Language |
|---|---|---|
| `edge/` | On-vehicle runtime: decode, detector, tracker, risk rules, ring buffer, upload scheduler | C++20 |
| `ingest/` | Cloud service for chunked, resumable uploads | Go |
| `ml/` | Detector fine-tuning, export and quantization (Colab notebooks) | Python |
| `eval/` | Evaluation spec, scoring, baselines, the curve | Python |
| `web/` | Fleet manager dashboard | TypeScript (Angular) |
| `infra/` | Local stack and deployment: PostgreSQL + PostGIS, S3-compatible storage (SeaweedFS) | Docker |
| `tools/` | Ride-recording helpers | Bash |
| `docs/` | Plan, data licences, bug log, recording guide | |

How results are measured is fixed in advance in [`eval/SPEC.md`](eval/SPEC.md).

## Quick start

Requires Docker, CMake ≥ 3.25, a C++20 compiler, Go, Node 24 and [uv](https://docs.astral.sh/uv/).

```bash
make test        # builds and tests every part, then starts the local stack
make stack-down  # stops the stack
```

## Licence

Code: AGPL-3.0 (see `LICENSE`). Third-party datasets keep their own terms: see
[`docs/DATA_LICENCES.md`](docs/DATA_LICENCES.md).
