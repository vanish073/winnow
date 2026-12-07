#pragma once
// ONNX Runtime environment with telemetry off (internal to the edge library).

#include <onnxruntime_cxx_api.h>

#include <cstdlib>

namespace winnow {

// ONNX Runtime's Linux packages ship Microsoft telemetry, on by default: it queues events (including
// local file paths) in ~/.cache/Microsoft/DeveloperTools/.onnxruntime/ for upload. ORT reads
// ORT_DISABLE_TELEMETRY when its environment is created, so set it first; then disable events too
// (docs/BUGS.md #27).
inline Ort::Env make_ort_env() {
  ::setenv("ORT_DISABLE_TELEMETRY", "1", 1);
  Ort::Env env{ORT_LOGGING_LEVEL_WARNING, "winnow"};
  env.DisableTelemetryEvents();
  return env;
}

// Single-threaded CPU session options used by every model on the edge.
inline Ort::SessionOptions edge_session_options(int threads, bool spin) {
  Ort::SessionOptions so;
  so.SetIntraOpNumThreads(threads);
  so.SetInterOpNumThreads(1);
  so.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
  so.AddConfigEntry("session.intra_op.allow_spinning", spin ? "1" : "0");
  return so;
}

}  // namespace winnow
