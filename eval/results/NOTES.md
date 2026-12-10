# Reading the results

## nexar / tune (spec 1.1, first run, 2026-12-03)

**Frame differencing loses to random windows** (Recall@5%: 0.049 [0.022, 0.079] vs 0.082). This was checked, not assumed:

- The signal is real *within* a clip. In 143 of 225 event clips, the clip's single highest-motion moment falls where a [t−15 s, t+5 s] clip would capture the event. Around events, motion is 1.5× the clip median (median ratio), and above it in 89% of cases.
- It doesn't separate clips. Median peak motion is 28.4 in event clips and 27.7 in non-event clips, so one global threshold spends as many bytes on non-event clips as on event clips.
- Nexar favours random. Every event clip is cut so the event sits mid-clip (deciles of event time / clip length: 0.46 to 0.53). A random 20 s window on a 40 s clip almost always covers the middle. In a real drive, events are rare and unaligned, and that advantage disappears.

**Consequence:** pre-trimmed Nexar clips are a valid but generous test for random windows. The headline comparison must also be run on synthetic long drives (PLAN §2: Nexar negatives joined, with events at random positions), where event rarity is realistic. Both are reported; neither replaces the other.

## S7: Winnow's risk rules on nexar / tune (spec 1.1, 2026-12-07)

**How Winnow is scored.** Each tune clip (reference encoding) was replayed once through
`winnow_edge replay --speed 0 --no-stage0 --detect-fps 5` (`winnow_eval.run_edge`): no frame drops,
every GOP decoded, and each GOP line records what Stage 0 *would* have decided. `winnow_edge risk`
then re-runs the tracker and the risk rules on those logs for any setting, with or without the Stage-0
frames (a ctest shows the filtered log equals a real Stage-0 run exactly). The frame risk is the
highest score among active risk events; Winnow's knob is a threshold on it, and each trigger becomes
the common [t − 15 s, t + 5 s] clip (SPEC 5). Real-time replay drops ~0.5% of frames at 5 fps on one
CPU (M2), which this offline scoring does not model.

**Tuning protocol.** Objective fixed before searching: AUC@10% on tune. Two grid rounds, both
declared in `winnow_eval/tune_risk.py` before they ran; after round 2 the settings were frozen
whatever the result. Round 1 ran at commit 6873173; round 2 ran from that commit plus the round-2
code (proximity scaling, rising trigger), which was committed unchanged as 77e7343.

**Round 1** (384 settings, `nexar-tune-risk-grid-r1.json`): best AUC@10% 0.074, level with random
windows (0.067), Recall@5% 0.049. Per factor (best AUC@10% in each group):

| Factor | Values (best AUC@10%) |
|---|---|
| Stage 0 | off 0.0745, on 0.0659 |
| TTC | Kalman 0.0745, raw finite difference 0.0691 |
| ttc_critical | 0.5 s 0.0745, 1.5 s 0.0265 |
| corridor half width | 0.30 0.0745, 0.45 0.0635 |
| rules | closing_fast only 0.0745, all six 0.0736 |

Diagnosis of the round-1 best (tune only): the clip's highest risk separates event clips from
non-event clips poorly (rank AUC 0.58). Risk fires in 62% of event clips but also in 47% of non-event
clips, most likely ordinary closing in slow traffic, which TTC alone can't tell apart without ego
speed. When it fires on an event clip, the peak is at the event (median 0.3 s after `time_of_event`).

**Round 2** (72 settings, `nexar-tune-risk-grid-r2.json`): round-1 winners fixed; new factors aimed
at that diagnosis. Closing danger scaled by proximity (`closing_full_height`) was the large gain:
best AUC@10% with it off 0.093, with 0.6 0.121. A narrower corridor (0.20) helped; the trigger policy
barely mattered (rising 0.1212, re-trigger 0.1209). **Frozen setting:** Kalman TTC, ttc_safe 4 s,
ttc_critical 0.5 s, min height 0.08, closing danger × min(1, height / 0.6), corridor half width 0.20,
two enter frames, only closing_fast raises the risk (other rules run and log events with weight 0),
Stage 0 off, rising-edge trigger. These are now the defaults in `edge/include/winnow/risk.hpp` (a
ctest locks them) and `winnow.py`; with them the binary reproduces the round-2 best exactly.

Two winners sit at the edge of their grid (corridor 0.20, proximity 0.6), so the optimum may lie
beyond; that was left unexplored on purpose (frozen after round 2). With 456 settings tried on one
split, the tune numbers are optimistic; the test split gives the unbiased number.

