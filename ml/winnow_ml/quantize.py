"""Static INT8 quantization of an ONNX detector with ONNX Runtime (QDQ format).

Calibration images go through the same letterbox the detector uses at inference (640 px,
grey 114 padding, centred), so the calibrated activation ranges match deployment.
"""

import re
from pathlib import Path

import numpy as np
import onnx
from onnxruntime.quantization import (CalibrationDataReader, CalibrationMethod, QuantFormat, QuantType,
                                      quantize_static)
from onnxruntime.quantization.shape_inference import quant_pre_process
from PIL import Image

PAD = 114
CALIB_CHUNK = 16


def letterbox(img: Image.Image, size: int = 640) -> np.ndarray:
    """RGB image -> float32 [3, size, size] in [0, 1], aspect kept, centred on grey padding."""
    img = img.convert("RGB")
    w, h = img.size
    r = min(size / w, size / h)
    nw, nh = round(w * r), round(h * r)
    canvas = Image.new("RGB", (size, size), (PAD, PAD, PAD))
    canvas.paste(img.resize((nw, nh), Image.Resampling.BILINEAR), ((size - nw) // 2, (size - nh) // 2))
    return np.asarray(canvas, dtype=np.float32).transpose(2, 0, 1) / 255.0


class ImageReader(CalibrationDataReader):
    def __init__(self, images: list[Path], input_name: str, size: int):
        self._it = iter(images)
        self.input_name, self.size = input_name, size

    def get_next(self):
        p = next(self._it, None)
        if p is None:
            return None
        with Image.open(p) as im:
            return {self.input_name: letterbox(im, self.size)[None]}


def head_exclusions(model: onnx.ModelProto) -> list[str]:
    """Nodes of the detection head's decode step, to keep in float.

    The YOLO head ends by joining box coordinates (0-640 px) and class scores (0-1) into one tensor.
    One INT8 scale over both rounds every score to 0. Its convolution branches (cv2 = boxes,
    cv3 = classes) quantize fine. Everything else in the last module (DFL, decode, Sigmoid, Concat)
    stays float.
    """
    idx = [int(m.group(1)) for n in model.graph.node if (m := re.match(r"/model\.(\d+)/", n.name))]
    if not idx:
        raise ValueError("no /model.N/ node names: not an Ultralytics export?")
    last = f"/model.{max(idx)}/"
    return [n.name for n in model.graph.node
            if n.name.startswith(last) and not n.name.startswith((last + "cv2", last + "cv3"))]


def copy_metadata(src: Path, dst: Path) -> None:
    """Carry metadata_props (class names, stride, imgsz) from the fp32 model to the quantized one."""
    s, d = onnx.load(str(src)), onnx.load(str(dst))
    existing = {p.key for p in d.metadata_props}
    for p in s.metadata_props:
        if p.key not in existing:
            d.metadata_props.add(key=p.key, value=p.value)
    onnx.save(d, str(dst))


def quantize(fp32: Path, int8: Path, images: list[Path], size: int = 640,
             exclude_nodes: list[str] | None = None, method: str = "minmax") -> list[str]:
    if not images:
        raise ValueError("no calibration images")
    pre = int8.with_suffix(".pre.onnx")
    quant_pre_process(str(fp32), str(pre), skip_optimization=False)
    input_name = onnx.load(str(pre)).graph.input[0].name
    quantize_static(
        str(pre), str(int8), ImageReader(images, input_name, size),
        quant_format=QuantFormat.QDQ, activation_type=QuantType.QUInt8, weight_type=QuantType.QInt8,
        per_channel=True, nodes_to_exclude=exclude_nodes or [],
        calibrate_method={"minmax": CalibrationMethod.MinMax, "percentile": CalibrationMethod.Percentile,
                          "entropy": CalibrationMethod.Entropy}[method],
        # Fold activations into ranges/histograms every few images instead of holding all of them:
        # histogram methods otherwise keep every activation of every image and run out of memory.
        extra_options={"CalibMaxIntermediateOutputs": CALIB_CHUNK},
    )
    pre.unlink()
    copy_metadata(fp32, int8)
    return exclude_nodes or []
