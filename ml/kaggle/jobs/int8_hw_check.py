"""Kaggle job (CPU): record the CPU and test INT8 accuracy per configuration on it.

The U8S8 kernels in ONNX Runtime can saturate (int16 intermediates) on x86 CPUs without VNNI.
This runs the same small check as tests/test_quantize.py for each configuration on this CPU.
"""

import json
import subprocess
import sys
import tempfile
from pathlib import Path

from common import log
from tests.test_quantize import int8_max_error


def cpu() -> dict:
    flags = Path("/proc/cpuinfo").read_text()
    model = next(l.split(":", 1)[1].strip() for l in flags.splitlines() if l.startswith("model name"))
    return {"model": model, "avx2": " avx2 " in flags, "avx512_vnni": "avx512_vnni" in flags,
            "avx_vnni": " avx_vnni" in flags, "lscpu": subprocess.run(["lscpu"], capture_output=True, text=True).stdout[:400]}


def main() -> int:
    info = cpu()
    log("CPU " + json.dumps({k: v for k, v in info.items() if k != "lscpu"}))
    out = {"cpu": info, "max_rel_error": {}}
    for name, kw in (("u8s8", {"reduce_range": False}), ("s8s8", {"activations": "s8", "reduce_range": False}),
                     ("u8s8_reduce_range", {"reduce_range": True})):
        e = int8_max_error(Path(tempfile.mkdtemp()), **kw)
        out["max_rel_error"][name] = e
        log(f"{name}: max relative error {e:.4f} ({'OK' if e < 0.05 else 'SATURATED?'})")
    Path("/kaggle/working/int8_hw_check.json").write_text(json.dumps(out, indent=1))
    return 0


if __name__ == "__main__":
    sys.exit(main())
