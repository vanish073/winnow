"""Kaggle job: score a detector on IDD val with winnow_ml.evaluate.

Env: WINNOW_MODEL = "coco" (zero-shot yolo11n.pt) or a path/glob to trained weights;
     WINNOW_TAG = label for the output file.
Output: /kaggle/working/eval-<tag>.json
"""

import json
import os
import sys
from pathlib import Path

from common import find_dataset, local_split, log
from winnow_ml.classes import ClassMap
from winnow_ml.evaluate import Detection, eval_classes, ground_truth, score

OUT = Path(os.environ.get("WINNOW_OUT", "/kaggle/working"))
CONF = 0.001     # COCO-style: keep low-confidence boxes, AP integrates over them
IMGSZ = 640


def main() -> int:
    which = os.environ.get("WINNOW_MODEL", "coco")
    run(which, os.environ.get("WINNOW_TAG", which), os.environ.get("WINNOW_DEVICE", "0"))
    return 0


def run(which: str, tag: str, device: str = "0", split: str = "val", stems: list[str] | None = None) -> dict:
    """Score one model on an IDD split (val unless selecting a setting); device "cpu" for ONNX/INT8.

    `stems` restricts scoring to those images (used to select settings on held-out train images)."""
    from ultralytics import YOLO

    ds = local_split(find_dataset(), split)
    names = ClassMap("idd").names
    scored, to = eval_classes()
    gt = ground_truth(ds / "images" / split, ds / "labels" / split, names, to, scored)
    if stems is not None:
        keep_stems = set(stems)
        gt["images"] = [im for im in gt["images"] if im["file_name"] in keep_stems]
        keep = {im["id"] for im in gt["images"]}
        gt["annotations"] = [a for a in gt["annotations"] if a["image_id"] in keep]
    limit = int(os.environ.get("WINNOW_VAL_LIMIT", "0"))   # pipeline tests only; reported runs use all
    if limit:
        gt["images"] = gt["images"][:limit]
        keep = {im["id"] for im in gt["images"]}
        gt["annotations"] = [a for a in gt["annotations"] if a["image_id"] in keep]
    log(f"ground truth: {len(gt['images'])} images, {len(gt['annotations'])} boxes" + (" (LIMITED)" if limit else ""))

    if which == "coco":
        model = YOLO("yolo11n.pt")
        cmap = ClassMap("coco")
        to_name = {int(k): v for k, v in cmap.map.items()}
        producible = sorted({to[v] for v in to_name.values()}, key=scored.index)
    else:
        # A file name like "last.pt" is searched for under the mounted inputs; it must be unique.
        weights = [Path(which)] if Path(which).is_file() else sorted(Path("/kaggle/input").rglob(which))
        if len(weights) != 1:
            raise SystemExit(f"weights {which}: found {weights}")
        model = YOLO(str(weights[0]))
        if list(model.names.values()) != names:
            raise SystemExit(f"model classes {list(model.names.values())} != {names}")
        to_name = dict(enumerate(names))
        producible = scored
    log(f"model {which}; scored classes {producible}")

    dets = []
    imgs = sorted((ds / "images" / split).glob("*.jpg"))
    if stems is not None:
        imgs = [p for p in imgs if p.stem in keep_stems]
    if limit:
        imgs = imgs[:limit]
    for i in range(0, len(imgs), 64):
        for r in model.predict([str(p) for p in imgs[i:i + 64]], imgsz=IMGSZ, conf=CONF, max_det=300,
                               device=device, half=device != "cpu", verbose=False):
            stem = Path(r.path).stem
            for (x0, y0, x1, y1), c, s in zip(r.boxes.xyxy.tolist(), r.boxes.cls.tolist(), r.boxes.conf.tolist()):
                if int(c) in to_name:
                    dets.append(Detection(stem, to_name[int(c)], x0, y0, x1, y1, s))
        if i % 1280 == 0:
            log(f"predicted {i + len(imgs[i:i + 64])}/{len(imgs)}")
    result = score(gt, dets, to, only=producible)
    result.update(model=which, imgsz=IMGSZ, conf=CONF, images=len(imgs), device=device, limited=bool(limit), split=split)
    if which == "coco":
        result["not_in_model"] = [n for n in scored if n not in producible]
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT / f"eval-{tag}.json").write_text(json.dumps(result, indent=1))
    log(json.dumps({k: result[k] for k in ("map50", "map50_95")}))
    for n, v in result["per_class"].items():
        log(f"  {n:13s} AP50 {v['ap50']:.3f}  AP50-95 {v['ap50_95']:.3f}  n={v['instances']}")
    return result


if __name__ == "__main__":
    sys.exit(main())
