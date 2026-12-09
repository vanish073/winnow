# Winnow web

The fleet manager's dashboard: an inbox of uploaded clips with the cloud verifier's verdicts, and a
clip player that draws the verifier's boxes in sync with the video, frame by frame. Design and API:
`docs/DASHBOARD.md`.

Angular 22 (standalone components, signals), Angular CDK, Tailwind v4. No UI kit: the design system
is in `src/styles/tokens.css` (OKLCH tokens, light and dark, WCAG AA checked by a unit test).

## Run

```
npm ci
npm start                          # http://localhost:4200, proxies /v1 to the ingest service on :8080
```

The ingest service must run in S3 + Postgres mode (`ingest/README.md`). Without a server, open any page
with `?snapshot=/path` to read a static snapshot with the API's shapes instead (`clips.json`,
`clips/<id>.json`, `clips/<id>.mp4`, `clips/<id>.dets.jsonl`).

## Player

- Overlays are redrawn from `requestVideoFrameCallback` with the presented frame's `mediaTime`; the
  sample shown is the latest at or before that frame, held until the next (docs/DASHBOARD.md 4).
- Keys (with the player focused): space or `k` play/pause, `,` and `.` one frame, arrows one second,
  Home and End.
- `1:1` shows the video at its own pixel size; `?size=native` opens it that way.

## Tests

```
npm test                           # unit tests (vitest): sync, geometry, detections, tokens, formats
npm run build && npm run e2e        # e2e, against the built app
```

The S12 gate (`e2e/sync.spec.ts`) needs its fixture, made through the real edge path:

```
cd ../eval && uv run python -m winnow_eval.make_sync_drive --out /mnt/d/winnow-data/synthetic/sync60s.mp4
uv run python -m winnow_eval.sync_fixture --edge ../edge/build-rel/winnow_edge \
  --model ../edge/models/winnow_yolo11n_int8.onnx \
  --face-model ../edge/models/face_detection_yunet_2023mar_dynamic.onnx \
  --plate-model <plate model> --drive /mnt/d/winnow-data/synthetic/sync60s.mp4 \
  --work <empty dir> --out ../web/e2e/.fixtures/sync
```

Screenshots of synthetic data are kept in `e2e/screens/`.
