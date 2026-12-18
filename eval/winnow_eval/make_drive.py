"""Join reference-encoded clips of one split into a long synthetic drive (stream copy, no re-encode).

    python -m winnow_eval.make_drive --dataset nexar --split tune --kind positive --minutes 10 \
        --meta /mnt/d/winnow-data/nexar/meta --ref /mnt/d/winnow-data/nexar/ref \
        --out /mnt/d/winnow-data/synthetic/drive-pos10m.mp4

Clips are taken in id order from the split (tune only by default: a drive is for checking the edge
program, never for scoring), `--kind positive` (with an event), `negative`, `any`, or `mixed` (one
positive, one negative, alternating; Nexar's ids put every positive before every negative, so `any`
in id order is positives only, docs/BUGS.md #60), keeping only
those whose stream matches the first one (30 fps, the same time base and size; docs/BUGS.md #28), until
the drive is at least `--minutes` long. With `--clips FILE` the drive is exactly those clips, in the
file's order (one id per line), minus any whose stream differs from the first; those are listed under
`dropped` in the JSON (used for the SPEC 11 approximation check, docs/EVALUATION.md section 2). With
`--exact` the drive is cut to exactly `--minutes` (stream copy; the last clip is shortened, and its event
is left out if the cut falls before the event ends; docs/BUGS.md #89). Writes the drive, the ffmpeg
concat list, and `<out>.json`:
each clip's offset in the drive and its labelled event window shifted to drive time. The drive is
synthetic and must be labelled as such wherever it is used.
"""

import argparse
import json
import subprocess
import sys
from pathlib import Path

from winnow_eval.nexar import load_train
from winnow_eval.splits import read_split_file

EVAL_DIR = Path(__file__).resolve().parents[1]


def probe(path: Path) -> dict:
    out = subprocess.run(
        ["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries",
         "stream=avg_frame_rate,time_base,width,height,codec_name:format=duration", "-of", "json", str(path)],
        check=True, capture_output=True, text=True).stdout
    d = json.loads(out)
    s = d["streams"][0]
    return {"fps": s["avg_frame_rate"], "time_base": s["time_base"], "size": (s["width"], s["height"]),
            "codec": s["codec_name"], "duration": float(d["format"]["duration"])}


def order_ids(ids: list[str], positives: set[str], kind: str) -> list[str]:
    """The candidate clips of a drive, in the order they are taken."""
    if kind == "mixed":
        pos = [v for v in ids if v in positives]
        neg = [v for v in ids if v not in positives]
        return [v for pair in zip(pos, neg) for v in pair]
    if kind == "any":
        return list(ids)
    return [v for v in ids if (v in positives) == (kind == "positive")]


def join(paths: list[Path], out: Path, end_s: float | None = None) -> None:
    """Concatenate `paths` into `out` by stream copy; with `end_s`, stop at exactly that many seconds."""
    listing = out.with_suffix(".txt")
    listing.write_text("".join(f"file '{p}'\n" for p in paths))
    tmp = out.with_name(out.stem + ".tmp.mp4")
    cut = ["-t", f"{end_s:.6f}"] if end_s is not None else []
    subprocess.run(["ffmpeg", "-nostdin", "-v", "error", "-y", "-f", "concat", "-safe", "0", "-i", str(listing),
                    *cut, "-c", "copy", "-movflags", "+faststart", str(tmp)], check=True)
    tmp.rename(out)


