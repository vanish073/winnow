from pathlib import Path

import pytest
from PIL import Image

from winnow_ml.classes import ClassMap, UnknownLabel
from winnow_ml.convert_voc import convert, survey_labels

XML = """<annotation><size><width>{w}</width><height>{h}</height></size>{objs}</annotation>"""
OBJ = "<object><name>{n}</name><bndbox><xmin>{x0}</xmin><ymin>{y0}</ymin><xmax>{x1}</xmax><ymax>{y1}</ymax></bndbox></object>"


def make_tree(root: Path, rel: str, w: int, h: int, objs: list[tuple]) -> None:
    (root / "Annotations" / rel).parent.mkdir(parents=True, exist_ok=True)
    (root / "JPEGImages" / rel).parent.mkdir(parents=True, exist_ok=True)
    body = "".join(OBJ.format(n=n, x0=a, y0=b, x1=c, y1=d) for n, a, b, c, d in objs)
    (root / "Annotations" / f"{rel}.xml").write_text(XML.format(w=w, h=h, objs=body))
    Image.new("RGB", (w, h), (90, 90, 90)).save(root / "JPEGImages" / f"{rel}.jpg")


def test_convert_maps_resizes_and_normalises(tmp_path):
    root, out = tmp_path / "idd", tmp_path / "out"
    make_tree(root, "seq1/frontFar/000001", 1920, 1080, [
        ("car", 960, 540, 1160, 640),          # 200x100 box centred at (1060, 590)
        ("autorickshaw", 0, 0, 100, 100),
        ("traffic sign", 10, 10, 20, 20),      # dropped
        ("person", -5, 100, 50, 300),          # clipped at x=0
        ("animal", 500, 500, 500.5, 700),      # degenerate after nothing -> width < 1
    ])
    (root / "train.txt").write_text("seq1/frontFar/000001\n")
    stats = convert(root, root / "train.txt", "train", out, "idd", workers=1)

    img = Image.open(out / "images" / "train" / "seq1__frontFar__000001.jpg")
    assert img.size == (640, 360)
    lines = (out / "labels" / "train" / "seq1__frontFar__000001.txt").read_text().splitlines()
    cmap = ClassMap("idd")
    assert lines[0] == f"{cmap.index['car']} 0.552083 0.546296 0.104167 0.092593"
    assert len(lines) == 3
    assert stats["boxes_per_class"] == {"car": 1, "autorickshaw": 1, "pedestrian": 1}
    assert stats["notes"] == {"dropped_label": 1, "clipped": 1, "degenerate": 1}


def test_unknown_label_fails(tmp_path):
    root = tmp_path / "idd"
    make_tree(root, "s/000001", 640, 480, [("spaceship", 1, 1, 50, 50)])
    (root / "val.txt").write_text("s/000001\n")
    with pytest.raises(UnknownLabel):
        convert(root, root / "val.txt", "val", tmp_path / "out", "idd", workers=1)


def test_size_mismatch_fails(tmp_path):
    root = tmp_path / "idd"
    make_tree(root, "s/000001", 640, 480, [("car", 1, 1, 50, 50)])
    Image.new("RGB", (800, 600)).save(root / "JPEGImages" / "s/000001.jpg")
    (root / "val.txt").write_text("s/000001\n")
    with pytest.raises(ValueError, match="XML says"):
        convert(root, root / "val.txt", "val", tmp_path / "out", "idd", workers=1)


def test_survey_lists_every_name(tmp_path):
    root = tmp_path / "idd"
    make_tree(root, "a/1", 100, 100, [("car", 1, 1, 9, 9), ("car", 2, 2, 8, 8), ("rider", 1, 1, 5, 5)])
    assert survey_labels(root) == {"car": 2, "rider": 1}
