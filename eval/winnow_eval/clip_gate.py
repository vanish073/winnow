"""M3 gate checks on a clip replay: every clip valid, every clip with its lead-up (S8).

    python -m winnow_eval.clip_gate --log gate.jsonl --clips /data/clips \
        --drive-json /mnt/d/winnow-data/synthetic/drive-pos10m.json --pre 15

Reads the replay log written by `winnow_edge replay --clips DIR --log LOG` and checks:
- **valid:** each clip file (the blurred one when blurring) exists, ffprobe reads it as H.264 at the
  drive's size, it decodes start to end with no FFmpeg error, its first frame is a keyframe, its
  frame count matches what the edge wrote, and its duration matches the clip's GOP span to within a
  frame;
- **lead-up:** each clip starts at least `--pre` s before its first trigger, or at the start of the
  drive (the trigger came earlier than `--pre`), or right where the previous clip ended (`continues`,
  so the two play as one); no clip lost lead-up to the ring buffer (`missing_lead_up_s` 0);
- **events** (with `--drive-json`, informational): for each labelled event, the first trigger
  within [t_start - pre, t_end + post] and how much video before the event's onset the clips hold.
Prints a JSON report; exits 1 if any clip fails a check.
"""

import argparse
import json
import subprocess
import sys
from pathlib import Path

EPS = 1e-3


def read_log(path: Path) -> dict:
    out = {"clips": [], "blurs": {}, "triggers": [], "video": None, "summary": None}
    for line in path.read_text().splitlines():
        if not line.strip():
            continue
        r = json.loads(line)
        t = r.get("type")
        if t == "clip":
            out["clips"].append(r)
        elif t == "blur":
            out["blurs"][r["id"]] = r
        elif t == "trigger":
            out["triggers"].append(r["t"])
        elif t == "video":
            out["video"] = r
        elif t == "summary":
            out["summary"] = r
    return out


def lead_up_problems(clips: list[dict], pre: float) -> dict[int, list[str]]:
    """Per clip id, what is wrong with its lead-up (empty list: fine)."""
    by_id = {c["id"]: c for c in clips}
    out = {}
    for c in clips:
        p = []
        first = min(c["triggers"])
        lead = first - c["start"]
        if c["missing_lead_up_s"] > EPS:
            p.append(f"lost {c['missing_lead_up_s']:.3f} s of lead-up to the ring buffer")
        if c["continues"] is not None:
            prev = by_id.get(c["continues"])
            if prev is None:
                p.append(f"continues clip {c['continues']}, which is not in the log")
            elif abs(prev["end"] - c["start"]) > EPS:
                p.append(f"continues clip {prev['id']} but starts {c['start'] - prev['end']:+.3f} s from its end")
        elif lead + EPS < pre and c["start"] > EPS:
            p.append(f"lead-up {lead:.3f} s < {pre} s and the clip doesn't start at the drive start")
        out[c["id"]] = p
    return out


def chain_start(clip: dict, by_id: dict) -> float:
    """Start of the run of clips that ends with this one (following `continues`)."""
    while clip["continues"] is not None and clip["continues"] in by_id:
        clip = by_id[clip["continues"]]
    return clip["start"]


def event_coverage(events: list[dict], triggers: list[float], clips: list[dict], pre: float, post: float) -> list[dict]:
    by_id = {c["id"]: c for c in clips}
    out = []
    for e in events:
        hits = [t for t in triggers if e["t_start"] - pre <= t <= e["t_end"] + post]
        r = {"t_start": e["t_start"], "t_end": e["t_end"], "trigger": min(hits) if hits else None}
        holder = next((c for c in clips if c["start"] - EPS <= e["t_start"] < c["end"]), None)
        if holder is not None:
            r["clip"] = holder["id"]
            r["video_before_onset_s"] = round(e["t_start"] - chain_start(holder, by_id), 3)
        out.append(r)
    return out


def first_field(csv_out: str) -> str:
    """First field of ffprobe's first CSV line. Frames with side data print extra fields ("1,")."""
    lines = csv_out.strip().splitlines()
    return lines[0].split(",")[0].strip() if lines else ""


