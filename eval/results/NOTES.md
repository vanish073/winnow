# Reading the results

## nexar / tune (spec 1.1, first run, 2026-12-03)

**Frame differencing loses to random windows** (Recall@5%: 0.049 [0.022, 0.079] vs 0.082). This was checked, not assumed:

- The signal is real *within* a clip. In 143 of 225 event clips, the clip's single highest-motion moment falls where a [t−15 s, t+5 s] clip would capture the event. Around events, motion is 1.5× the clip median (median ratio), and above it in 89% of cases.
- It doesn't separate clips. Median peak motion is 28.4 in event clips and 27.7 in non-event clips, so one global threshold spends as many bytes on non-event clips as on event clips.
- Nexar favours random. Every event clip is cut so the event sits mid-clip (deciles of event time / clip length: 0.46 to 0.53). A random 20 s window on a 40 s clip almost always covers the middle. In a real drive, events are rare and unaligned, and that advantage disappears.

**Consequence:** pre-trimmed Nexar clips are a valid but generous test for random windows. The headline comparison must also be run on synthetic long drives (PLAN §2: Nexar negatives joined, with events at random positions), where event rarity is realistic. Both are reported; neither replaces the other.
