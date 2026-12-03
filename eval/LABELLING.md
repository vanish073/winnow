# Labelling own footage

Follows SPEC section 7. Label every ride **before** any method is run on it.

## Files

One CSV per ride at `data/labels/<ride_id>.csv`:

```
ride_id,event_id,type,t_start,t_end,certainty,notes
20261205-blr-01,1,cut_in,312.4,315.0,sure,auto from left
```

- `t_start` and `t_end` are seconds from the first frame of the ride's video, with one decimal place.
- `certainty` is `sure` or `unsure`. Use `unsure` when you can't decide; it's excluded from scoring (SPEC 7.4).
- A ride with no events still gets a file with the header only, so "no events" can be told apart from "not labelled".

## Event criteria

"Ego" means the vehicle carrying the camera. Distances are judged by eye. A car length is about 4 m,
and "2 s ahead" is about 3-4 car lengths at 25-30 km/h, or about 8 at 60 km/h.

| Type | Label when | Starts | Ends |
|---|---|---|---|
| `collision` | Physical contact between any two road users, or with an object, in view. | First frame of the conflict course | Users come to rest or leave view |
| `near_miss` | Someone brakes hard or swerves to avoid contact, **or** two road users pass within about 1 m at clearly different speeds. | Conflict course first visible | Paths clearly separate |
| `closing_fast` | Ego closes on the vehicle ahead in its lane until the gap is under about 2 s of travel, and it is shrinking fast (ego or lead brakes hard). | Gap starts shrinking fast | Gap stops shrinking |
| `cut_in` | Another vehicle moves into ego's lane ahead within about 2 s headway. | Its lateral move into ego's path begins | It is settled in the lane |
| `pedestrian_in_path` | A pedestrian is in, or steps into, ego's path within about 2 s of travel. | Pedestrian enters the path | Pedestrian leaves the path or ego passes |
| `wrong_side` | A vehicle moves against the legal direction on ego's carriageway (India drives on the left). Divided-road opposite traffic doesn't count. | First visible | Passed, or out of view |
| `animal_on_road` | An animal (cattle, dog, goat and so on) is on the carriageway in ego's lane or the adjacent lane ahead. | First visible on the carriageway ahead | Out of path, or passed |
| `two_wheeler_weave` | A two-wheeler within about 2 car lengths of ego changes lateral position through gaps at least 2 times within 5 s. | First lateral cut | Last lateral cut completes |

Overlapping events of different types get separate rows. One continuous conflict is one event.
Don't split it because it pauses briefly.

## Second labeller

The 10% of rides chosen by the split hash are labelled independently by a second person who hasn't
seen your labels. Agreement is computed with the scoring script (Cohen's kappa on 1 s bins, per type).
