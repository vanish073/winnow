---
pretty_name: Winnow bytes-vs-recall benchmark (Nexar)
license: other
license_name: mixed-cc-by-4.0-and-nexar-open-data-license
license_link: https://huggingface.co/datasets/vmreality/winnow-benchmark/blob/main/LICENSE-NEXAR
tags:
  - dashcam
  - autonomous-driving
  - collision
  - near-miss
  - edge-ai
  - benchmark
size_categories:
  - 1K<n<10K
---

# Winnow bytes-vs-recall benchmark

How many safety events does a dashcam system capture for the share of video bytes it uploads? This
dataset holds what is needed to score that on the public **Nexar collision prediction** dataset, plus
the results of [Winnow](https://github.com/vanish073/winnow) and three baselines.

It contains **no Nexar video** apart from thirty blurred demo clips (`demo/`, also seen in `video/`). Get the clips themselves
from Nexar's dataset on Hugging Face
([empiricearth/nexar_collision_prediction](https://huggingface.co/datasets/empiricearth/nexar_collision_prediction)).

## The metric

A clip upload captures an event if the uploaded seconds cover the event's whole window. Recall@B is
the share of events captured when at most a fraction B of all video bytes is uploaded. Bytes are those
of a fixed reference encoding (1 s GOP, H.264 High), so every method pays the same price per second.
The full definitions are in `spec/SPEC.md` (version 1.2), frozen before any result.

## Files

| Path | What |
|---|---|
| `splits/nexar.csv` | Each clip's split: `tune` (459, used for every choice) or `test` (1,041, scored once) |
| `events/nexar.csv` | The window `[t_start, t_end]` of every positive clip, in seconds: from Nexar's `time_of_alert` to `time_of_event` (spec section 2) |
| `drives/*.json` | **Synthetic** continuous drives (spec section 11): Nexar clips laid end to end at about 1 or 4 events per hour. Each drive's clip order, the seed and the rate |
| `results/*.json`, `*.md` | Every curve: each method's operating points, Recall@1/2/5/10%, AUC@10%, bootstrap intervals; for the synthetic drives, false alarms per vehicle-day |
| `results/TEST_RUNS.md` | The log of every run on a test split (each made once) |
| `figures/` | The curves, light and dark |
| `demo/` | The Winnow dashboard's demo snapshot: 30 Nexar `tune` clips, faces and plates blurred on the vehicle, with the verifier's detections and the exported metadata (positions are illustrative) |
| `video/walkthrough.mp4` | A 97-second captioned walkthrough of the dashboard in demo mode, showing clips from the same 30 |
| `SHA256SUMS` | Every file |

## Results (test split, Recall@5%: share of events captured with 5% of the bytes)

| Dataset | Winnow | Random windows | Frame differencing |
|---|---|---|---|
| Nexar test, 1,041 clips | **0.152** [0.130, 0.163] | 0.081 | 0.042 |
| Synthetic drives, ~1 event/h (105 drives) | **0.206** [0.170, 0.244] | 0.047 | 0.030 |
| Synthetic drives, ~4 events/h (23 drives) | **0.209** [0.180, 0.243] | 0.046 | 0.032 |

Read with care:
- Nexar clips are event-dense (about half hold an event) and cut with the event mid-clip, so the bytes
  axis is not realistic there. The synthetic drives fix the density but reuse 5.4 h of distinct
  negative footage, so their false-alarm rate (about 50 per 8-hour vehicle-day at Winnow's Recall@5%
  point) rests on little evidence.
- Winnow's absolute recall is low: its rules only see closing objects in a narrow corridor.
- The edge model was tuned on `tune` only; nothing was chosen on `test`.

## Licences

- **Our parts** (splits, synthetic-drive construction, results, figures, the spec): CC BY 4.0.
- **Parts derived from Nexar's dataset** (the event windows, the thirty demo clips and their metadata):
  Nexar Open Data License, in `LICENSE-NEXAR`. That licence permits redistribution with its notice and
  forbids resale, re-identification of people or vehicles, and use in harmful, deceptive or weapons
  systems. Those restrictions apply to anyone using this dataset.

Cite Nexar's dataset when you use the event windows or clips:

> Moura, Daniel C., and Zvitia, Orly. "Nexar Collison Dataset." Hugging Face, 2025,
> https://huggingface.co/datasets/nexar-ai/nexar_collision_prediction.

Copyright (c) 2025 Nexar Inc. for the Nexar-derived parts.
