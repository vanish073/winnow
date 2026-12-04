# Test data

`parity_synthetic.txt`: 64 raw output values of `models/winnow_yolo11n_int8.onnx`, computed with Python
ONNX Runtime 1.32.0 (1 intra-op thread) on a synthetic input, x[c,y,x] = ((7x + 13y + 29c) mod 256) / 255.
`tests/test_detector.cpp` runs the same input through the C++ session and compares. Regenerate only when
the model changes:

```
cd edge && ../ml/.venv/bin/python - <<'PY'
import numpy as np, onnxruntime as ort
so = ort.SessionOptions(); so.intra_op_num_threads = 1
s = ort.InferenceSession("models/winnow_yolo11n_int8.onnx", so, providers=["CPUExecutionProvider"])
c, y, x = np.meshgrid(np.arange(3), np.arange(640), np.arange(640), indexing="ij")
inp = (((x * 7 + y * 13 + c * 29) % 256) / 255.0).astype(np.float32)[None]
out = s.run(None, {"images": inp})[0][0]; flat = out.reshape(-1)
idx = sorted(set(np.random.default_rng(0).integers(0, out.size, 64).tolist()))
with open("tests/data/parity_synthetic.txt", "w") as f:
    f.write(f"# ORT {ort.__version__} Python reference: input x[c,y,x] = ((7x + 13y + 29c) mod 256) / 255; output {out.shape[0]}x{out.shape[1]}\n")
    f.writelines(f"{i} {flat[i]:.6f}\n" for i in idx)
PY
```

No dashcam frames are stored here: real frames would contain unblurred faces and plates.
