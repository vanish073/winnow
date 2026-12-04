"""Static INT8 quantization of an ONNX detector with ONNX Runtime (QDQ format).

Calibration images go through the same letterbox the detector uses at inference (640 px,
grey 114 padding, centred), so the calibrated activation ranges match deployment.
"""

import contextlib
import importlib
import re
from pathlib import Path

import numpy as np
import onnx
from onnxruntime.quantization import (CalibrationDataReader, CalibrationMethod, QuantFormat, QuantType,
                                      quantize_static)
from onnxruntime.quantization.shape_inference import quant_pre_process

# The package re-exports a function named `quantize` that hides this submodule as an attribute.
ort_quantize = importlib.import_module("onnxruntime.quantization.quantize")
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


class _Chunk(CalibrationDataReader):
    """At most `n` items from another reader."""

    def __init__(self, first, rest: CalibrationDataReader, n: int):
        self.first, self.rest, self.left = first, rest, n

    def get_next(self):
        if self.left == 0:
            return None
        self.left -= 1
        if self.first is not None:
            item, self.first = self.first, None
            return item
        return self.rest.get_next()


@contextlib.contextmanager
def _chunked_calibration(n: int):
    """Feed the calibrator `n` images per collect_data call (bounded memory).

    ORT's own CalibMaxIntermediateOutputs is not usable: histogram calibrators ignore it, and in
    ORT 1.32.0 (checked) MinMax *discards* each full chunk (clear without compute), keeping only the last
    partial one (BUGS.md #24). Repeated collect_data calls are correct for both kinds: MinMax
    merges ranges in compute_data, histogram collectors merge histograms.
    """
    original = ort_quantize.create_calibrator

    def create(*args, **kwargs):
        cal = original(*args, **kwargs)
        collect = cal.collect_data

        def collect_in_chunks(reader):
            while (first := reader.get_next()) is not None:
                collect(_Chunk(first, reader, n))

        cal.collect_data = collect_in_chunks
        return cal

    ort_quantize.create_calibrator = create
    try:
        yield
    finally:
        ort_quantize.create_calibrator = original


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
             exclude_nodes: list[str] | None = None, method: str = "minmax",
             activations: str = "u8", reduce_range: bool = True) -> list[str]:
    """`activations` u8 (U8S8) or s8 (S8S8). `reduce_range` (default on) quantizes weights to 7 bits.

    Without it, ORT's x86 INT8 kernels saturate their int16 intermediates on CPUs without VNNI, and
    the same model gives different answers on different machines. S8S8 does not help: on x86 it is
    computed through the same U8S8 path. Measured on a no-VNNI Xeon: max relative error 0.127 for
    U8S8 and S8S8, 0.015 with reduce_range (BUGS.md #25)."""
    if not images:
        raise ValueError("no calibration images")
    pre = int8.with_suffix(".pre.onnx")
    quant_pre_process(str(fp32), str(pre), skip_optimization=False)
    input_name = onnx.load(str(pre)).graph.input[0].name
    with _chunked_calibration(CALIB_CHUNK):
        quantize_static(
            str(pre), str(int8), ImageReader(images, input_name, size),
            quant_format=QuantFormat.QDQ, weight_type=QuantType.QInt8,
            activation_type={"u8": QuantType.QUInt8, "s8": QuantType.QInt8}[activations],
            per_channel=True, reduce_range=reduce_range, nodes_to_exclude=exclude_nodes or [],
            calibrate_method={"minmax": CalibrationMethod.MinMax, "percentile": CalibrationMethod.Percentile,
                              "entropy": CalibrationMethod.Entropy}[method],
        )
    pre.unlink()
    copy_metadata(fp32, int8)
    return exclude_nodes or []
