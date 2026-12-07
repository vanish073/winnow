# Blur spot check protocol (S8, M3)

Written on 2026-12-07 before looking at any blurred IDD frame.

**Why IDD and not Nexar.** Nexar's released clips already have their plates replaced by flat grey
patches (seen in the first S8 run on the tune drive), so Nexar can't show whether real plates get
covered. IDD Multimodal (Hyderabad, our target roads) has visible plates and many people.

**Footage.** IDD Multimodal Primary, left camera, about 15 fps. Three 20 s segments per drive,
starting at frames 0, 1500 and 3000, encoded with the reference encoding (`eval/reencode.sh`) by
`eval/winnow_eval/idd_segments.py`. IDD frames are never published or committed (IDD licence); only
the counts below are.
- **Adjust set: drive d0.** Blur settings may be changed after looking at d0.
- **Check set: drive d1.** Looked at once, with the settings frozen after d0. Its counts are the result.

**Frames.** In each segment, the frames at t = 1, 3, 5, ..., 19 s (10 per segment, 30 per drive),
fixed before looking. Each is inspected at full resolution next to the unblurred frame.

**What is counted, per frame, on the unblurred frame first:**
- *Faces that matter:* a face with its features visible, at least 20 px tall. Smaller faces can't
  identify anyone and YuNet's range starts at about 10 px.
- *Plates that matter:* a plate with at least one character legible.
Then on the blurred frame: how many of those are covered (no feature or character legible any more).

**Pass (M3 blur part):** on the check set, every face and plate that matters is covered. Misses are
reported with what was missed, whatever the outcome. False blurs (pixelated areas with no face or
plate) are counted but don't fail the check: they cost clarity, not privacy.

**Who checks.** One checker, one pass (me). A second person checking a sample would be better; it is
listed as future work if not done.

## Adjust set (d0): what was changed, in order

Each change came from a miss seen on d0, and was then checked on the same d0 frame.

1. **v1** (first settings: 5 detections per second, each applied for ±0.2 s, boxes grown 25%). A
   pedestrian walking past close to the camera had his face half outside its box in a frame between
   two detections. Near the camera, people and riders cross several of their own widths in 0.2 s.
   **Fix: bridging.** Each box is paired with the nearest box of the same kind in the next
   detection, and the frames in between also get the rectangle holding both (`bridge()`).
2. **v2.** A parked car's plate (about 40 px wide at 1080p, characters partly legible) wasn't found
   at t = 17 s. The plate model saw the whole 1920 x 1080 frame shrunk to 640, where that plate is
   13 px wide. **Fix: tiles.** The plate model runs on two square 1080 px tiles (x = 0 and 840), so
   the plate keeps 24 px. Plate detections on d0_0 went from 29 to 78; detection time per segment
   from 21 s to 33 s.
3. **v3.** An oncoming scooter's front plate (on its apron) wasn't found at any score (none above
   0.02 near it). The plate model doesn't see sloped two-wheeler front plates. **Fix: two-wheeler
   fallback.** The edge's own vehicle detector runs on the frame too; a two-wheeler at least 80 px
   tall with no detected plate inside gets a band pixelated (15-85% of its width, 15-60% of its
   height, where its plate sits). This over-blurs: a fast scooter close to the camera was hidden
   almost entirely. That costs clarity, not privacy.
4. **v4 = frozen.** As v3, with fallback bands not grown by the extra 25%.

Frozen settings (PrivacyConfig defaults): face score 0.6, plate score 0.25, 5 detections per second,
hold ±0.2 s, bridging, plate tiles, two-wheeler fallback (score 0.3, 80 px), boxes grown 25%.

## Check set (d1): result

Run once on 2026-12-07 with the settings frozen at commit 2ca8d6e (`winnow_edge blur`, the vehicle
model given for the two-wheeler fallback). 30 frames (t = 1, 3, ..., 19 s of d1_0, d1_1500, d1_3000),
each looked at next to the unblurred frame, with zoomed crops wherever a face or plate was close.

| | that matter | covered | missed |
|---|---|---|---|
| Faces (features visible, >= 20 px) | 11 | 10 | 1 |
| Plates (a character legible) | 11 | 11 | 0 |
| Registrations painted on auto-rickshaws (not plates; outside the protocol) | 2 | 0 | 2 |

**Verdict: the blur part of M3 is not met.** One face that matters was not covered.

The misses:
- **Face, d1_1500 t = 17 s.** A fruit vendor standing in shade, facing the camera, about 35 px tall,
  with faint features. YuNet scored it 0.35 there, below the face threshold of 0.6. It is a
  borderline face (dark, low contrast), and it is counted against us.
- **Painted registrations, d1_1500 t = 13 s and 15 s.** Auto-rickshaws in Telangana carry their
  registration number painted on the side and rear panels, as well as on the plate. The plate model
  doesn't find them, and the two-wheeler fallback doesn't cover autos. The protocol counts only
  plates, so these don't decide the verdict. They identify a vehicle as well as a plate does, and
  they are reported here for that reason.

