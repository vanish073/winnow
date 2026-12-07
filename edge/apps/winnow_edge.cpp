// winnow_edge: the vehicle-side program.
//
//   winnow_edge --version
//   winnow_edge replay --video drive.mp4 --model models/winnow_yolo11n_int8.onnx [options]
//   winnow_edge track --log replay.jsonl --tracks-out tracks.csv [tracker options]
//   winnow_edge risk (--log replay.jsonl | --logs list.txt) --out risk.jsonl [--stage0] [tracker and risk options]
//
// replay options:
//   --speed S          1 = real time (default), 0 = as fast as possible
//   --detect-fps F     frames offered to the detector per media second (default 5)
//   --threads N        ONNX Runtime intra-op threads (default 1)
//   --decoder-threads N  FFmpeg decoder threads (default 1)
//   --no-spin          disable ONNX Runtime spin-waiting
//   --stage0           let Stage 0 skip GOPs (off by default since S7; see stage0.hpp)
//   --no-stage0        decode every GOP (the default)
//   --max-seconds T    stop after T seconds of media
//   --speed-csv PATH   vehicle speed track (t_s,speed_mps) for Stage 0's stopped-vehicle rule
//   --tracks-out PATH  CSV of confirmed tracks matched in each detected frame (for MOT evaluation)
//   --conf C           detector confidence threshold (default 0.25)
//   --log PATH         JSON lines: video info, per-GOP decisions, per-frame detections and tracks, summary
// Prints the summary as one JSON line on stdout. Exit code 3 if replay fell behind real time.
//
// track: re-runs only the tracker on the detections saved in a replay log (for tuning).
//
// risk: re-runs the tracker and the risk rules on replay logs (for tuning the rules without running
// the detector again). --logs is a file with one log path per line. Writes one JSON line per log:
// {"log", "frames", "times", "risk", "events"}: the risk at every processed frame and the events.
//   --stage0           keep only the frames a run with Stage 0 on would have detected (needs a log made
//                      with --no-stage0, whose GOP lines carry the shadow decision)
//   --speed-csv PATH   ego speed (only with --log), for the wrong_side rule
//
// risk options (replay and risk), see RiskConfig in include/winnow/risk.hpp:
//   --risk-smooth-ttc 0|1  --risk-min-hits N  --risk-horizon Y  --risk-center-x X  --risk-bottom-half-width V
//   --risk-top-half-width V  --risk-ttc-safe S  --risk-ttc-critical S  --risk-ttc-min-height V  --risk-ahead-lateral V  --risk-closing-full-height V
//   --risk-cut-in-window S  --risk-cut-in-outside V  --risk-cut-in-inside V  --risk-cut-in-min-height V
//   --risk-cut-in-full-height V  --risk-ped-min-height V  --risk-ped-full-height V  --risk-animal-min-height V
//   --risk-animal-full-height V  --risk-hfov DEG  --risk-traffic left|right  --risk-oncoming-margin MPS
//   --risk-wrong-side-lateral V  --risk-wrong-side-min-height V  --risk-weave-window S  --risk-weave-min-speed V
//   --risk-weave-reversals N  --risk-weave-min-height V  --risk-weave-full-height V  --risk-presence-floor V
//   --risk-enter V  --risk-exit V  --risk-enter-frames N  --risk-exit-frames N  (all rules)
//   --risk-off a,b  --risk-only a,b  (event names)  --risk-weight-<event> W
//
// tracker options (replay and track):
//   --iou-min V  --center-gate V  --people-center-gate V  --size-ratio V  --birth-score V  --family-nms V  --people-nms V  --min-hits N  --max-misses N  --max-coast S
//   --kf-accel V  --kf-meas V  --report detection|filtered
//   (see TrackerConfig and KalmanNoise for meanings and defaults)
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>

#include "winnow/pipeline.hpp"
#include "winnow/replay_log.hpp"
#include "winnow/risk.hpp"
#include "winnow/speed_track.hpp"
#include "winnow/version.hpp"

