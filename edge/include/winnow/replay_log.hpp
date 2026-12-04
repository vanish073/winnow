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

struct ReplayLog {
  int width = 0, height = 0;
  double fps = 0;
  std::vector<std::string> names;
  std::vector<LoggedFrame> frames;

  static ReplayLog read(const std::string& path);
  // One line of the log; lines of other types are ignored. Exposed for tests.
  void parse_line(const std::string& line);
};

}  // namespace winnow