def cut_clips(clips: list[dict], end_s: float) -> list[dict]:
    """The drive's clip list cut at `end_s`: clips after it dropped, the last one shortened, and its event
    left out unless it ends by `end_s` (docs/BUGS.md #89)."""
    kept = []
    for c in clips:
        if c["offset_s"] >= end_s:
            break
        c = dict(c)
        if c["offset_s"] + c["duration_s"] > end_s:
            c["duration_s"] = round(end_s - c["offset_s"], 6)
            if "event" in c and c["event"]["t_end"] > end_s:
                del c["event"]
        kept.append(c)
    return kept


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--dataset", default="nexar", choices=["nexar"])
    ap.add_argument("--split", default="tune")
    ap.add_argument("--kind", default="positive", choices=["positive", "negative", "any", "mixed"])
    ap.add_argument("--minutes", type=float)
    ap.add_argument("--clips", type=Path, help="explicit clip ids in drive order (replaces --kind/--minutes)")
    ap.add_argument("--exact", action="store_true", help="cut the drive to exactly --minutes")
    ap.add_argument("--meta", required=True, type=Path)
    ap.add_argument("--ref", required=True, type=Path)
    ap.add_argument("--out", required=True, type=Path)
    args = ap.parse_args(argv)
    if (args.minutes is None) == (args.clips is None):
        raise SystemExit("give exactly one of --minutes and --clips")
    if args.exact and args.minutes is None:
        raise SystemExit("--exact needs --minutes")

    split_of = read_split_file(EVAL_DIR / "splits" / f"{args.dataset}.csv")
    _, events = load_train(args.meta)
    event_of = {e.video_id: e for e in events}
    if args.clips is not None:
        ids = [line.strip() for line in args.clips.read_text().splitlines() if line.strip()]
        wrong = [v for v in ids if split_of.get(v) != args.split]
        if wrong:
            raise SystemExit(f"{len(wrong)} listed clips are not in {args.split} (e.g. {wrong[:3]})")
    else:
        ids = sorted(v for v, s in split_of.items() if s == args.split)
        ids = order_ids(ids, set(event_of), args.kind)

    chosen, dropped, first, total = [], [], None, 0.0
    for vid in ids:
        path = args.ref / f"{vid}.mp4"
        if not path.exists():
            if args.clips is not None:
                raise SystemExit(f"{path} missing")
            continue
        p = probe(path)
        key = (p["fps"], p["time_base"], p["size"], p["codec"])
        if first is None:
            first = key
        if key != first:
            dropped.append(vid)
            continue
        chosen.append((vid, path, p["duration"]))
        total += p["duration"]
        if args.minutes is not None and total >= args.minutes * 60:
            break
    if args.minutes is not None and total < args.minutes * 60:
        raise SystemExit(f"only {total:.0f} s of matching clips")

    args.out.parent.mkdir(parents=True, exist_ok=True)
    end_s = args.minutes * 60 if args.exact else None
    join([path for _, path, _ in chosen], args.out, end_s)
    want = total if end_s is None else end_s
    drive = probe(args.out)
    if abs(drive["duration"] - want) > 0.5:
        raise SystemExit(f"drive is {drive['duration']:.2f} s but should be {want:.2f} s")

    clips, offset = [], 0.0
    for vid, _, dur in chosen:
        c = {"id": vid, "offset_s": round(offset, 6), "duration_s": dur}
        if vid in event_of:
            e = event_of[vid]
            c["event"] = {"t_start": round(offset + e.t_start, 6), "t_end": round(offset + e.t_end, 6)}
        clips.append(c)
        offset += dur
    if end_s is not None:
        clips = cut_clips(clips, end_s)
    meta = {"synthetic": True, "dataset": args.dataset, "split": args.split, "kind": args.kind,
            "duration_s": drive["duration"], "stream": dict(zip(("fps", "time_base", "size", "codec"), first)),
            "clips": clips, **({"dropped": dropped} if args.clips is not None else {}),
            **({"cut_at_s": end_s} if end_s is not None else {})}
    args.out.with_suffix(".json").write_text(json.dumps(meta, indent=1) + "\n")
    print(f"{args.out}: {len(chosen)} clips, {drive['duration']:.1f} s, "
          f"{sum('event' in c for c in clips)} events")
    return 0


if __name__ == "__main__":
    sys.exit(main())
