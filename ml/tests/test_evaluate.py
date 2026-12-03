import pytest
from PIL import Image

from winnow_ml.evaluate import Detection, eval_classes, ground_truth, score

NAMES = ["pedestrian", "rider", "car", "bus", "truck", "two_wheeler", "bicycle", "autorickshaw", "animal"]


@pytest.fixture
def data(tmp_path):
    imgs, lbls = tmp_path / "images", tmp_path / "labels"
    imgs.mkdir(); lbls.mkdir()
    Image.new("RGB", (640, 360)).save(imgs / "a.jpg")
    Image.new("RGB", (640, 360)).save(imgs / "b.jpg")
    # a: a car 100x50 at (200,100)-(300,150), a rider; b: a pedestrian
    (lbls / "a.txt").write_text("2 0.390625 0.347222 0.156250 0.138889\n1 0.1 0.5 0.05 0.2\n")
    (lbls / "b.txt").write_text("0 0.5 0.5 0.1 0.3\n")
    scored, to = eval_classes()
    return ground_truth(imgs, lbls, NAMES, to, scored), scored, to


def box(img, name, cx, cy, w, h, s=0.9, W=640, H=360):
    return Detection(img, name, (cx - w / 2) * W, (cy - h / 2) * H, (cx + w / 2) * W, (cy + h / 2) * H, s)


def test_merge_names():
    scored, to = eval_classes()
    assert to["pedestrian"] == to["rider"] == "human"
    assert "human" in scored and "rider" not in scored


def test_perfect_detections_score_one(data):
    gt, scored, to = data
    dets = [box("a", "car", 0.390625, 0.347222, 0.15625, 0.138889), box("a", "rider", 0.1, 0.5, 0.05, 0.2),
            box("b", "pedestrian", 0.5, 0.5, 0.1, 0.3)]
    r = score(gt, dets, to, only=["human", "car"])
    assert r["per_class"]["car"]["ap50"] == pytest.approx(1.0)
    assert r["per_class"]["human"]["ap50_95"] == pytest.approx(1.0)
    assert r["per_class"]["human"]["instances"] == 2
    assert r["map50"] == pytest.approx(1.0)


def test_merged_class_ignores_pedestrian_rider_confusion(data):
    gt, scored, to = data
    # a model calling the rider a "pedestrian" is still right on the merged class
    dets = [box("a", "pedestrian", 0.1, 0.5, 0.05, 0.2), box("b", "pedestrian", 0.5, 0.5, 0.1, 0.3)]
    r = score(gt, dets, to, only=["human"])
    assert r["per_class"]["human"]["ap50"] == pytest.approx(1.0)


def test_shifted_box_fails_strict_iou(data):
    gt, scored, to = data
    dets = [box("a", "car", 0.390625 + 0.05, 0.347222, 0.15625, 0.138889)]   # IoU about 0.5
    r = score(gt, dets, to, only=["car"])
    assert 0 < r["per_class"]["car"]["ap50_95"] < 0.5


def test_no_detections_scores_zero_not_error(data):
    gt, scored, to = data
    assert score(gt, [], to, only=["car"])["map50"] == 0.0


def test_unknown_scored_class_rejected(data):
    gt, scored, to = data
    with pytest.raises(ValueError):
        score(gt, [], to, only=["spaceship"])
