"""Join reference-encoded clips of one split into a long synthetic drive (stream copy, no re-encode).

    python -m winnow_eval.make_drive --dataset nexar --split tune --kind positive --minutes 10 \
        --meta /mnt/d/winnow-data/nexar/meta --ref /mnt/d/winnow-data/nexar/ref \
        --out /mnt/d/winnow-data/synthetic/drive-pos10m.mp4

Clips are taken in id order from the split (tune only by default: a drive is for checking the edge
program, never for scoring), `--kind positive` (with an event), `negative`, `any`, or `mixed` (one
positive, one negative, alternating; Nexar's ids put every positive before every negative, so `any`
in id order is positives only, docs/BUGS.md #60), keeping only
those whose stream matches the first one (30 fps, the same time base and size; docs/BUGS.md #28), until
the drive is at least `--minutes` long. Writes the drive, the ffmpeg concat list, and `<out>.json`:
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


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--dataset", default="nexar", choices=["nexar"])
    ap.add_argument("--split", default="tune")
    ap.add_argument("--kind", default="positive", choices=["positive", "negative", "any", "mixed"])
    ap.add_argument("--minutes", type=float, required=True)
    ap.add_argument("--meta", required=True, type=Path)
    ap.add_argument("--ref", required=True, type=Path)
    ap.add_argument("--out", required=True, type=Path)
    args = ap.parse_args(argv)

    split_of = read_split_file(EVAL_DIR / "splits" / f"{args.dataset}.csv")
    _, events = load_train(args.meta)
    event_of = {e.video_id: e for e in events}
    ids = sorted(v for v, s in split_of.items() if s == args.split)
    ids = order_ids(ids, set(event_of), args.kind)

    chosen, first, total = [], None, 0.0
    for vid in ids:
        path = args.ref / f"{vid}.mp4"
        if not path.exists():
            continue
        p = probe(path)
        key = (p["fps"], p["time_base"], p["size"], p["codec"])
        if first is None:
            first = key
        if key != first:
            continue
        chosen.append((vid, path, p["duration"]))
        total += p["duration"]
        if total >= args.minutes * 60:
            break
    if total < args.minutes * 60:
        raise SystemExit(f"only {total:.0f} s of matching clips")

    args.out.parent.mkdir(parents=True, exist_ok=True)
    listing = args.out.with_suffix(".txt")
    listing.write_text("".join(f"file '{path}'\n" for _, path, _ in chosen))
    tmp = args.out.with_name(args.out.stem + ".tmp.mp4")
    subprocess.run(["ffmpeg", "-nostdin", "-v", "error", "-y", "-f", "concat", "-safe", "0", "-i", str(listing),
                    "-c", "copy", "-movflags", "+faststart", str(tmp)], check=True)
    tmp.rename(args.out)
    drive = probe(args.out)
    if abs(drive["duration"] - total) > 0.5:
        raise SystemExit(f"drive is {drive['duration']:.2f} s but its clips add up to {total:.2f} s")

    clips, offset = [], 0.0
    for vid, _, dur in chosen:
        c = {"id": vid, "offset_s": round(offset, 6), "duration_s": dur}
        if vid in event_of:
            e = event_of[vid]
            c["event"] = {"t_start": round(offset + e.t_start, 6), "t_end": round(offset + e.t_end, 6)}
        clips.append(c)
        offset += dur
    meta = {"synthetic": True, "dataset": args.dataset, "split": args.split, "kind": args.kind,
            "duration_s": drive["duration"], "stream": dict(zip(("fps", "time_base", "size", "codec"), first)),
            "clips": clips}
    args.out.with_suffix(".json").write_text(json.dumps(meta, indent=1) + "\n")
    print(f"{args.out}: {len(chosen)} clips, {drive['duration']:.1f} s, "
          f"{sum('event' in c for c in clips)} events")
    return 0


if __name__ == "__main__":
    sys.exit(main())
