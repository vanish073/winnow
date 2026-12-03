"""Pascal VOC XML (IDD Detection) -> YOLO labels with images resized to a maximum side.

    python -m winnow_ml.convert_voc --root IDD_Detection --split-file train.txt --split train \
        --out /kaggle/working/idd640 --source idd

Writes images/<split>/<id>.jpg, labels/<split>/<id>.txt and stats/<split>.json. Fails on unknown labels.
"""

import argparse
import json
import sys
import xml.etree.ElementTree as ET
from collections import Counter
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

from PIL import Image

from winnow_ml.classes import ClassMap

MAX_SIDE = 640
JPEG_QUALITY = 90


def flat_id(rel: str) -> str:
    return rel.strip().strip("/").replace("/", "__")


def parse_voc(xml_path: Path, cmap: ClassMap) -> tuple[int, int, list[tuple[int, float, float, float, float]], Counter]:
    """Return (width, height, [(cls, x0, y0, x1, y1)], counts of dropped/clipped/degenerate)."""
    root = ET.parse(xml_path).getroot()
    size = root.find("size")
    w, h = int(float(size.findtext("width"))), int(float(size.findtext("height")))
    if w <= 0 or h <= 0:
        raise ValueError(f"{xml_path}: bad image size {w}x{h}")
    boxes, notes = [], Counter()
    for obj in root.iter("object"):
        cls = cmap.lookup(obj.findtext("name").strip())
        if cls is None:
            notes["dropped_label"] += 1
            continue
        bb = obj.find("bndbox")
        x0, y0, x1, y1 = (float(bb.findtext(k)) for k in ("xmin", "ymin", "xmax", "ymax"))
        cx0, cy0, cx1, cy1 = max(0.0, x0), max(0.0, y0), min(float(w), x1), min(float(h), y1)
        if (cx0, cy0, cx1, cy1) != (x0, y0, x1, y1):
            notes["clipped"] += 1
        if cx1 - cx0 < 1 or cy1 - cy0 < 1:
            notes["degenerate"] += 1
            continue
        boxes.append((cls, cx0, cy0, cx1, cy1))
    return w, h, boxes, notes


def yolo_lines(w: int, h: int, boxes) -> list[str]:
    out = []
    for cls, x0, y0, x1, y1 in boxes:
        out.append(f"{cls} {(x0 + x1) / 2 / w:.6f} {(y0 + y1) / 2 / h:.6f} {(x1 - x0) / w:.6f} {(y1 - y0) / h:.6f}")
    return out


def convert_one(args) -> tuple[str, Counter, Counter]:
    root, rel, split, out, source = args
    cmap = ClassMap(source)
    fid = flat_id(rel)
    xml = Path(root) / "Annotations" / f"{rel.strip()}.xml"
    jpg = Path(root) / "JPEGImages" / f"{rel.strip()}.jpg"
    w, h, boxes, notes = parse_voc(xml, cmap)
    with Image.open(jpg) as im:
        if im.size != (w, h):
            raise ValueError(f"{jpg}: image is {im.size}, XML says {(w, h)}")
        scale = MAX_SIDE / max(w, h)
        im = im.convert("RGB")
        if scale < 1:
            im = im.resize((round(w * scale), round(h * scale)), Image.Resampling.LANCZOS)
        im.save(Path(out) / "images" / split / f"{fid}.jpg", quality=JPEG_QUALITY)
    # YOLO coordinates are normalised, so they are unchanged by resizing.
    (Path(out) / "labels" / split / f"{fid}.txt").write_text("\n".join(yolo_lines(w, h, boxes)) + ("\n" if boxes else ""))
    return fid, Counter(cmap.names[b[0]] for b in boxes), notes


def convert(root: Path, split_file: Path, split: str, out: Path, source: str, workers: int = 4) -> dict:
    ids = [line for line in Path(split_file).read_text().splitlines() if line.strip()]
    for sub in ("images", "labels"):
        (out / sub / split).mkdir(parents=True, exist_ok=True)
    per_class, notes = Counter(), Counter()
    with ProcessPoolExecutor(max_workers=workers) as pool:
        for _, counts, n in pool.map(convert_one, [(str(root), r, split, str(out), source) for r in ids], chunksize=64):
            per_class.update(counts)
            notes.update(n)
    stats = {"split": split, "images": len(ids), "boxes_per_class": dict(per_class), "notes": dict(notes)}
    (out / "stats").mkdir(exist_ok=True)
    (out / "stats" / f"{split}.json").write_text(json.dumps(stats, indent=1))
    return stats


def survey_labels(root: Path) -> Counter:
    """Every <name> in every XML, to check classes.yaml covers them before converting."""
    names = Counter()
    for xml in (Path(root) / "Annotations").rglob("*.xml"):
        for obj in ET.parse(xml).getroot().iter("object"):
            names[obj.findtext("name").strip()] += 1
    return names


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--root", type=Path, required=True)
    ap.add_argument("--split-file", type=Path, required=True)
    ap.add_argument("--split", required=True)
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--source", default="idd")
    ap.add_argument("--workers", type=int, default=4)
    a = ap.parse_args(argv)
    print(json.dumps(convert(a.root, a.split_file, a.split, a.out, a.source, a.workers), indent=1))
    return 0


if __name__ == "__main__":
    sys.exit(main())
