# CPU-limited latency bench: docker run --cpus=N ... (see bench/run.sh)
FROM python:3.12-slim
# ONNX Runtime telemetry is on by default; keep it off.
ENV ORT_DISABLE_TELEMETRY=1
RUN pip install --no-cache-dir "onnxruntime==1.32.0" "numpy>=2" "pillow>=10" "onnx>=1.17" "sympy>=1.13"
WORKDIR /app
COPY winnow_ml /app/winnow_ml
ENTRYPOINT ["python", "-m", "winnow_ml.bench"]
