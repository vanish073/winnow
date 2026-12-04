from PIL import Image

from tests.test_quantize import tiny_model
from winnow_ml.bench import bench


def test_bench_reports_sane_percentiles(tmp_path):
    tiny_model(tmp_path / "m.onnx")
    Image.new("RGB", (64, 48)).save(tmp_path / "f.jpg")
    r = bench(tmp_path / "m.onnx", threads=1, frames=30, images=[tmp_path / "f.jpg"], warmup=2)
    assert r["imgsz"] == 32 and r["frames"] == 30
    assert 0 < r["ms_p50"] <= r["ms_p90"] <= r["ms_p99"]


def test_summary_medians_ranges_and_busy_flag():
    import json

    from winnow_ml.bench_summary import summarise
    rows = [{"model": "m", "cpus": 1, "spin": True, "ms_p50": v, "ms_p90": v * 2, "bg_cpu_pct": c}
            for v, c in ((100, 2), (140, 5), (120, 25))]
    (r,) = summarise([json.dumps(x) for x in rows])
    assert (r["ms_p50_median"], r["ms_p50_min"], r["ms_p50_max"], r["rounds"]) == (120, 100, 140, 3)
    assert r["busy"] is True and r["fps"] == 8.3


def test_runs_without_background_measurement_count_as_busy():
    import json

    from winnow_ml.bench_summary import summarise
    (r,) = summarise([json.dumps({"model": "m", "cpus": 1, "spin": True, "ms_p50": 50, "ms_p90": 60, "load_before": 0.2})])
    assert r["busy"] is True   # old format: background unknown, so not claimed quiet
