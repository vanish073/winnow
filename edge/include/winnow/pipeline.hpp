#pragma once
// The edge replay pipeline, three threads:
//   reader:   real-speed packet replay -> GOP assembly -> Stage 0 (sizes only); never waits on analysis
//   analysis: decode chosen GOPs -> sample detect_fps frames -> letterbox
//   detector: latest-frame mailbox -> ONNX Runtime
// Reports what a CPU-limited box can keep up with.

#include <cstdint>
#include <map>
#include <ostream>
#include <string>
#include <vector>

#include "winnow/detector.hpp"
#include "winnow/stage0.hpp"

namespace winnow {

struct ReplayConfig {
  std::string video;
  std::string model;
  double speed = 1.0;        // 1 = real time, 0 = as fast as possible
  double detect_fps = 5.0;   // frames offered to the detector per media second
  int decoder_threads = 1;
  DetectorConfig detector;
  Stage0Config stage0;
  double max_media_s = 0;    // stop after this much media time (0 = whole file)
  std::string speed_csv;     // optional t_s,speed_mps track for Stage 0's stopped-vehicle rule
};

struct Percentiles {
  double p50 = 0, p90 = 0, p99 = 0, max = 0;
  size_t n = 0;
  static Percentiles of(std::vector<double> v);
};

struct ReplayStats {
  double media_s = 0, wall_s = 0;
  int64_t packets = 0, gops = 0, gops_decoded = 0;
  int64_t gops_overrun = 0;  // chosen by Stage 0 but discarded because analysis was 2 GOPs behind
  std::map<std::string, int64_t> stage0_reasons;
  int64_t frames_decoded = 0, frames_offered = 0, frames_detected = 0, frames_dropped = 0;
  // lag_ms: how late the reader (recording) handled each packet; analysis_lag_ms: how long after a
  // GOP's last packet was due its decoding finished; e2e_ms: capture time to detections.
  Percentiles infer_ms, e2e_ms, decode_ms_per_gop, lag_ms, analysis_lag_ms;
  std::map<std::string, int64_t> detections;
  double cpu_user_s = 0, cpu_sys_s = 0;
  int64_t peak_rss_kb = 0;
  double drop_rate() const { return frames_offered ? static_cast<double>(frames_dropped) / static_cast<double>(frames_offered) : 0; }
  bool realtime_ok(double max_lag_ms = 1000) const { return lag_ms.max <= max_lag_ms; }
};

// Runs the pipeline. When `log` is set, writes one JSON object per line: "gop" decisions,
// "det" frames (detections per detected frame) and a final "summary".
ReplayStats run_replay(const ReplayConfig& cfg, std::ostream* log = nullptr);

std::string to_json(const ReplayStats& s, const ReplayConfig& cfg);

}  // namespace winnow
