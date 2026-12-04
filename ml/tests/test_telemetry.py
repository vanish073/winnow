"""ONNX Runtime ships Microsoft telemetry, on by default. Importing winnow_ml must keep it off."""

import os
import subprocess
import sys
from pathlib import Path

SCRIPT = """
import sys
import winnow_ml  # sets ORT_DISABLE_TELEMETRY before onnxruntime is imported
import numpy as np, onnx, onnxruntime as ort
from onnx import helper, TensorProto
g = helper.make_graph([helper.make_node("Identity", ["x"], ["y"])], "g",
                      [helper.make_tensor_value_info("x", TensorProto.FLOAT, [1])],
                      [helper.make_tensor_value_info("y", TensorProto.FLOAT, [1])])
m = helper.make_model(g, opset_imports=[helper.make_opsetid("", 17)])
s = ort.InferenceSession(m.SerializeToString(), providers=["CPUExecutionProvider"])
assert s.run(None, {"x": np.ones(1, np.float32)})[0][0] == 1
"""


def run_in_fresh_home(tmp_path: Path, script: str) -> list[Path]:
    env = {k: v for k, v in os.environ.items() if k != "ORT_DISABLE_TELEMETRY"}
    env.update(HOME=str(tmp_path), XDG_CACHE_HOME=str(tmp_path / ".cache"))
    subprocess.run([sys.executable, "-c", script], env=env, check=True)
    return [p for p in tmp_path.rglob("*") if "onnxruntime" in str(p)]


def test_no_telemetry_store_after_inference(tmp_path):
    # Without the opt-out, this same script leaves .cache/Microsoft/DeveloperTools/.onnxruntime/
    # onnxruntime.db behind (checked once by hand, docs/BUGS.md #27; not a test, as it would
    # switch telemetry on).
    assert run_in_fresh_home(tmp_path, SCRIPT) == []

