import numpy as np
import onnx
import onnxruntime as ort
import pytest
from onnx import TensorProto, helper, numpy_helper
from PIL import Image

from winnow_ml.quantize import PAD, head_exclusions, letterbox, quantize


def test_letterbox_geometry_and_padding():
    img = Image.new("RGB", (1280, 720), (255, 0, 0))
    x = letterbox(img, 640)
    assert x.shape == (3, 640, 640) and x.dtype == np.float32
    # 1280x720 -> 640x360, centred: rows 140..499 are image, the rest grey padding
    assert x[0, 0, 0] == pytest.approx(PAD / 255) and x[0, 139, 320] == pytest.approx(PAD / 255)
    assert x[0, 140, 320] == pytest.approx(1.0) and x[1, 499, 320] == pytest.approx(0.0)
    assert x[0, 500, 320] == pytest.approx(PAD / 255)


def tiny_model(path, size=32):
    rng = np.random.default_rng(0)
    w = numpy_helper.from_array(rng.normal(0, 0.2, (4, 3, 3, 3)).astype(np.float32), "w")
    b = numpy_helper.from_array(np.zeros(4, np.float32), "b")
    node = [helper.make_node("Conv", ["images", "w", "b"], ["c"], pads=[1, 1, 1, 1]),
            helper.make_node("Relu", ["c"], ["output0"])]
    g = helper.make_graph(node, "tiny", [helper.make_tensor_value_info("images", TensorProto.FLOAT, [1, 3, size, size])],
                          [helper.make_tensor_value_info("output0", TensorProto.FLOAT, [1, 4, size, size])], [w, b])
    m = helper.make_model(g, opset_imports=[helper.make_opsetid("", 17)])
    m.ir_version = 8
    m.metadata_props.add(key="names", value="{0: 'pedestrian'}")
    onnx.save(m, str(path))


@pytest.mark.parametrize("method", ["minmax", "percentile", "entropy"])
def test_every_calibration_method_runs_in_chunks(tmp_path, method, monkeypatch):
    import winnow_ml.quantize as q
    monkeypatch.setattr(q, "CALIB_CHUNK", 3)   # fewer than the 8 images: forces several chunks
    fp32 = tmp_path / "m.onnx"
    tiny_model(fp32)
    rng = np.random.default_rng(2)
    imgs = []
    for i in range(8):
        p = tmp_path / f"c{i}.jpg"
        Image.fromarray(rng.integers(0, 255, (24, 40, 3), dtype=np.uint8)).save(p)
        imgs.append(p)
    quantize(fp32, tmp_path / "q.onnx", imgs, size=32, method=method)
    assert any(n.op_type == "QuantizeLinear" for n in onnx.load(str(tmp_path / "q.onnx")).graph.node)


def test_quantize_keeps_outputs_close_and_metadata(tmp_path):
    fp32, int8 = tmp_path / "m.onnx", tmp_path / "m_int8.onnx"
    tiny_model(fp32)
    rng = np.random.default_rng(1)
    imgs = []
    for i in range(8):
        p = tmp_path / f"c{i}.jpg"
        Image.fromarray(rng.integers(0, 255, (24, 40, 3), dtype=np.uint8)).save(p)
        imgs.append(p)
    quantize(fp32, int8, imgs, size=32)

    q = onnx.load(str(int8))
    assert any(n.op_type == "QuantizeLinear" for n in q.graph.node)
    assert {p.key: p.value for p in q.metadata_props}["names"] == "{0: 'pedestrian'}"
    with Image.open(imgs[0]) as im:
        x = letterbox(im, 32)[None]
    a = ort.InferenceSession(str(fp32)).run(None, {"images": x})[0]
    b = ort.InferenceSession(str(int8)).run(None, {"images": x})[0]
    assert np.abs(a - b).max() < 0.05 * max(1.0, np.abs(a).max())


def test_no_calibration_images_rejected(tmp_path):
    fp32 = tmp_path / "m.onnx"
    tiny_model(fp32)
    with pytest.raises(ValueError):
        quantize(fp32, tmp_path / "q.onnx", [], size=32)


def test_head_exclusions_keep_decode_float_and_quantize_head_convs():
    names = ["/model.0/conv/Conv", "/model.22/cv1/conv/Conv", "/model.23/cv2.0/cv2.0.0/conv/Conv",
             "/model.23/cv3.1/cv3.1.2/Conv", "/model.23/dfl/conv/Conv", "/model.23/Concat_3",
             "/model.23/Sigmoid", "/model.23/Mul_2"]
    g = helper.make_graph([helper.make_node("Identity", ["x"], [f"y{i}"], name=n) for i, n in enumerate(names)],
                          "g", [helper.make_tensor_value_info("x", TensorProto.FLOAT, [1])], [])
    ex = head_exclusions(helper.make_model(g))
    assert ex == ["/model.23/dfl/conv/Conv", "/model.23/Concat_3", "/model.23/Sigmoid", "/model.23/Mul_2"]


def test_head_exclusions_rejects_foreign_graph(tmp_path):
    tiny_model(tmp_path / "m.onnx")
    with pytest.raises(ValueError):
        head_exclusions(onnx.load(str(tmp_path / "m.onnx")))
