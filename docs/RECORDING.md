# Recording rides

The own-footage dataset (milestone M0). Target: 15-20 hours across day, night, rain, highway and
old-city lanes, in autorickshaws, buses and cars.

## Safety and consent (non-negotiable)

- Film only as a **passenger**, never while driving.
- Ask the driver's permission before every ride.
- Fix the phone so it **cannot fall** (windscreen suction mount or a clamp). Never hand-hold it.
- Point the camera at the road, never into the vehicle. Audio is removed in processing.

## Phone settings

| Setting | Value |
|---|---|
| Resolution / frame rate | 1080p, 30 fps |
| Codec | **H.264** (iPhone: Settings → Camera → Formats → *Most Compatible*. Android: turn off HEVC/H.265) |
| Stabilisation | Off (it crops and warps the frame differently from scene to scene) |
| Mount | Centre of the windscreen. Horizon in the middle third. No dashboard reflections. |
| Storage | About 8 GB per hour at the phone's default bitrate. Empty the phone after each day. |

## Apps running together

1. **Camera:** recording in the foreground.
2. **Sensor Logger** (free, Android and iOS): accelerometer, gyroscope, location (GPS speed), at least 50 Hz for motion.
   Record in the background and export CSV afterwards.
3. **Termux + `tools/netlog/netlog.sh <ride_id>`** (Android): network throughput every 15 s.
   On iOS, skip it and note "no network log" for the ride.

## Start of every ride: sync tap

After all three are recording, **tap the phone mount firmly 3 times, about 1 s apart**. The spikes in
the accelerometer and the shake in the video line the sensor clock up with the video to within a frame.

## Naming

`ride_id = YYYYMMDD-<city>-<NN>`, for example `20261205-blr-01`. Name the video, sensor export and
network log with the same id. Add one line per ride to `data/rides.csv`:

```
ride_id,date,city,vehicle,time_of_day,weather,road_type,phone,duration_min,notes
20261205-blr-01,2026-12-05,blr,autorickshaw,day,clear,urban,Pixel 7,42,
```

`vehicle` is one of autorickshaw, bus, car, two_wheeler_pillion. `time_of_day`: day, dusk, night.
`weather`: clear, rain, fog. `road_type`: urban, old_city, highway, rural.

## After the ride

Label it following `eval/LABELLING.md` before running anything on it. Raw video stays off GitHub;
only `data/rides.csv` and the label CSVs are committed.
