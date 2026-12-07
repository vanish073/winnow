#pragma once
// Reads back the detections from a winnow_edge replay log (JSON lines written by run_replay), so the
// tracker can be re-run and tuned without running the detector again.

#include <string>
#include <vector>

#include "winnow/detector.hpp"

namespace winnow {

struct LoggedFrame {
  double t = 0;
  std::vector<Detection> dets;  // source pixels
};

struct LoggedGop {
  long index = 0;
  double t = 0;          // start (keyframe) time
  bool decoded = false;  // decoded in this run
  bool stage0 = false;   // what Stage 0 decided (or would have, in a run with Stage 0 off)
};

struct ReplayLog {
  int width = 0, height = 0;
  double fps = 0;
  std::vector<std::string> names;
  std::vector<LoggedFrame> frames;
  std::vector<LoggedGop> gops;  // empty for logs written before GOP lines carried "stage0"

  // The frames a run with Stage 0 on would have detected: those in GOPs with stage0 == true. Exact
  // for a log made with Stage 0 off, because frames are sampled on a fixed time grid and each GOP is
  // decoded from its own keyframe. Throws if the log has no GOP decisions.
  std::vector<LoggedFrame> stage0_frames() const;

  static ReplayLog read(const std::string& path);
  // One line of the log; lines of other types are ignored. Exposed for tests.
  void parse_line(const std::string& line);
};

}  // namespace winnow