namespace {
[[noreturn]] void usage(const std::string& msg) {
  std::cerr << "winnow_edge: " << msg << "\nsee the header of apps/winnow_edge.cpp for usage\n";
  std::exit(2);
}

// Returns true if `a` was a tracker option (consuming its value).
template <typename Val>
bool tracker_option(const std::string& a, Val&& val, winnow::TrackerConfig& t) {
  if (a == "--iou-min") t.iou_min = std::stof(val());
  else if (a == "--center-gate") t.center_gate = std::stof(val());
  else if (a == "--people-center-gate") t.people_center_gate = std::stof(val());
  else if (a == "--size-ratio") t.size_ratio_max = std::stof(val());
  else if (a == "--birth-score") t.birth_score = std::stof(val());
  else if (a == "--family-nms") t.family_nms_iou = std::stof(val());
  else if (a == "--people-nms") t.people_nms_iou = std::stof(val());
  else if (a == "--min-hits") t.min_hits = std::stoi(val());
  else if (a == "--max-misses") t.max_misses = std::stoi(val());
  else if (a == "--max-coast") t.max_coast_s = std::stod(val());
  else if (a == "--kf-accel") t.noise.accel = std::stod(val());
  else if (a == "--kf-meas") t.noise.meas_pos = std::stod(val());
  else if (a == "--report") {
    const std::string v = val();
    if (v != "detection" && v != "filtered") throw std::invalid_argument("--report detection|filtered");
    t.report_detection = v == "detection";
  }
  else return false;
  return true;
}

int replay(int argc, char** argv) {
  winnow::ReplayConfig cfg;
  std::string log_path;
  for (int i = 2; i < argc; ++i) {
    const std::string a = argv[i];
    const auto val = [&]() -> std::string {
      if (i + 1 >= argc) usage("missing value for " + a);
      return argv[++i];
    };
    try {
      if (tracker_option(a, val, cfg.tracker)) continue;
      if (a.rfind("--risk-", 0) == 0) {
        risk_option(a, val(), cfg.risk);
        continue;
      }
      if (a == "--video") cfg.video = val();
      else if (a == "--model") cfg.model = val();
      else if (a == "--speed") cfg.speed = std::stod(val());
      else if (a == "--detect-fps") cfg.detect_fps = std::stod(val());
      else if (a == "--threads") cfg.detector.threads = std::stoi(val());
      else if (a == "--decoder-threads") cfg.decoder_threads = std::stoi(val());
      else if (a == "--no-spin") cfg.detector.spin = false;
      else if (a == "--no-stage0") cfg.stage0.enabled = false;
      else if (a == "--stage0") cfg.stage0.enabled = true;
      else if (a == "--max-seconds") cfg.max_media_s = std::stod(val());
      else if (a == "--speed-csv") cfg.speed_csv = val();
      else if (a == "--tracks-out") cfg.tracks_out = val();
      else if (a == "--conf") cfg.detector.post.conf = std::stof(val());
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
  const auto stats = winnow::run_replay(cfg, log_path.empty() ? nullptr : &log);
  std::cout << winnow::to_json(stats, cfg) << '\n';
  return cfg.speed > 0 && !stats.realtime_ok() ? 3 : 0;
}

int track(int argc, char** argv) {
  winnow::TrackerConfig tcfg;
  std::string log_path, out_path;
  for (int i = 2; i < argc; ++i) {
    const std::string a = argv[i];
    const auto val = [&]() -> std::string {
      if (i + 1 >= argc) usage("missing value for " + a);
      return argv[++i];
    };
    try {
      if (tracker_option(a, val, tcfg)) continue;
      if (a == "--log") log_path = val();
      else if (a == "--tracks-out") out_path = val();
      else usage("unknown option " + a);
    } catch (const std::logic_error&) {
      usage("bad value for " + a);
    }
  }
  if (log_path.empty() || out_path.empty()) usage("--log and --tracks-out are required");
  const winnow::ReplayLog log = winnow::ReplayLog::read(log_path);
  tcfg.image_w = log.width;
  tcfg.image_h = log.height;
  winnow::Tracker tracker(tcfg, winnow::class_families(log.names));
  std::ofstream out(out_path);
  if (!out) usage("can't write " + out_path);
  out << winnow::kTracksCsvHeader << '\n';
  long rows = 0;
  for (const auto& f : log.frames) {
    const long frame = std::lround(f.t * log.fps);
    for (const auto& s : tracker.update(f.t, f.dets))
      if (s.confirmed && s.matched_now) {
        out << winnow::tracks_csv_row(frame, f.t, s, log.names[static_cast<size_t>(s.cls)]) << '\n';
        ++rows;
      }
  }
  if (!out.flush()) throw std::runtime_error("failed writing " + out_path);
  std::cout << "{\"frames\":" << log.frames.size() << ",\"rows\":" << rows
            << ",\"tracks_started\":" << tracker.tracks_started() << "}\n";
  return 0;
}
int risk(int argc, char** argv) {
  winnow::TrackerConfig tcfg;
  winnow::RiskConfig rcfg;
  std::string log_path, list_path, out_path, speed_csv;
  bool stage0 = false;
  for (int i = 2; i < argc; ++i) {
    const std::string a = argv[i];
    const auto val = [&]() -> std::string {
      if (i + 1 >= argc) usage("missing value for " + a);
      return argv[++i];
    };
    try {
      if (tracker_option(a, val, tcfg)) continue;
      if (a.rfind("--risk-", 0) == 0) {
        winnow::risk_option(a, val(), rcfg);
        continue;
      }
      if (a == "--log") log_path = val();
      else if (a == "--logs") list_path = val();
      else if (a == "--out") out_path = val();
      else if (a == "--stage0") stage0 = true;
      else if (a == "--speed-csv") speed_csv = val();
      else usage("unknown option " + a);
    } catch (const std::logic_error&) {
      usage("bad value for " + a);
    }
  }
  if (log_path.empty() == list_path.empty()) usage("give exactly one of --log and --logs");
  if (out_path.empty()) usage("--out is required");
  if (!speed_csv.empty() && log_path.empty()) usage("--speed-csv needs --log");
  std::vector<std::string> logs;
  if (!log_path.empty()) {
    logs.push_back(log_path);
  } else {
    std::ifstream list(list_path);
    if (!list) usage("can't read " + list_path);
    for (std::string line; std::getline(list, line);)
      if (!line.empty()) logs.push_back(line);
  }
  const winnow::SpeedTrack speed = speed_csv.empty() ? winnow::SpeedTrack() : winnow::SpeedTrack::load(speed_csv);
  std::ofstream out(out_path);
  if (!out) usage("can't write " + out_path);
  long events = 0;
  for (const std::string& path : logs) {
    const winnow::ReplayLog log = winnow::ReplayLog::read(path);
    winnow::TrackerConfig tc = tcfg;
    tc.image_w = log.width;
    tc.image_h = log.height;
    winnow::Tracker tracker(tc, winnow::class_families(log.names));
    winnow::RiskEngine engine(rcfg, log.names, log.width, log.height);
    const std::vector<winnow::LoggedFrame> frames = stage0 ? log.stage0_frames() : log.frames;
    std::string times = "[", risks = "[", evs = "[";
    const auto add_events = [&](const std::vector<winnow::RiskEvent>& v) {
      for (const auto& e : v) {
        evs += (evs.size() > 1 ? "," : "") + winnow::event_json(e, log.names);
        ++events;
      }
    };
    for (size_t k = 0; k < frames.size(); ++k) {
      const auto& f = frames[k];
      const double r = engine.update(f.t, tracker.update(f.t, f.dets), speed.at(f.t));
      times += (k ? "," : "") + winnow::exact_double(f.t);
      risks += (k ? "," : "") + winnow::exact_double(r);
      add_events(engine.take_finished());
    }
    add_events(engine.finish());
    std::string esc;
    for (char c : path) {
      if (c == '"' || c == '\\') esc += '\\';
      esc += c;
    }
    out << "{\"log\":\"" << esc << "\",\"frames\":" << frames.size() << ",\"times\":" << times
        << "],\"risk\":" << risks << "],\"events\":" << evs << "]}\n";
  }
  if (!out.flush()) throw std::runtime_error("failed writing " + out_path);
  std::cout << "{\"logs\":" << logs.size() << ",\"events\":" << events << "}\n";
  return 0;
}
}  // namespace

int main(int argc, char** argv) {
  const std::string cmd = argc >= 2 ? argv[1] : "";
  try {
    if (cmd == "--version") {
      std::cout << "winnow-edge " << winnow::version() << '\n';
      return 0;
    }
    if (cmd == "replay") return replay(argc, argv);
    if (cmd == "track") return track(argc, argv);
    if (cmd == "risk") return risk(argc, argv);
  } catch (const std::exception& e) {
    std::cerr << "winnow_edge: " << e.what() << '\n';
    return 1;
  }
  usage("expected --version, replay, track or risk");
}
