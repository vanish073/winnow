"""Kaggle environment check for Winnow S3: GPU, internet, disk, Python packages."""
import json
import os
import shutil
import subprocess
import sys
import urllib.request

report = {"python": sys.version.split()[0]}
try:
    report["gpu"] = subprocess.run(
        ["nvidia-smi", "--query-gpu=name,memory.total", "--format=csv,noheader"],
        capture_output=True, text=True, check=True).stdout.strip()
except Exception as exc:
    report["gpu"] = f"none ({exc.__class__.__name__})"
try:
    with urllib.request.urlopen("https://pypi.org/pypi/ultralytics/json", timeout=15) as r:
        report["internet"] = "ok, ultralytics latest " + json.load(r)["info"]["version"]
except Exception as exc:
    report["internet"] = f"blocked ({exc.__class__.__name__})"
for path in ("/kaggle/working", "/kaggle/temp", "/tmp", "/"):
    if os.path.exists(path):
        u = shutil.disk_usage(path)
        report[f"disk {path}"] = f"{u.free / 1e9:.0f} GB free of {u.total / 1e9:.0f} GB"
report["cpus"] = os.cpu_count()
with open("/proc/meminfo") as f:
    report["ram"] = f.readline().split()[1] + " kB"
for pkg in ("torch", "ultralytics", "onnx", "onnxruntime"):
    try:
        mod = __import__(pkg)
        report[pkg] = getattr(mod, "__version__", "present")
    except ImportError:
        report[pkg] = "not installed"
print(json.dumps(report, indent=1))
