// winnow_edge: the vehicle-side program.
//
//   winnow_edge --version
//   winnow_edge replay --video drive.mp4 --model models/winnow_yolo11n_int8.onnx [options]
//
// replay options:
//   --speed S          1 = real time (default), 0 = as fast as possible
//   --detect-fps F     frames offered to the detector per media second (default 5)
//   --threads N        ONNX Runtime intra-op threads (default 1)
//   --decoder-threads N  FFmpeg decoder threads (default 1)
//   --no-spin          disable ONNX Runtime spin-waiting
//   --no-stage0        decode every GOP
//   --max-seconds T    stop after T seconds of media
//   --speed-csv PATH   vehicle speed track (t_s,speed_mps) for Stage 0's stopped-vehicle rule
//   --log PATH         JSON lines: per-GOP decisions, per-frame detections, final summary
// Prints the summary as one JSON line on stdout. Exit code 3 if replay fell behind real time.
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>

#include "winnow/pipeline.hpp"
#include "winnow/version.hpp"

namespace {
[[noreturn]] void usage(const std::string& msg) {
  std::cerr << "winnow_edge: " << msg << "\nsee the header of apps/winnow_edge.cpp for usage\n";
  std::exit(2);
}
}  // namespace

int main(int argc, char** argv) {
  if (argc >= 2 && std::string(argv[1]) == "--version") {
    std::cout << "winnow-edge " << winnow::version() << '\n';
    return 0;
  }
  if (argc < 2 || std::string(argv[1]) != "replay") usage("expected --version or replay");

  winnow::ReplayConfig cfg;
  std::string log_path;
  for (int i = 2; i < argc; ++i) {
    const std::string a = argv[i];
    const auto val = [&]() -> std::string {
      if (i + 1 >= argc) usage("missing value for " + a);
      return argv[++i];
    };
    try {
      if (a == "--video") cfg.video = val();
      else if (a == "--model") cfg.model = val();
      else if (a == "--speed") cfg.speed = std::stod(val());
      else if (a == "--detect-fps") cfg.detect_fps = std::stod(val());
      else if (a == "--threads") cfg.detector.threads = std::stoi(val());
      else if (a == "--decoder-threads") cfg.decoder_threads = std::stoi(val());
      else if (a == "--no-spin") cfg.detector.spin = false;
      else if (a == "--no-stage0") cfg.stage0.enabled = false;
      else if (a == "--max-seconds") cfg.max_media_s = std::stod(val());
      else if (a == "--speed-csv") cfg.speed_csv = val();
      else if (a == "--log") log_path = val();
      else usage("unknown option " + a);
    } catch (const std::logic_error&) {
      usage("bad value for " + a);
    }
  }
  if (cfg.video.empty() || cfg.model.empty()) usage("--video and --model are required");

  std::ofstream log;
  if (!log_path.empty()) {
    log.open(log_path);
    if (!log) usage("can't write " + log_path);
  }
  try {
    const auto stats = winnow::run_replay(cfg, log_path.empty() ? nullptr : &log);
    std::cout << winnow::to_json(stats, cfg) << '\n';
    return cfg.speed > 0 && !stats.realtime_ok() ? 3 : 0;
  } catch (const std::exception& e) {
    std::cerr << "winnow_edge: " << e.what() << '\n';
    return 1;
  }
}