**Result on tune** (`nexar-tune.md`): Winnow Recall@5% 0.138 [0.105, 0.160], AUC@10% 0.121
[0.096, 0.141]; random 0.082 / 0.067, frame differencing 0.049 / 0.042. Winnow's curve stops at
9.5% of the bytes (recall 0.20): with the rules frozen, lowering the threshold to 0 adds nothing
beyond the clips where an event was active.

**Kalman vs raw TTC** (the brief's question), tune only, everything else held equal:

| Settings | Kalman TTC | Raw finite-difference TTC |
|---|---|---|
| Frozen (round-2) settings: AUC@10% / Recall@5% | 0.121 / 0.138 | 0.105 / 0.107 |
| Round-1 best settings: AUC@10% / Recall@5% | 0.0745 / 0.049 | 0.0578 / 0.053 |
| Round-1 grid, mean AUC@10% over its 192 settings | 0.0279 | 0.0215 |

The raw TTC's own best in round 1 was 0.0691 (at ttc_safe 6, all rules). Smoothing helps, by a
modest margin; no confidence interval was computed for the difference.

**Stage 0 costs recall here.** Skipping up to two GOPs in three breaks tracks (TTC needs three matched
frames) exactly where risk builds. Stage 0 is now off by default (`--stage0` turns it on); the
real-time check without it is in `edge/results/README.md`.

## S7: Winnow on nexar / test (spec 1.1, 2026-12-07, the one logged run)

The first test-split run of the project (`TEST_RUNS.md`, commit 0daa966). Everything was fixed on tune
before it: the rule settings (edge defaults), Stage 0 off, the rising trigger, and both threshold
grids (frame differencing and Winnow) taken from `nexar-tune.json`. The 1,041 test clips were replayed
with the same binary, model and arguments as the tune clips (the two `manifest.json` files are equal
apart from the split).

| Method | Recall@1% | Recall@2% | Recall@5% | Recall@10% | AUC@10% |
|---|---|---|---|---|---|
| random (100 seeds) | 0.017 | 0.033 | 0.081 [0.063, 0.099] | 0.161 | 0.066 |
| frame differencing | 0.010 | 0.010 | 0.042 [0.026, 0.059] | 0.103 | 0.042 [0.029, 0.053] |
| **Winnow** | 0.023 | 0.059 | **0.152 [0.130, 0.163]** | 0.206 | **0.130 [0.116, 0.142]** |

**Verdict (SPEC 10): Winnow beats both baselines on Nexar test.** Its Recall@5% is higher and its
interval does not overlap random's or frame differencing's. In words: with 5% of the bytes, Winnow's
clips contain 15% of the collision and near-miss moments; random 20-second windows get 8%.

Read with care:
- Absolute recall is low. At its loosest threshold (any active closing event) Winnow uploads 8.3%
  of the bytes and still misses 79% of the events; its Recall@10% is that point. The rules see
  only closing objects in a narrow corridor; most Nexar events don't look like that to them.
- The test numbers are a little higher than tune's (0.152 vs 0.138 Recall@5%), inside tune's interval;
  nothing was chosen on test, so this is sampling noise, not tuning.
- Offline scoring: the clips were replayed with `--speed 0`, so no frames were dropped. On one CPU in
  real time about 0.5% of frames are dropped (M2), which this number doesn't include.
- Random's interval is over seeds (as in every run so far); the others are bootstrap over videos.

## S14: synthetic continuous drives, tune (spec 1.2, 2026-12-09 and 2026-12-10)

Pipeline checks only: the rules and both threshold grids were fixed on Nexar tune in S7, so these
numbers carry tune's optimism. Files: `nexar-cont1-tune.*`, `nexar-cont4-tune.*`.

| Dataset | Drives | Events per hour | Winnow Recall@5% | Random | Frame differencing |
|---|---|---|---|---|---|
| nexar-cont1 | 112 (273.1 h) | 0.82 | 0.183 [0.134, 0.237] | 0.047 | 0.054 |
| nexar-cont4 | 22 (55.6 h) | 3.96 | 0.186 [0.141, 0.232] | 0.045 | 0.045 |

The achieved rate on cont1 is 0.82, not 1, because a drive holds a whole number of positives (2 over
2.42 h of negatives).

**Approximation check** (`nexar-cont4-tune-approx-check.json`, tune only, `docs/EVALUATION.md` section
2). Drive 0 was also written as one 2.1 h video and replayed once. 35 of its 244 clips could not be
joined (different stream settings) and are left out of both sides. Triggers matched within 1 s:

| Threshold (grid quantile) | Virtual triggers with a real match | Real triggers with a virtual match |
|---|---|---|
| 0.276 (25%) | 14 of 19 | 14 of 25 |
| 0.371 (50%) | 5 of 7 | 5 of 11 |
| 0.616 (75%) | 2 of 2 | 2 of 5 |

The agreement is only moderate. A look at the cause afterwards (not in the protocol) found that the
joins are not it: no unmatched trigger is near one. The detector runs on every sixth frame, and in the
joined video that pattern starts 0-167 ms off the per-clip one. In the 41 clips where the two are in
step, all 7,055 analysed frames have the same risk and every trigger matches; every mismatch is in the
168 clips that are out of step. So:
- SPEC 11's construction does what it says. The test runs use it as written.
- **Winnow's risk score is sensitive to which frames the detector sees.** A shift of at most 167 ms
  adds or removes whole triggers. This applies to the S7 Nexar numbers too: they are one draw of the
  sampling phase, and the bootstrap over videos does not include that variation.
- In this one drive the real replay triggered more often (25, 11 and 5 against 19, 7 and 2). The
  counts are too small to say it always would, but false alarms per vehicle-day on virtual drives may
  be somewhat low.

## S14: synthetic continuous drives, test (spec 1.2, 2026-12-10, one logged run each)

**Synthetic drives, not real driving** (SPEC 11): Nexar test clips laid end to end in a seeded order,
scored from the S7 replay logs. Rules and threshold grids are Nexar tune's. Both runs are in
`TEST_RUNS.md` (commit 2b5ac2b); files `nexar-cont4-test.*`, `nexar-cont1-test.*`.

| Dataset | Method | Recall@1% | Recall@2% | Recall@5% | AUC@10% |
|---|---|---|---|---|---|
| nexar-cont4: 23 drives, 130.1 h, 506 events (3.89 an hour, 19 left out) | random (100 seeds) | 0.010 | 0.019 | 0.046 | 0.038 |
| | frame differencing | 0.010 | 0.010 | 0.032 [0.020, 0.045] | 0.031 |
| | **Winnow** | 0.115 | 0.176 | **0.209 [0.180, 0.243]** | **0.184 [0.158, 0.214]** |
| nexar-cont1: 105 drives, 574.8 h, 525 events (0.91 an hour, none left out) | random (100 seeds) | 0.009 | 0.019 | 0.047 | 0.038 |
| | frame differencing | 0.010 | 0.010 | 0.030 [0.017, 0.046] | 0.029 |
| | **Winnow** | 0.128 | 0.183 | **0.206 [0.170, 0.244]** | **0.185 [0.152, 0.218]** |

**Verdict (SPEC 10): Winnow beats both baselines on both.** For 5% of the bytes it catches about 21%
of the events, against 5% for random windows and 3% for frame differencing. Its curve ends at about 4%
of the bytes: at its loosest setting it has nothing more to send, so Recall@5% and Recall@10% are that
last point.

**False alarms are the weak side.** One vehicle-day is 8 h of driving:

| | Recall at ≤ 1 FA/day | ≤ 3 | ≤ 5 | FA/day at the Recall@5% point |
|---|---|---|---|---|
| Winnow, nexar-cont4 | 0.024 | 0.045 | 0.059 | 49.2 |
| Winnow, nexar-cont1 | 0.023 | 0.044 | 0.059 | 49.8 |
| Random and frame differencing, both | 0 | 0 | 0 | 37-70 |

The edge alone is a filter, not an alarm. At about 50 false clips a vehicle-day it needs the verifier
behind it, and a fleet user who wants at most 5 a day from the edge alone gets 6% of the events.

Read with care:
- **The false-alarm rate rests on little footage.** All drives of a split reuse the same 516 negative
  clips, 5.42 h of distinct video. 575 h of drives is not 575 h of evidence. The intervals over drives
  are too narrow for the same reason.
- The negative clips are Nexar's choice, not a sample of ordinary driving. A real day has more empty
  road, so the real rate could be lower; nothing here measures that.
- Recall@5% is higher than on the plain Nexar test set (0.152) because the bytes axis changed, not the
  system. With fewer events an hour, Winnow's loosest setting uses less of the total bytes and fits
  inside 5%.
- The virtual drives ignore the sampling-phase effect described above for tune.
- cont1 and cont4 use the same clips, so they are two views of one test, not two confirmations.

**Per-event-type results: no public data.** Nexar does not label event types and DoTA's frames are no
longer downloadable (docs/BUGS.md #81). India-specific event types have no labelled public data either.
