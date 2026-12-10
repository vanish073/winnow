#pragma once
// The edge replay pipeline, three threads:
//   reader:   real-speed packet replay -> GOP assembly -> ring buffer + clip cutting -> Stage 0 (sizes
//             only); never waits on analysis
//   analysis: decode chosen GOPs -> sample detect_fps frames -> letterbox
//   detector: latest-frame mailbox -> ONNX Runtime -> tracker -> risk -> clip trigger
// and, when clips are on, two more: a clip writer (stream copy to MP4) and a blur worker at the
// lowest CPU priority (faces and plates pixelated, re-encoded). Reports what a CPU-limited box can
// keep up with.

#include <cstdint>
#include <map>
#include <ostream>
#include <string>
#include <vector>

#include "winnow/clip.hpp"
#include "winnow/detector.hpp"
#include "winnow/privacy.hpp"
#include "winnow/risk.hpp"
#include "winnow/stage0.hpp"
#include "winnow/tracker.hpp"

namespace winnow {

struct ReplayConfig {
  std::string video;
  std::string model;
  double speed = 1.0;        // 1 = real time, 0 = as fast as possible
  double detect_fps = 5.0;   // frames offered to the detector per media second
  int decoder_threads = 1;
  DetectorConfig detector;
  TrackerConfig tracker;
  RiskConfig risk;
  std::string tracks_out;    // optional CSV of confirmed tracks matched in each detected frame
  Stage0Config stage0;
  double max_media_s = 0;    // stop after this much media time (0 = whole file)
  std::string speed_csv;     // optional t_s,speed_mps track for Stage 0's stopped-vehicle rule
  // Where and when (docs/SEARCH.md section 1): a t,lat,lon log over media time, whether its
  // positions are illustrative, and the RFC 3339 wall time of media time 0. Empty = not sent.
  std::string gps_csv;
  bool gps_illustrative = false;
  std::string start_time;
  ClipConfig clip;           // event clips (off unless clip.enabled)
  // With clips: queue each finished clip for upload in this SQLite database (uploader.hpp), with its
  // value and meta (docs/INGEST.md section 2). Empty = don't queue.
  std::string upload_db;
  std::string vehicle_id = "dev";
  // Edge config version the clip threshold came from (docs/VERIFIER.md section 4); 0 = none. Sent in
  // each queued clip's meta.
  int config_version = 0;
  PrivacyConfig privacy;     // face and plate blurring of clips (when clip.blur)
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
  // GOP's last packet was due its decoding finished; e2e_ms: capture time to tracked
  // detections; track_ms: tracker update time per frame.
  Percentiles infer_ms, e2e_ms, decode_ms_per_gop, lag_ms, analysis_lag_ms, track_ms;
  int64_t tracks_started = 0, tracks_confirmed = 0;
  std::map<std::string, int64_t> events;  // risk events per type
  double max_risk = 0;
  std::map<std::string, int64_t> detections;
  double cpu_user_s = 0, cpu_sys_s = 0;
  int64_t peak_rss_kb = 0;
  // Clips (when enabled). clips_missing_lead_up: clips whose asked-for lead-up the ring had dropped.
  // clip_ready_s: replay-clock seconds from the end of a clip's window to its final (blurred) file.
  // done_wall_s: wall time until the last clip was final (the replay itself ends at wall_s).
  int64_t triggers = 0, clips = 0, clips_missing_lead_up = 0, clip_bytes = 0, blurred_bytes = 0;
  int64_t ring_peak_bytes = 0, ring_evicted = 0, blur_backlog_max = 0, faces = 0, plates = 0, plate_fallbacks = 0;
  double blur_cpu_s = 0, done_wall_s = 0;
  Percentiles blur_s, clip_ready_s;
  double drop_rate() const { return frames_offered ? static_cast<double>(frames_dropped) / static_cast<double>(frames_offered) : 0; }
  bool realtime_ok(double max_lag_ms = 1000) const { return lag_ms.max <= max_lag_ms; }
};

// Runs the pipeline. When `log` is set, writes one JSON object per line: "gop" decisions,
// "det" frames (detections per detected frame) and a final "summary".
ReplayStats run_replay(const ReplayConfig& cfg, std::ostream* log = nullptr);

std::string to_json(const ReplayStats& s, const ReplayConfig& cfg);

// Tracks CSV (--tracks-out): this header, then one row per confirmed track matched in a frame.
inline constexpr const char* kTracksCsvHeader = "frame,t,id,class,score,x0,y0,x1,y1";
std::string tracks_csv_row(long frame, double t, const TrackState& s, const std::string& class_name);

// One risk event as a JSON object (the "event" lines of the log and of `winnow_edge risk`).
std::string event_json(const RiskEvent& e, const std::vector<std::string>& names);
// Exact text of a double (round-trips), used for media times in logs.
std::string exact_double(double v);

}  // namespace winnow