Also seen (not misses under the protocol):
- **d1_0 t = 5 s.** A plate with no legible character (32 px wide) was left uncovered. It was
  detected at 4.8 s and 5.2 s but not at 5.0 s, and 5.0 s is itself a detection frame. Detections
  fall about 0.2002 s apart (15 fps footage, a detection every third frame), slightly more than the
  0.2 s hold, so neither neighbour reaches that frame. Bridging only joins consecutive detections, so
  one missed detection leaves its own frame bare (docs/BUGS.md #47).
- **Faces in deep shade.** At the d1_3000 junction several people stood in deep shade with no
  visible features; they were not counted.
- **False blurs.** Posters on the median ("EAMCET" signs) were pixelated in 3 frames, and a wide band
  covered the barrier in one. Two-wheelers close to the camera are mostly hidden by the fallback
  band. These cost clarity, not privacy.

Cost at these settings (the dev machine, 1 ORT thread): 39-42 s of detection and 48-52 s in all per
20 s 1080p segment. That is about 2.5x real time on one core, before the edge's 1-CPU limit and nice 19.

**What would fix the misses** (not done here: d1 has now been seen, so any change needs a fresh,
untouched check set, e.g. IDD d2):
- a lower face threshold (the vendor scored 0.35), or a face model that handles shade and profiles
  better;
- a hold slightly longer than the detection step (for example step x 1.05), so a single missed
  detection is covered by its neighbours;
- extending the fallback to autos (their side and rear panels).

## Round 2 protocol (written 2026-12-07, before d2 was extracted or looked at)

d1 has been seen, so it joins d0 as adjust data. **Check set: IDD drive d2**, segments starting at
frames 0, 1500 and 3000, the same frames t = 1, 3, ..., 19 s, looked at once with settings frozen
first. **This is the last round:** if d2 fails, the misses are reported as a limitation and the
settings stay as they are. No third drive.

Changes allowed, each chosen on d0 and d1 only:
1. **Hold covers the real gap.** A detection's boxes are applied to every frame up to one detection
   step plus one frame from it (`hold_s` 0 = automatic), so a single missed detection is covered by
   its neighbours whatever the frame rate (docs/BUGS.md #47).
2. **Face threshold.** Lowered to a value chosen by looking at what extra faces and false faces it
   adds on d0 and d1 (the d1 vendor scored 0.35).
3. **Auto-rickshaw registrations.** The vehicle detector's autorickshaw boxes get their painted
   number areas pixelated, if a band can be found on d0 and d1 that covers them without hiding the
   whole vehicle. If not, this change is dropped and painted registrations stay a stated limitation.

Counted on d2, as before: faces (features visible, >= 20 px) and plates (a character legible).
**Added:** any registration number with a character legible, wherever it is painted. Pass: all
three covered in every frame.

### Round 2 adjustments (on d0 and d1 only)

1. **Hold:** `hold_s` 0 = automatic, one detection step plus one frame (0.267 s at 15 fps).
   Test: `Privacy.TheAutomaticHoldCoversOneMissedDetection`.
2. **Face threshold 0.6 -> 0.3.** On d0 + d1 at a low cutoff, YuNet gave 515 faces scored 0.3-0.4,
   243 at 0.4-0.5 and 141 at 0.5-0.6. Samples of 40 per band showed mostly wheels, signs, leaves and
   dark patches, with roughly 5-10 real heads or faces per 40. The d1 vendor scored 0.352. Tried and
   dropped: keeping weak faces only inside a detected pedestrian's or rider's head region. The
   vehicle model didn't see the vendor at all (in shade behind her cart), so the rule fails in
   exactly the cases where faces score low. 0.3 leaves a margin below 0.352, at a cost of about half
   a small false box per detected frame.
3. **Auto-rickshaws:** a band across 5-95% of the width and 55-85% of the height of every
   confident auto at least 200 px tall, plate or no plate. It covered both d1 painted numbers (side
   and rear) without hiding the whole vehicle. Test:
   `Privacy.FallbackBandsCoverTwoWheelerPlatesAndPaintedAutoNumbers`.

Cost on d1 (two segments run in parallel, so per-segment times are inflated): 60 s of detection and
73 s in all per 20 s segment. Faces found rose from 16 to 127 on d1_1500, mostly false blurs.

## Check set d2 (round 2): result

Run once on 2026-12-07 with the settings frozen at commit 5d22953. Same 30-frame scheme, each frame
next to the unblurred one, with zoomed crops wherever a face, plate or number was near.

| | that matter | covered | missed |
|---|---|---|---|
| Faces (features visible, >= 20 px) | 11 | 11 | 0 |
| Plates (a character legible) | 19 | 19 | 0 |
| Other registration numbers (painted on autos) | 1 | 1 | 0 |

**Verdict: the blur part of M3 is met on d2.** One checker, one pass. Plate counts include
judgement calls on small plates at frame scale; every plate that was zoomed was covered.

What it costs:
- **False blurs are common.** Large mosaics over foliage, walls and posters showed up in about
  a third of the frames, mostly from faces scored 0.3-0.6. Autos and close two-wheelers lose their
  lower body and plate band. The video stays usable for seeing what happened on the road, but it is
  visibly patched.
- **Time:** 36-37 s of detection and 44-45 s in all per 20 s 1080p segment (dev machine, 1 ORT
  thread, one segment at a time): about 2.2x real time on one core.
- **Not tested:** night, rain, and faces in profile at close range. Faces in deep shade with no
  visible features were not counted in any round.

History: round 1 (d1) failed on one shaded face. Round 2 changed three settings using d0 and d1
only, and d2 was looked at once. d0, d1 and d2 have all been seen now; any further change needs
another untouched drive.
