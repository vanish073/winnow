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


def test_writes_both_runs(tmp_path):
    assert main(["--out", str(tmp_path)]) == 0
    for run in ("nexar-test", "nexar-tune"):
        assert json.loads((tmp_path / f"{run}.json").read_text())["meta"]["dataset"] == "nexar"
