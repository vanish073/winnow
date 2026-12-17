// winnow_edge: the vehicle-side program.
//
//   winnow_edge --version
//   winnow_edge replay --video drive.mp4 --model models/winnow_yolo11n_int8.onnx [options]
//   winnow_edge track --log replay.jsonl --tracks-out tracks.csv [tracker options]
//   winnow_edge risk (--log replay.jsonl | --logs list.txt) --out risk.jsonl [--stage0] [tracker and risk options]
//   winnow_edge blur --in clip.mp4 --out blurred.mp4 --face-model F --plate-model P [privacy options]
//   winnow_edge upload-add --db queue.sqlite --file clip.mp4 --value V [--button] [--t T]
//   winnow_edge upload --db queue.sqlite --server URL [scheduler options] [--wait] [--log-file PATH]
//   winnow_edge config-sync --db queue.sqlite --server URL   (fetch the latest edge config, S11)
//   winnow_edge upload-sim --days days.csv --clips clips.csv [scheduler options] [--rtt-ms N] [--cut-after S]
//     days.csv: day,trace (trace CSVs driven on each day, in order); clips.csv: day,t,id,value,bytes,button.
//     Writes the simulation's JSON lines to stdout (include/winnow/upload_sim.hpp).
//
// upload (S9, docs/UPLOAD.md): offers pending clips to the scheduler and uploads admitted ones with
// the resumable protocol. Exit 0 when the queue is empty, 4 when the day's budget is spent (without
// --wait; with --wait it keeps running and waits for clips and for the next day).
// scheduler options (SchedulerConfig in include/winnow/scheduler.hpp):
//   --budget-mib N  --day-hours H  --reserve F  --reserve-min-mib N  --severity-risk V  --chunk-kib N
//   --density-lo D  --density-hi D  (value per MiB)  --request-overhead BYTES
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
//   --clips DIR        cut event clips into DIR (off unless given): ring buffer, rising-edge trigger on
//                      the frame risk, [t - pre, t + post] snapped to GOPs, stream copy, then blur
//   --clip-threshold V frame risk that triggers a clip (default 0.393624, see ClipConfig in clip.hpp)
//   --clip-pre S  --clip-post S  --clip-gap S   lead-up, after-time and minimum trigger gap (15, 5, 5)
//   --ring-mib N       ring buffer budget for compressed video (default 32)
//   --no-blur          write the cut clips only (no face/plate blurring)
//   --keep-raw         keep the unblurred cuts next to the blurred clips (local spot checks only)
//   --button-at T      the driver presses the clip button at media time T s (repeatable, in order)
//   --upload-db PATH   queue every finished clip for upload in this SQLite queue (then run `upload`)
//   --vehicle-id ID    vehicle name sent with queued clips (default dev)
//   --gps PATH         position log "t,lat,lon" over media time; each queued clip's meta gets the
//                      position at its first trigger (docs/SEARCH.md section 1)
//   --gps-illustrative the log's positions are made up (a demo route), and are labelled so
//   --start-time T     RFC 3339 wall time of media time 0, with offset; sets each clip's recorded_at
// Prints the summary as one JSON line on stdout. Exit code 3 if replay fell behind real time.
//
// privacy options (replay with --clips, and blur), see PrivacyConfig in include/winnow/privacy.hpp:
//   --face-model PATH  --plate-model PATH  (required when blurring)
//   --vehicle-model PATH  two-wheeler and auto-rickshaw fallback bands (replay uses --model unless given;
//                      blur: none unless given)
//   --face-score V  --plate-score V  --blur-fps F  --blur-hold S  --blur-grow V  --blur-min-block N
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
#include <iomanip>
#include <iostream>
#include <map>
#include <string>
#include <vector>

extern "C" {
#include <libavutil/log.h>
}

#include "winnow/pipeline.hpp"
#include "winnow/privacy.hpp"
#include "winnow/replay_log.hpp"
#include "winnow/risk.hpp"
#include "winnow/speed_track.hpp"
#include "winnow/upload_sim.hpp"
#include "winnow/uploader.hpp"
#include "winnow/version.hpp"

