"""Make YuNet's input size dynamic, so the edge runs it on the full frame.

    uvx --with onnx --with onnxruntime --with numpy python -I make_yunet_dynamic.py \
        face_detection_yunet_2023mar.onnx face_detection_yunet_2023mar_dynamic.onnx

Input: face_detection_yunet_2023mar.onnx from OpenCV Zoo (https://huggingface.co/opencv/face_detection_yunet,
MIT licence, LICENSE-yunet), SHA-256 8f2383e4dd3cfbb4553ea8718107fc0423210dc964f9f4280604804ed2552fa4.
The ONNX file declares a fixed 640x640 input, but the graph itself has no fixed sizes: OpenCV runs it at
any size (opencv_zoo issue 44). Only the declared input/output shapes change; the weights don't. The
script checks that outputs at 640x640 are bit-identical to the original and that 1280x736 runs.
"""

import hashlib
import sys

import numpy as np
import onnx
import onnxruntime as ort

SRC_SHA256 = "8f2383e4dd3cfbb4553ea8718107fc0423210dc964f9f4280604804ed2552fa4"


def main(src: str, dst: str) -> None:
    with open(src, "rb") as f:
        if hashlib.sha256(f.read()).hexdigest() != SRC_SHA256:
            raise SystemExit(f"{src} is not the expected YuNet 2023mar file")
    m = onnx.load(src)
    dims = m.graph.input[0].type.tensor_type.shape.dim
    dims[2].dim_param, dims[3].dim_param = "height", "width"
    for o in m.graph.output:
        o.type.tensor_type.shape.dim[1].dim_param = "anchors_" + o.name.split("_")[-1]
    del m.graph.value_info[:]
    onnx.checker.check_model(m)
    onnx.save(m, dst)

    new = ort.InferenceSession(dst, providers=["CPUExecutionProvider"])
    ref = ort.InferenceSession(src, providers=["CPUExecutionProvider"])
    x = np.random.default_rng(0).uniform(0, 255, (1, 3, 640, 640)).astype(np.float32)
    for a, b in zip(new.run(None, {"input": x}), ref.run(None, {"input": x}), strict=True):
        if not np.array_equal(a, b):
            raise SystemExit("outputs differ from the original at 640x640")
    out = dict(zip([o.name for o in new.get_outputs()], new.run(None, {"input": np.zeros((1, 3, 736, 1280), np.float32)})))
    assert out["cls_8"].shape == (1, 92 * 160, 1) and out["cls_32"].shape == (1, 23 * 40, 1)
    with open(dst, "rb") as f:
        print(dst, hashlib.sha256(f.read()).hexdigest())


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
