"""Winnow detector: data conversion, training, export."""

import os

# ONNX Runtime's wheels ship Microsoft telemetry, on by default; it queues events with local paths
# for upload. ORT reads this when it is first used, so it must be set before onnxruntime is imported.
os.environ["ORT_DISABLE_TELEMETRY"] = "1"
