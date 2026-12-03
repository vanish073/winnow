import pytest
import yaml

from winnow_ml.classes import CLASSES_YAML, ClassMap, UnknownLabel

SPEC = yaml.safe_load(CLASSES_YAML.read_text())


@pytest.mark.parametrize("source", ["idd", "uvh26", "coco"])
def test_every_source_loads(source):
    ClassMap(source)


def test_idd_covers_every_winnow_class():
    assert set(ClassMap("idd").map.values()) == set(SPEC["winnow"].values())


def test_coco_ids_are_valid_and_lack_autorickshaw():
    cmap = ClassMap("coco")
    assert all(0 <= int(k) < 80 for k in cmap.map)
    assert "autorickshaw" not in cmap.map.values()


def test_eval_merge_names_are_classes():
    for members in SPEC["eval_merge"].values():
        assert set(members) <= set(SPEC["winnow"].values())


def test_lookup_rules():
    cmap = ClassMap("idd")
    assert cmap.names[cmap.lookup("motorcycle")] == "two_wheeler"
    assert cmap.lookup("traffic sign") is None
    with pytest.raises(UnknownLabel):
        cmap.lookup("Car")   # case matters: a surprise spelling must fail, not vanish
