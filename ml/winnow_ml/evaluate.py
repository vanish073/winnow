"""Score detections against YOLO-format ground truth with pycocotools (COCO mAP).

Every model, zero-shot COCO or fine-tuned, goes through this one path so before/after numbers
compare like with like. Class merges (`eval_merge` in classes.yaml) apply to ground truth and
detections alike. Classes a model cannot produce are excluded from its scored set, never scored 0.
"""

import contextlib
import io
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass
from pathlib import Path

import numpy as np
import yaml
from PIL import Image
from pycocotools.coco import COCO
from pycocotools.cocoeval import COCOeval

from winnow_ml.classes import CLASSES_YAML


@dataclass(frozen=True)
class Detection:
    image: str          # image stem
    name: str           # winnow class name (before merging)
    x0: float
    y0: float
    x1: float
    y1: float
    score: float


def eval_classes(merge: dict[str, list[str]] | None = None, path: Path = CLASSES_YAML) -> tuple[list[str], dict[str, str]]:
    """(scored class names after merging, map from winnow name to scored name)."""
    spec = yaml.safe_load(Path(path).read_text())
    names = [spec["winnow"][i] for i in sorted(spec["winnow"])]
    merge = spec.get("eval_merge", {}) if merge is None else merge
    to = {n: n for n in names}
    for merged, members in merge.items():
        for m in members:
            to[m] = merged
    scored = list(dict.fromkeys(to[n] for n in names))
    return scored, to


def ground_truth(images_dir: Path, labels_dir: Path, names: list[str], to: dict[str, str], scored: list[str]) -> dict:
    """COCO ground-truth dict from images/ + labels/ (YOLO txt, class ids index `names`)."""
    cat_id = {n: i + 1 for i, n in enumerate(scored)}
    images, anns = [], []
    paths = sorted(Path(images_dir).glob("*.jpg"))
    # Header reads are latency-bound on network mounts: read sizes in parallel, keep order.
    with ThreadPoolExecutor(max_workers=32) as pool:
        sizes = list(pool.map(_size, paths))
    for img_id, (img, (w, h)) in enumerate(zip(paths, sizes), start=1):
        images.append({"id": img_id, "file_name": img.stem, "width": w, "height": h})
        lbl = Path(labels_dir) / f"{img.stem}.txt"
        if not lbl.exists():
            raise FileNotFoundError(f"no label file for {img.name}")
        for line in lbl.read_text().splitlines():
            if not line.strip():
                continue
            c, cx, cy, bw, bh = line.split()
            cx, cy, bw, bh = float(cx) * w, float(cy) * h, float(bw) * w, float(bh) * h
            anns.append({"id": len(anns) + 1, "image_id": img_id, "category_id": cat_id[to[names[int(c)]]],
                         "bbox": [cx - bw / 2, cy - bh / 2, bw, bh], "area": bw * bh, "iscrowd": 0})
    return {"images": images, "annotations": anns,
            "categories": [{"id": i, "name": n} for n, i in cat_id.items()]}


def score(gt: dict, detections: list[Detection], to: dict[str, str], only: list[str] | None = None) -> dict:
    """COCO AP per scored class and overall. `only` restricts to classes the model can produce."""
    cat_id = {c["name"]: c["id"] for c in gt["categories"]}
    img_id = {im["file_name"]: im["id"] for im in gt["images"]}
    only = list(cat_id) if only is None else only
    unknown = set(only) - set(cat_id)
    if unknown:
        raise ValueError(f"unknown scored classes {sorted(unknown)}")
    results = [{"image_id": img_id[d.image], "category_id": cat_id[to[d.name]],
                "bbox": [d.x0, d.y0, d.x1 - d.x0, d.y1 - d.y0], "score": d.score}
               for d in detections if to[d.name] in only]
    with contextlib.redirect_stdout(io.StringIO()):
        coco_gt = COCO()
        coco_gt.dataset = gt
        coco_gt.createIndex()
        coco_dt = coco_gt.loadRes(results) if results else None
    out = {"per_class": {}, "scored_classes": only}
    if coco_dt is None:
        out.update(map50=0.0, map50_95=0.0)
        out["per_class"] = {n: {"ap50": 0.0, "ap50_95": 0.0, "instances": _count(gt, cat_id[n])} for n in only}
        return out
    ev = COCOeval(coco_gt, coco_dt, "bbox")
    ev.params.catIds = [cat_id[n] for n in only]
    with contextlib.redirect_stdout(io.StringIO()):
        ev.evaluate()
        ev.accumulate()
    prec = ev.eval["precision"]   # [iou, recall, cat, area, maxdet]
    for k, n in enumerate(only):
        p_all = prec[:, :, k, 0, -1]
        p50 = prec[0, :, k, 0, -1]
        out["per_class"][n] = {"ap50": _mean(p50), "ap50_95": _mean(p_all), "instances": _count(gt, cat_id[n])}
    present = [n for n in only if out["per_class"][n]["instances"] > 0]
    out["map50"] = float(np.mean([out["per_class"][n]["ap50"] for n in present])) if present else 0.0
    out["map50_95"] = float(np.mean([out["per_class"][n]["ap50_95"] for n in present])) if present else 0.0
    return out


def _size(path: Path) -> tuple[int, int]:
    with Image.open(path) as im:
        return im.size


def _mean(a: np.ndarray) -> float:
    v = a[a > -1]
    return float(v.mean()) if v.size else 0.0


def _count(gt: dict, cid: int) -> int:
    return sum(1 for a in gt["annotations"] if a["category_id"] == cid)