namespace {
[[noreturn]] void usage(const std::string& msg);

// Returns true if `a` was a privacy option (consuming its value).
template <typename Val>
bool privacy_option(const std::string& a, Val&& val, winnow::PrivacyConfig& p) {
  if (a == "--face-model") p.face_model = val();
  else if (a == "--plate-model") p.plate_model = val();
  else if (a == "--vehicle-model") p.vehicle_model = val();
  else if (a == "--face-score") p.face_score = std::stof(val());
  else if (a == "--plate-score") p.plate_score = std::stof(val());
  else if (a == "--blur-fps") p.detect_fps = std::stod(val());
  else if (a == "--blur-hold") p.hold_s = std::stod(val());
  else if (a == "--blur-grow") p.grow = std::stof(val());
  else if (a == "--blur-min-block") p.min_block = std::stoi(val());
  else return false;
  return true;
}

void usage(const std::string& msg) {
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
  bool threshold_given = false;
  for (int i = 2; i < argc; ++i) {
    const std::string a = argv[i];
    const auto val = [&]() -> std::string {
      if (i + 1 >= argc) usage("missing value for " + a);
      return argv[++i];
    };
    try {
      if (tracker_option(a, val, cfg.tracker)) continue;
      if (privacy_option(a, val, cfg.privacy)) continue;
      if (a.rfind("--risk-", 0) == 0) {
        risk_option(a, val(), cfg.risk);
        continue;
      }
      if (a == "--clips") {
        cfg.clip.enabled = true;
        cfg.clip.out_dir = val();
      } else if (a == "--clip-threshold") {
        cfg.clip.threshold = std::stod(val());
        threshold_given = true;
      }
      else if (a == "--clip-pre") cfg.clip.pre_s = std::stod(val());
      else if (a == "--clip-post") cfg.clip.post_s = std::stod(val());
      else if (a == "--clip-gap") cfg.clip.min_gap_s = std::stod(val());
      else if (a == "--ring-mib") cfg.clip.ring_budget_bytes = std::stoll(val()) << 20;
      else if (a == "--no-blur") cfg.clip.blur = false;
      else if (a == "--keep-raw") cfg.clip.keep_raw = true;
      else if (a == "--button-at") cfg.clip.manual_triggers.push_back(std::stod(val()));
      else if (a == "--upload-db") cfg.upload_db = val();
      else if (a == "--vehicle-id") cfg.vehicle_id = val();
      else if (a == "--gps") cfg.gps_csv = val();
      else if (a == "--gps-illustrative") cfg.gps_illustrative = true;
      else if (a == "--start-time") cfg.start_time = val();
      else if (a == "--video") cfg.video = val();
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
  // With an upload queue, the clip threshold comes from the newest edge config the uploader fetched,
  // unless --clip-threshold is given (docs/VERIFIER.md section 4).
  if (cfg.clip.enabled && !cfg.upload_db.empty() && !threshold_given) {
    winnow::UploadDb q(cfg.upload_db);
    if (const auto c = q.latest_config()) {
      cfg.clip.threshold = c->clip_threshold;
      cfg.config_version = c->version;
    }
  }
  if (cfg.clip.enabled && cfg.clip.blur && (cfg.privacy.face_model.empty() || cfg.privacy.plate_model.empty()))
    usage("--clips blurs by default: give --face-model and --plate-model, or --no-blur");
  if (cfg.privacy.vehicle_model.empty()) cfg.privacy.vehicle_model = cfg.model;

  std::ofstream log;
  if (!log_path.empty()) {
    log.open(log_path);
    if (!log) usage("can't write " + log_path);
  }
  const auto stats = winnow::run_replay(cfg, log_path.empty() ? nullptr : &log);
  std::cout << winnow::to_json(stats, cfg) << '\n';
  return cfg.speed > 0 && !stats.realtime_ok() ? 3 : 0;
}

int blur(int argc, char** argv) {
  winnow::PrivacyConfig pcfg;
  std::string in, out;
  for (int i = 2; i < argc; ++i) {
    const std::string a = argv[i];
    const auto val = [&]() -> std::string {
      if (i + 1 >= argc) usage("missing value for " + a);
      return argv[++i];
    };
    try {
      if (privacy_option(a, val, pcfg)) continue;
      if (a == "--in") in = val();
      else if (a == "--out") out = val();
      else usage("unknown option " + a);
    } catch (const std::logic_error&) {
      usage("bad value for " + a);
    }
  }
  if (in.empty() || out.empty() || pcfg.face_model.empty() || pcfg.plate_model.empty())
    usage("--in, --out, --face-model and --plate-model are required");
  winnow::PrivacyDetector det(pcfg);
  const winnow::BlurStats b = winnow::blur_clip(in, out, det, pcfg);
  std::cout << "{\"frames\":" << b.frames << ",\"detected_frames\":" << b.detected_frames << ",\"faces\":" << b.faces
            << ",\"plates\":" << b.plates << ",\"plate_fallbacks\":" << b.plate_fallbacks << ",\"detect_ms\":" << b.detect_ms << ",\"total_ms\":" << b.total_ms
            << ",\"bytes_in\":" << b.bytes_in << ",\"bytes_out\":" << b.bytes_out << ",\"detections\":[";
  for (size_t i = 0; i < b.detections.size(); ++i) {
    std::cout << (i ? ",[" : "[") << b.detections[i].first;
    for (const winnow::PrivacyBox& x : b.detections[i].second)
      std::cout << ",[\"" << winnow::kind_name(x.kind) << "\"," << x.score << "," << x.x0
                << "," << x.y0 << "," << x.x1 << "," << x.y1 << "]";
    std::cout << "]";
  }
  std::cout << "]}\n";
  return 0;
}

// Returns true if `a` was a scheduler option (consuming its value).
template <typename Val>
bool scheduler_option(const std::string& a, Val&& val, winnow::SchedulerConfig& c) {
  if (a == "--budget-mib") c.budget_bytes = static_cast<int64_t>(std::stod(val()) * (1 << 20));
  else if (a == "--day-hours") c.day_s = std::stod(val()) * 3600;
  else if (a == "--reserve") c.reserve = std::stod(val());
  else if (a == "--reserve-min-mib") c.reserve_min_bytes = static_cast<int64_t>(std::stod(val()) * (1 << 20));
  else if (a == "--severity-risk") c.severity_risk = std::stod(val());
  else if (a == "--chunk-kib") c.chunk_bytes = std::stoll(val()) << 10;
  else if (a == "--density-lo") c.density_lo = std::stod(val());
  else if (a == "--density-hi") c.density_hi = std::stod(val());
  else if (a == "--request-overhead") c.request_overhead = std::stoll(val());
  else return false;
  return true;
}

// Fetches the latest edge config into the queue (the uploader also does this at the start of each run).
int config_sync(int argc, char** argv) {
  std::string db, server;
  for (int i = 2; i < argc; ++i) {
    const std::string a = argv[i];
    if (i + 1 >= argc) usage("missing value for " + a);
    if (a == "--db") db = argv[++i];
    else if (a == "--server") server = argv[++i];
    else usage("unknown option " + a);
  }
  if (db.empty() || server.empty()) usage("--db and --server are required");
  winnow::UploadDb q(db);
  winnow::UploadClient client({server});
  const auto r = client.get_config();
  const auto c = r.status == 200 ? winnow::parse_config(r.body) : std::nullopt;
  if (!c) {
    std::cerr << "config-sync: status " << r.status << " " << r.error << " " << r.body << '\n';
    return 1;
  }
  q.store_config(*c);
  const auto now = q.latest_config();
  std::cout << "{\"version\":" << c->version << ",\"clip_threshold\":" << std::setprecision(17) << c->clip_threshold
            << ",\"latest_stored\":" << (now ? now->version : 0) << "}\n";
  return 0;
}

int upload_add(int argc, char** argv) {
  std::string db, file;
  double value = -1, t = 0;
  bool button = false;
  for (int i = 2; i < argc; ++i) {
    const std::string a = argv[i];
    const auto val = [&]() -> std::string {
      if (i + 1 >= argc) usage("missing value for " + a);
      return argv[++i];
    };
    try {
      if (a == "--db") db = val();
      else if (a == "--file") file = val();
      else if (a == "--value") value = std::stod(val());
      else if (a == "--t") t = std::stod(val());
      else if (a == "--button") button = true;
      else usage("unknown option " + a);
    } catch (const std::logic_error&) {
      usage("bad value for " + a);
    }
  }
  if (db.empty() || file.empty() || value < 0) usage("--db, --file and --value are required");
  winnow::UploadDb q(db);
  std::cout << "{\"id\":" << q.add(file, value, button, t) << "}\n";
  return 0;
}

int upload(int argc, char** argv) {
  winnow::UploaderOptions o;
  std::string db, log_file;
  for (int i = 2; i < argc; ++i) {
    const std::string a = argv[i];
    const auto val = [&]() -> std::string {
      if (i + 1 >= argc) usage("missing value for " + a);
      return argv[++i];
    };
    try {
      if (scheduler_option(a, val, o.sched)) continue;
      if (a == "--db") db = val();
      else if (a == "--server") o.client.base_url = val();
      else if (a == "--wait") o.until_empty = false;
      else if (a == "--stall-timeout") o.client.stall_timeout_s = std::stol(val());
      else if (a == "--log-file") log_file = val();
      else usage("unknown option " + a);
    } catch (const std::logic_error&) {
      usage("bad value for " + a);
    }
  }
  if (db.empty() || o.client.base_url.empty()) usage("--db and --server are required");
  winnow::UploadDb q(db);
  std::ofstream lf;
  if (!log_file.empty()) {
    lf.open(log_file, std::ios::app);
    if (!lf) usage("cannot open " + log_file);
  }
  std::ostream& out = log_file.empty() ? std::cout : lf;
  const auto r = winnow::run_uploader(q, o, [&](const std::string& line) { out << line << std::endl; });
  return static_cast<int>(r);
}

std::vector<std::vector<std::string>> read_csv_rows(const std::string& path) {
  std::ifstream f(path);
  if (!f) usage("cannot open " + path);
  std::vector<std::vector<std::string>> rows;
  std::string line;
  std::getline(f, line);  // header
  while (std::getline(f, line)) {
    if (line.empty()) continue;
    std::vector<std::string> cells;
    size_t a = 0;
    for (size_t b; (b = line.find(',', a)) != std::string::npos; a = b + 1) cells.push_back(line.substr(a, b - a));
    cells.push_back(line.substr(a));
    rows.push_back(cells);
  }
  return rows;
}

int upload_sim(int argc, char** argv) {
  winnow::SimOptions o;
  std::string days_csv, clips_csv;
  for (int i = 2; i < argc; ++i) {
    const std::string a = argv[i];
    const auto val = [&]() -> std::string {
      if (i + 1 >= argc) usage("missing value for " + a);
      return argv[++i];
    };
    try {
      if (scheduler_option(a, val, o.sched)) continue;
      if (a == "--days") days_csv = val();
      else if (a == "--clips") clips_csv = val();
      else if (a == "--rtt-ms") o.rtt_s = std::stod(val()) / 1000;
      else if (a == "--cut-after") o.cut_after_s = std::stod(val());
      else if (a == "--retry") o.retry_s = std::stod(val());
      else usage("unknown option " + a);
    } catch (const std::logic_error&) {
      usage("bad value for " + a);
    }
  }
  if (days_csv.empty() || clips_csv.empty()) usage("--days and --clips are required");
  std::vector<std::vector<winnow::SimTrace>> days;
  std::map<std::string, winnow::SimTrace> cache;
  for (const auto& r : read_csv_rows(days_csv)) {
    if (r.size() != 2) usage(days_csv + ": want day,trace");
    const auto d = static_cast<size_t>(std::stoul(r[0]));
    if (d >= days.size()) days.resize(d + 1);
    auto it = cache.find(r[1]);
    if (it == cache.end()) it = cache.emplace(r[1], winnow::read_sim_trace(r[1])).first;
    days[d].push_back(it->second);
  }
  std::vector<winnow::SimClip> clips;
  for (const auto& r : read_csv_rows(clips_csv)) {
    if (r.size() != 6) usage(clips_csv + ": want day,t,id,value,bytes,button");
    clips.push_back({std::stoi(r[0]), std::stod(r[1]),
                     {std::stoll(r[2]), std::stod(r[3]), std::stoll(r[4]), r[5] == "1"}});
  }
  winnow::run_upload_sim(days, clips, o, [](const std::string& line) { std::cout << line << '\n'; });
  return 0;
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
  av_log_set_level(AV_LOG_WARNING);  // libx264 reports its statistics at info level
  try {
    if (cmd == "--version") {
      std::cout << "winnow-edge " << winnow::version() << '\n';
      return 0;
    }
    if (cmd == "replay") return replay(argc, argv);
    if (cmd == "track") return track(argc, argv);
    if (cmd == "risk") return risk(argc, argv);
    if (cmd == "blur") return blur(argc, argv);
    if (cmd == "upload-add") return upload_add(argc, argv);
    if (cmd == "upload") return upload(argc, argv);
    if (cmd == "config-sync") return config_sync(argc, argv);
    if (cmd == "upload-sim") return upload_sim(argc, argv);
  } catch (const std::exception& e) {
    std::cerr << "winnow_edge: " << e.what() << '\n';
    return 1;
  }
  usage("expected --version, replay, track, risk, blur, upload-add, upload, config-sync or upload-sim");
}