def probe(path: Path) -> dict:
    s = subprocess.run(["ffprobe", "-v", "error", "-count_frames", "-select_streams", "v:0", "-show_entries",
                        "stream=codec_name,width,height,nb_read_frames:format=duration", "-of", "json", str(path)],
                       check=True, capture_output=True, text=True).stdout
    d = json.loads(s)
    st = d["streams"][0]
    first = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "v:0", "-read_intervals", "%+#1",
                            "-show_entries", "frame=key_frame", "-of", "csv=p=0", str(path)],
                           check=True, capture_output=True, text=True).stdout
    dec = subprocess.run(["ffmpeg", "-nostdin", "-v", "error", "-i", str(path), "-f", "null", "-"],
                         capture_output=True, text=True)
    return {"codec": st["codec_name"], "width": st["width"], "height": st["height"],
            "frames": int(st["nb_read_frames"]), "duration": float(d["format"]["duration"]),
            "first_key": first_field(first) == "1", "decode_errors": dec.stderr.strip() if dec.returncode == 0 else
            (dec.stderr.strip() or f"exit {dec.returncode}")}


def clip_problems(c: dict, blur: dict | None, info: dict, video: dict) -> list[str]:
    p = []
    fps = video["fps"]
    if info["codec"] != "h264":
        p.append(f"codec {info['codec']}")
    if (info["width"], info["height"]) != (video["width"], video["height"]):
        p.append(f"size {info['width']}x{info['height']}")
    if info["decode_errors"]:
        p.append(f"decode errors: {info['decode_errors'][:200]}")
    if not info["first_key"]:
        p.append("first frame is not a keyframe")
    span = c["end"] - c["start"]
    if abs(info["duration"] - span) > 1.5 / fps:
        p.append(f"duration {info['duration']:.3f} s vs GOP span {span:.3f} s")
    expected = blur["frames"] if blur else round(span * fps)
    if abs(info["frames"] - expected) > (0 if blur else 1):
        p.append(f"{info['frames']} frames, expected {expected}")
    return p


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--log", required=True, type=Path)
    ap.add_argument("--clips", required=True, type=Path, help="the --clips directory of the replay")
    ap.add_argument("--drive-json", type=Path)
    ap.add_argument("--pre", type=float, default=15.0)
    ap.add_argument("--post", type=float, default=5.0)
    args = ap.parse_args(argv)

    log = read_log(args.log)
    if log["video"] is None or log["summary"] is None:
        raise SystemExit("log has no video or summary line (replay not finished?)")
    lead = lead_up_problems(log["clips"], args.pre)
    clips, failed = [], 0
    for c in log["clips"]:
        blur = log["blurs"].get(c["id"])
        f = args.clips / (blur["file"] if blur else c["file"])
        if not f.exists():
            problems, info = [f"missing file {f.name}"], None
        else:
            info = probe(f)
            problems = clip_problems(c, blur, info, log["video"])
        problems += lead[c["id"]]
        failed += bool(problems)
        clips.append({"id": c["id"], "file": f.name, "start": round(c["start"], 3), "end": round(c["end"], 3),
                      "lead_up_s": c["lead_up_s"], "continues": c["continues"], "truncated": c["truncated"],
                      "frames": info["frames"] if info else None, "problems": problems})

    s = log["summary"]
    report = {"clips_checked": len(clips), "clips_failed": failed, "triggers": len(log["triggers"]),
              "clips": clips,
              "real_time": {k: s.get(k) for k in ("speed", "media_s", "wall_s", "drop_rate", "gops_overrun",
                                                   "lag_ms", "analysis_lag_ms", "cpu_user_s", "peak_rss_kb")},
              "clip_stats": s.get("clips")}
    if args.drive_json:
        events = [c["event"] for c in json.loads(args.drive_json.read_text())["clips"] if "event" in c]
        cov = event_coverage(events, log["triggers"], log["clips"], args.pre, args.post)
        held = [r for r in cov if "video_before_onset_s" in r]
        report["events"] = {"labelled": len(cov), "with_trigger": sum(r["trigger"] is not None for r in cov),
                            "onset_in_a_clip": len(held),
                            "onset_with_full_lead_up": sum(r["video_before_onset_s"] + EPS >= args.pre for r in held),
                            "per_event": cov}
    print(json.dumps(report, indent=1))
    return 1 if failed or not clips else 0


if __name__ == "__main__":
    sys.exit(main())
