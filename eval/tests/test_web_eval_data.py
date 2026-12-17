import json
from pathlib import Path

from winnow_eval.web_eval_data import convert, main

RESULTS = Path(__file__).resolve().parents[1] / "results"


def test_keeps_every_point_and_summary_sorted_by_bytes():
    src = json.loads((RESULTS / "nexar-test.json").read_text())
    out = convert(src)
    assert out["meta"]["split"] == "test" and out["meta"]["commit"] == src["meta"]["commit"]
    assert set(out["methods"]) == set(src["results"])
    for name, m in src["results"].items():
        got = out["methods"][name]
        assert got["summary"] == m["summary"]
        assert len(got["points"]) == len(m["points"])
        xs = [p["bytes_fraction"] for p in got["points"]]
        assert xs == sorted(xs)
        # The same (bytes, recall) pairs, only reordered.
        assert sorted((p["bytes_fraction"], p["recall"]) for p in got["points"]) == sorted(
            (p["bytes_fraction"], p["recall"]) for p in m["points"]
        )
    assert "recall_low" in out["methods"]["random"]["points"][0]
    assert out["methods"]["winnow"]["summary_ci"] == src["results"]["winnow"]["summary_ci"]
    assert out["methods"]["random"]["seeds"] == src["results"]["random"]["seeds"]


def test_writes_every_run(tmp_path):
    assert main(["--out", str(tmp_path)]) == 0
    for run in ("nexar-test", "nexar-tune"):
        meta = json.loads((tmp_path / f"{run}.json").read_text())["meta"]
        assert meta["dataset"] == "nexar" and not meta.get("synthetic") and "drives" not in meta
    for run in ("nexar-cont1-test", "nexar-cont1-tune", "nexar-cont4-test", "nexar-cont4-tune"):
        meta = json.loads((tmp_path / f"{run}.json").read_text())["meta"]
        assert meta["dataset"] == run.rsplit("-", 1)[0] and meta["synthetic"] is True


def test_synthetic_run_keeps_false_alarms_and_how_the_drives_were_built():
    src = json.loads((RESULTS / "nexar-cont4-test.json").read_text())
    out = convert(src)
    assert out["meta"]["synthetic"] is True
    d = out["meta"]["drives"]
    assert d["rate_per_hour"] == 4 and d["count"] == 23 and d["positives_left_out"] == 19
    assert "clips" not in d  # the page needs the construction, not the clip order
    for name in ("winnow", "frame_diff", "random"):
        assert out["methods"][name]["summary"]["recall@fa5"] == src["results"][name]["summary"]["recall@fa5"]
        fa = sorted(p["fa_per_vehicle_day"] for p in out["methods"][name]["points"])
        assert fa == sorted(p["fa_per_vehicle_day"] for p in src["results"][name]["points"])
