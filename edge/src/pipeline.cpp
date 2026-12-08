#include "winnow/pipeline.hpp"

#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <deque>
#include <exception>
#include <filesystem>
#include <fstream>
#include <set>
#include <iomanip>
#include <map>
#include <mutex>
#include <sstream>
#include <thread>

#include "winnow/decode.hpp"
#include "winnow/demux.hpp"
#include "winnow/mailbox.hpp"
#include "winnow/remux.hpp"
#include "winnow/replay_clock.hpp"
#include "winnow/speed_track.hpp"
#include "winnow/uploader.hpp"

namespace winnow {

Percentiles Percentiles::of(std::vector<double> v) {
  Percentiles p;
  p.n = v.size();
  if (v.empty()) return p;
  std::sort(v.begin(), v.end());
  const auto q = [&](double f) { return v[std::min(v.size() - 1, static_cast<size_t>(f * static_cast<double>(v.size())))]; };
  p.p50 = q(0.5);
  p.p90 = q(0.9);
  p.p99 = q(0.99);
  p.max = v.back();
  return p;
}

// Exact double text, for media times in the log, so offline re-runs (track, risk) see the same times.
std::string exact_double(double v) {
  std::ostringstream o;
  o << std::setprecision(17) << v;
  return o.str();
}

std::string event_json(const RiskEvent& e, const std::vector<std::string>& names) {
  const std::string cls = e.cls >= 0 && static_cast<size_t>(e.cls) < names.size() ? names[static_cast<size_t>(e.cls)] : "?";
  return "{\"type\":\"event\",\"event\":\"" + std::string(event_name(e.type)) + "\",\"track\":" +
         std::to_string(e.track) + ",\"class\":\"" + cls + "\",\"t_start\":" + exact_double(e.t_start) +
         ",\"t_end\":" + exact_double(e.t_end) + ",\"t_peak\":" + exact_double(e.t_peak) +
         ",\"score\":" + exact_double(e.score) + "}";
}

namespace {

using Clock = ReplayClock::Clock;

double ms_between(Clock::time_point a, Clock::time_point b) {
  return std::chrono::duration<double, std::milli>(b - a).count();
}

struct Job {
  double media_t = 0;
  std::vector<float> tensor;
  Letterbox geo;
};

std::string num(double v) {
  std::ostringstream o;
  o << std::fixed << std::setprecision(3) << v;
  return o.str();
}

// Exact float text (9 significant digits round-trip a float), for detections in the log: the tracker
// can then be re-run on the log with bit-identical inputs (winnow_edge track).
std::string exact(float v) {
  std::ostringstream o;
  o << std::setprecision(9) << v;
  return o.str();
}

std::string exact_t(double v) { return exact_double(v); }

double thread_cpu_s() {
  timespec ts{};
  clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
  return static_cast<double>(ts.tv_sec) + static_cast<double>(ts.tv_nsec) / 1e9;
}

double unix_now() {
  return std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count();
}

std::string clip_name(int id) {
  std::string n = std::to_string(id);
  return "clip_" + std::string(n.size() < 4 ? 4 - n.size() : 0, '0') + n;
}

struct BlurJob {
  int id = 0;
  std::string raw, out;
  double want_end = 0;  // media time the clip's window ends
  double start = 0, end = 0;
  std::vector<double> triggers;
  bool button = false;
};

// What the detector thread saw recently, for the meta of clips queued for upload: frame risks,
// confirmed tracks matched per frame, and finished risk events. Kept for 10 minutes of media time,
// far longer than a clip's window plus its blur.
struct ClipHistory {
  struct Seen {
    double t;
    int track;
    std::string cls;
  };
  std::mutex m;
  std::deque<std::pair<double, double>> risk;
  std::deque<Seen> seen;
  std::deque<RiskEvent> events;
  void prune(double now) {
    const double keep = now - 600;
    while (!risk.empty() && risk.front().first < keep) risk.pop_front();
    while (!seen.empty() && seen.front().t < keep) seen.pop_front();
    while (!events.empty() && events.front().t_end < keep) events.pop_front();
  }
};

std::string json_str(const std::string& s) {
  std::string o = "\"";
  for (char ch : s) {
    if (ch == '"' || ch == '\\') o += '\\';
    if (static_cast<unsigned char>(ch) >= 0x20) o += ch;
  }
  return o + "\"";
}

// Value (peak frame risk) and meta v1 of the clip covering [start, end].
std::pair<double, std::string> clip_meta(ClipHistory& h, const BlurJob& j, const std::string& vehicle,
                                         const std::string& drive, int config, const std::vector<std::string>& names) {
  std::lock_guard lock(h.m);
  double value = 0;
  for (const auto& [t, r] : h.risk)
    if (t >= j.start && t < j.end) value = std::max(value, r);
  std::string m = "{\"v\":1,\"vehicle\":" + json_str(vehicle) + ",\"drive\":" + json_str(drive) +
                  (config > 0 ? ",\"config\":" + std::to_string(config) : std::string()) + ",\"clip\":{\"start\":" + exact_double(j.start) + ",\"end\":" + exact_double(j.end) + ",\"triggers\":[";
  for (size_t i = 0; i < j.triggers.size(); ++i) m += (i ? "," : "") + exact_double(j.triggers[i]);
  m += "],\"value\":" + exact_double(value) + ",\"button\":" + (j.button ? "true" : "false") + "},\"events\":[";
  bool first = true;
  std::map<int, double> track_peak;
  for (const RiskEvent& e : h.events) {
    if (e.t_end < j.start || e.t_start > j.end) continue;
    const std::string cls = e.cls >= 0 && static_cast<size_t>(e.cls) < names.size() ? names[static_cast<size_t>(e.cls)] : "?";
    m += std::string(first ? "" : ",") + "{\"type\":\"" + event_name(e.type) + "\",\"track\":" + std::to_string(e.track) +
         ",\"class\":" + json_str(cls) + ",\"start\":" + exact_double(e.t_start) + ",\"end\":" + exact_double(e.t_end) +
         ",\"peak_t\":" + exact_double(e.t_peak) + ",\"peak\":" + exact_double(e.score) + "}";
    first = false;
    track_peak[e.track] = std::max(track_peak[e.track], e.score);
  }
  m += "],\"tracks\":[";
  struct Sum {
    std::string cls;
    double first = 0, last = 0;
    int frames = 0;
  };
  std::map<int, Sum> tracks;
  for (const auto& s : h.seen) {
    if (s.t < j.start || s.t >= j.end) continue;
    auto [it, fresh] = tracks.try_emplace(s.track, Sum{s.cls, s.t, s.t, 0});
    it->second.last = s.t;
    ++it->second.frames;
  }
  first = true;
  for (const auto& [id, s] : tracks) {
    m += std::string(first ? "" : ",") + "{\"track\":" + std::to_string(id) + ",\"class\":" + json_str(s.cls) +
         ",\"first\":" + exact_double(s.first) + ",\"last\":" + exact_double(s.last) + ",\"frames\":" +
         std::to_string(s.frames) + ",\"max_risk\":" + exact_double(track_peak.count(id) ? track_peak[id] : 0.0) + "}";
    first = false;
  }
  return {value, m + "]}"};
}

std::string pct_json(const Percentiles& p) {
  return "{\"p50\":" + num(p.p50) + ",\"p90\":" + num(p.p90) + ",\"p99\":" + num(p.p99) + ",\"max\":" + num(p.max) +
         ",\"n\":" + std::to_string(p.n) + "}";
}

std::string map_json(const std::map<std::string, int64_t>& m) {
  std::string s = "{";
  for (const auto& [k, v] : m) s += (s.size() > 1 ? "," : "") + ("\"" + k + "\":" + std::to_string(v));
  return s + "}";
}

}  // namespace

ReplayStats run_replay(const ReplayConfig& cfg, std::ostream* log) {
  Demuxer dmx(cfg.video);
  Decoder dec(dmx.codecpar(), cfg.decoder_threads);
  Detector det(cfg.model, cfg.detector);
  Letterboxer lbx(det.input_size());
  ReplayClock clock(cfg.speed);
  GopAssembler gops;
  Stage0Gate gate(cfg.stage0);
  // What Stage 0 would decide if it were on (the same as `gate` when it is). Logged per GOP, so a run
  // that decodes everything can later be filtered to exactly the frames a Stage-0 run would detect:
  // frames are sampled on a fixed time grid and every GOP decodes from its own keyframe.
  Stage0Config shadow_cfg = cfg.stage0;
  shadow_cfg.enabled = true;
  Stage0Gate shadow(shadow_cfg);
  const SpeedTrack speed = cfg.speed_csv.empty() ? SpeedTrack() : SpeedTrack::load(cfg.speed_csv);
  LatestMailbox<Job> box;
  DropOldestQueue<Gop> gop_q(2);
  std::mutex log_m;
  const auto write = [&](const std::string& line) {
    if (!log) return;
    std::lock_guard lock(log_m);
    *log << line << '\n';
  };

  // Each counter belongs to one thread until the threads are joined.
  ReplayStats st;
  std::vector<double> lag_ms;                                   // reader
  std::vector<double> decode_ms, analysis_lag_ms;               // analysis
  std::vector<double> infer_ms, e2e_ms, track_ms;               // detector
  std::set<int> confirmed_ids;
  std::ofstream tracks_csv;
  if (!cfg.tracks_out.empty()) {
    tracks_csv.open(cfg.tracks_out);
    if (!tracks_csv) throw std::runtime_error("can't write " + cfg.tracks_out);
    tracks_csv << kTracksCsvHeader << '\n';
  }
  const double fps = dmx.info().fps;
  const int src_w = dmx.info().width, src_h = dmx.info().height;
  TrackerConfig tcfg = cfg.tracker;
  tcfg.image_w = src_w;
  tcfg.image_h = src_h;
  Tracker tracker(tcfg, class_families(det.names()));
  RiskEngine risk(cfg.risk, det.names(), src_w, src_h);

  // Clips: the reader keeps the ring and cuts; the detector thread raises triggers.
  const ClipConfig& ccfg = cfg.clip;
  const bool clips_on = ccfg.enabled;
  const bool blur_on = clips_on && ccfg.blur;
  if (clips_on) {
    if (ccfg.out_dir.empty()) throw std::invalid_argument("clips need an output directory");
    std::filesystem::create_directories(ccfg.out_dir);
    if (!std::is_sorted(ccfg.manual_triggers.begin(), ccfg.manual_triggers.end()))
      throw std::invalid_argument("manual clip triggers must be in time order");
  }
  std::unique_ptr<PrivacyDetector> privacy;
  if (blur_on) privacy = std::make_unique<PrivacyDetector>(cfg.privacy);  // load models before the replay starts
  GopRing ring(ccfg.ring_budget_bytes);                           // reader
  ClipCutter cutter(ccfg, fps > 0 ? 1.0 / fps : 1.0 / 30.0);      // reader
  ClipTrigger trigger(ccfg.threshold, ccfg.min_gap_s);            // detector
  size_t next_manual = 0;                                         // detector
  std::mutex trig_m;
  std::vector<double> trig_q;
  WorkQueue<ClipPlan> clip_q;
  WorkQueue<BlurJob> blur_q;
  ClipHistory history;
  std::unique_ptr<UploadDb> upload_db;
  if (clips_on && !cfg.upload_db.empty()) upload_db = std::make_unique<UploadDb>(cfg.upload_db);
  const std::string drive = std::filesystem::path(cfg.video).stem().string();
  std::set<double> manual_fired;  // trigger times raised by the button (manual triggers); under trig_m
  // Queues a finished clip (blur worker, or clip writer without blur); one thread at a time.
  const auto queue_upload = [&](const BlurJob& j, const std::string& file) {
    if (!upload_db) return;
    const auto [value, meta] = clip_meta(history, j, cfg.vehicle_id, drive, cfg.config_version, det.names());
    const int64_t qid = upload_db->add(file, value, j.button, j.end, meta);
    write("{\"type\":\"queued\",\"id\":" + std::to_string(j.id) + ",\"queue_id\":" + std::to_string(qid) +
          ",\"value\":" + exact_double(value) + ",\"meta_bytes\":" + std::to_string(meta.size()) +
          ",\"wall_unix\":" + exact_double(unix_now()) + "}");
  };
  const double step = cfg.detect_fps > 0 ? 1.0 / cfg.detect_fps : 0;
  const bool realtime = clock.realtime();

  {
    std::string names = "[";
    for (size_t i = 0; i < det.names().size(); ++i) names += (i ? ",\"" : "\"") + det.names()[i] + "\"";
    write("{\"type\":\"video\",\"width\":" + std::to_string(src_w) + ",\"height\":" + std::to_string(src_h) +
          ",\"fps\":" + num(dmx.info().fps) + ",\"names\":" + names + "]}");
  }
  if (clips_on)
    write("{\"type\":\"config\",\"version\":" + std::to_string(cfg.config_version) + ",\"clip_threshold\":" +
          exact_double(ccfg.threshold) + "}");
  clock.start();
  const Clock::time_point wall0 = clock.now();
  // Wall time (Unix seconds) at media time 0 of the replay clock, so outside timings (alerts) can be
  // put on the replay clock.
  write("{\"type\":\"clock\",\"wall_unix\":" + exact_double(unix_now()) + ",\"speed\":" + num(cfg.speed) + "}");

  // Worker threads record their first error and keep draining their input, so a producer can never
  // block on them; errors are rethrown after join.
  std::exception_ptr detector_error, analysis_error;
  std::thread detector([&] {
    while (auto job = box.take()) {
      if (detector_error) continue;
      try {
        const auto t0 = Clock::now();
        auto dets = det.detect(job->tensor);
        const auto t1 = Clock::now();
        infer_ms.push_back(ms_between(t0, t1));
        to_source(dets, job->geo, src_w, src_h);
        const auto& tracks = tracker.update(job->media_t, dets);
        const double frame_risk = risk.update(job->media_t, tracks, speed.at(job->media_t));
        const auto t2 = Clock::now();
        track_ms.push_back(ms_between(t1, t2));
        if (realtime) e2e_ms.push_back(ms_between(clock.due(job->media_t), t2));
        ++st.frames_detected;
        std::string line = "{\"type\":\"det\",\"t\":" + exact_t(job->media_t) + ",\"infer_ms\":" +
                           num(ms_between(t0, t1)) + ",\"boxes\":[";
        for (size_t i = 0; i < dets.size(); ++i) {
          const Detection& d = dets[i];
          const std::string& name = det.names()[static_cast<size_t>(d.cls)];
          ++st.detections[name];
          line += (i ? "," : "") + ("[\"" + name + "\"," + exact(d.score) + "," + exact(d.x0) + "," + exact(d.y0) +
                                    "," + exact(d.x1) + "," + exact(d.y1) + "]");
        }
        line += "],\"tracks\":[";
        bool first = true;
        const long frame = fps > 0 ? std::lround(job->media_t * fps) : static_cast<long>(st.frames_detected - 1);
        for (const TrackState& s : tracks) {
          if (!s.confirmed) continue;
          confirmed_ids.insert(s.id);
          const std::string& name = det.names()[static_cast<size_t>(s.cls)];
          // [id, class, matched now, x0, y0, x1, y1, scale, scale rate per second]
          line += (first ? "" : ",") + ("[" + std::to_string(s.id) + ",\"" + name + "\"," +
                                        (s.matched_now ? "true" : "false") + "," + num(s.box[0]) + "," +
                                        num(s.box[1]) + "," + num(s.box[2]) + "," + num(s.box[3]) + "," +
                                        num(s.scale) + "," + num(s.scale_rate) + "]");
          first = false;
          if (tracks_csv.is_open() && s.matched_now) tracks_csv << tracks_csv_row(frame, job->media_t, s, name) << '\n';
        }
        st.max_risk = std::max(st.max_risk, frame_risk);
        write(line + "],\"risk\":" + exact_double(frame_risk) + "}");
        if (upload_db) {
          std::lock_guard lock(history.m);
          history.risk.emplace_back(job->media_t, frame_risk);
          for (const TrackState& s : tracks)
            if (s.confirmed && s.matched_now)
              history.seen.push_back({job->media_t, s.id, det.names()[static_cast<size_t>(s.cls)]});
          history.prune(job->media_t);
        }
        bool manual = false;
        while (clips_on && next_manual < ccfg.manual_triggers.size() && ccfg.manual_triggers[next_manual] <= job->media_t + 1e-9) {
          manual = true;
          ++next_manual;
        }
        if (clips_on && (trigger.update(job->media_t, frame_risk) || manual)) {
          ++st.triggers;
          {
            std::lock_guard lock(trig_m);
            trig_q.push_back(job->media_t);
            if (manual) manual_fired.insert(job->media_t);
          }
          write("{\"type\":\"trigger\",\"t\":" + exact_t(job->media_t) + ",\"risk\":" + exact_double(frame_risk) + "}");
        }
        for (const RiskEvent& e : risk.take_finished()) {
          ++st.events[event_name(e.type)];
          write(event_json(e, det.names()));
          if (upload_db) {
            std::lock_guard lock(history.m);
            history.events.push_back(e);
          }
        }
      } catch (...) {
        detector_error = std::current_exception();
      }
    }
  });

  // Real time: frames from GOP k are known only once GOP k is complete, so each sampled frame waits in
  // `pending` and the reader releases it one GOP after its capture time: a steady stream at detect_fps
  // instead of a burst per GOP. As fast as possible: frames go straight to the detector, with back-pressure.
  std::mutex pending_m;
  std::deque<Job> pending;
  double delay = 1.0;  // reader only

  std::atomic<bool> analysis_done{false};
  std::thread analysis([&] {
    double next_sample = 0;
    int64_t last_index = -2;
    while (auto g = gop_q.pop()) {
      if (analysis_error) continue;
      try {
        if (g->index != last_index + 1) dec.reset();  // restart cleanly at this keyframe after a gap
        last_index = g->index;
        if (step > 0 && next_sample < g->start_s - 1e-6) next_sample = step * std::ceil((g->start_s - 1e-6) / step);
        const auto t0 = Clock::now();
        for (const PacketInfo& p : g->packets)
          dec.decode(p.data.get(), [&](const AVFrame& f) {
            ++st.frames_decoded;
            const double t = dmx.to_seconds(f.best_effort_timestamp);
            if (step <= 0 || t + 1e-6 < next_sample) return;
            while (next_sample <= t + 1e-6) next_sample += step;
            Job job;
            job.media_t = t;
            job.geo = lbx.run(f, job.tensor);
            ++st.frames_offered;
            if (realtime) {
              std::lock_guard lock(pending_m);
              pending.push_back(std::move(job));
            } else {
              box.put_wait(std::move(job));
            }
          });
        const auto t1 = Clock::now();
        ++st.gops_decoded;
        decode_ms.push_back(ms_between(t0, t1));
        if (realtime) analysis_lag_ms.push_back(std::max(0.0, ms_between(clock.due(g->end_s), t1)));
      } catch (...) {
        analysis_error = std::current_exception();
      }
    }
    analysis_done = true;
  });

  // Clip writer: stream copy of each cut clip to MP4 (fast, normal priority).
  std::exception_ptr clip_error, blur_error;
  std::vector<double> blur_s, clip_ready_s;  // blur worker
  std::thread clip_writer;
  std::thread blurrer;
  if (clips_on) {
    clip_writer = std::thread([&] {
      while (auto c = clip_q.pop()) {
        if (clip_error) continue;
        try {
          std::string line = "{\"type\":\"clip\",\"id\":" + std::to_string(c->id) + ",\"triggers\":[";
          for (size_t i = 0; i < c->triggers.size(); ++i) line += (i ? "," : "") + exact_t(c->triggers[i]);
          line += "],\"want_start\":" + num(c->want_start) + ",\"want_end\":" + num(c->want_end) + ",\"start\":" +
                  exact_t(c->start_s) + ",\"end\":" + exact_t(c->end_s) + ",\"gops\":" + std::to_string(c->gops.size()) +
                  ",\"first_gop\":" + (c->gops.empty() ? std::string("null") : std::to_string(c->gops.front()->index)) +
                  ",\"lead_up_s\":" + num(c->lead_up_s) + ",\"missing_lead_up_s\":" + num(c->missing_lead_up_s) +
                  ",\"continues\":" + (c->continues ? std::to_string(*c->continues) : std::string("null")) +
                  ",\"truncated\":" + (c->truncated ? "true" : "false");
          if (c->gops.empty()) {
            write(line + ",\"file\":null,\"bytes\":0}");
            continue;
          }
          const std::string base = (std::filesystem::path(ccfg.out_dir) / clip_name(c->id)).string();
          const std::string raw = base + (blur_on ? ".raw.mp4" : ".mp4");
          const int64_t bytes = write_mp4(raw, dmx.codecpar(), dmx.time_base(), c->gops);
          c->gops.clear();  // release the packets now
          ++st.clips;
          st.clip_bytes += bytes;
          if (c->missing_lead_up_s > 1e-3) ++st.clips_missing_lead_up;
          write(line + ",\"file\":\"" + std::filesystem::path(raw).filename().string() + "\",\"bytes\":" +
                std::to_string(bytes) + "}");
          BlurJob job{c->id, raw, base + ".mp4", c->want_end, c->start_s, c->end_s, c->triggers, false};
          {
            std::lock_guard lock(trig_m);
            for (double t : c->triggers) job.button |= manual_fired.count(t) > 0;
          }
          if (blur_on) blur_q.push(std::move(job));
          else queue_upload(job, raw);
        } catch (...) {
          clip_error = std::current_exception();
        }
      }
    });
  }
  if (blur_on) {
    // Blur worker at the lowest priority (nice 19): it only gets CPU the real-time threads leave.
    blurrer = std::thread([&] {
      setpriority(PRIO_PROCESS, static_cast<id_t>(::syscall(SYS_gettid)), 19);
      const double cpu0 = thread_cpu_s();
      while (auto j = blur_q.pop()) {
        if (blur_error) continue;
        try {
          const BlurStats b = blur_clip(j->raw, j->out, *privacy, cfg.privacy);
          if (!ccfg.keep_raw) std::filesystem::remove(j->raw);
          queue_upload(*j, j->out);
          st.blurred_bytes += b.bytes_out;
          st.faces += b.faces;
          st.plates += b.plates;
          st.plate_fallbacks += b.plate_fallbacks;
          blur_s.push_back(b.total_ms / 1000.0);
          if (realtime) clip_ready_s.push_back(ms_between(clock.due(j->want_end), Clock::now()) / 1000.0);
          std::string boxes = "[";
          for (size_t i = 0; i < b.detections.size(); ++i) {
            boxes += (i ? ",[" : "[") + num(b.detections[i].first);
            for (const PrivacyBox& x : b.detections[i].second)
              boxes += ",[\"" + std::string(kind_name(x.kind)) + "\"," + num(x.score) + "," +
                       num(x.x0) + "," + num(x.y0) + "," + num(x.x1) + "," + num(x.y1) + "]";
            boxes += "]";
          }
          write("{\"type\":\"blur\",\"id\":" + std::to_string(j->id) + ",\"file\":\"" +
                std::filesystem::path(j->out).filename().string() + "\",\"frames\":" + std::to_string(b.frames) +
                ",\"detected_frames\":" + std::to_string(b.detected_frames) + ",\"faces\":" + std::to_string(b.faces) +
                ",\"plates\":" + std::to_string(b.plates) + ",\"plate_fallbacks\":" + std::to_string(b.plate_fallbacks) + ",\"detect_ms\":" + num(b.detect_ms) + ",\"total_ms\":" +
                num(b.total_ms) + ",\"bytes_in\":" + std::to_string(b.bytes_in) + ",\"bytes_out\":" +
                std::to_string(b.bytes_out) + ",\"detections\":" + boxes + "]}");
        } catch (...) {
          blur_error = std::current_exception();
        }
      }
      st.blur_cpu_s = thread_cpu_s() - cpu0;
    });
  }
  // Declared before join_guard, so on an exception it runs after the analysis and detector joins.
  struct ClipGuard {
    WorkQueue<ClipPlan>& clip_q;
    WorkQueue<BlurJob>& blur_q;
    std::thread& writer;
    std::thread& blurrer;
    ~ClipGuard() {
      clip_q.close();
      if (writer.joinable()) writer.join();
      blur_q.close();
      if (blurrer.joinable()) blurrer.join();
    }
  } clip_guard{clip_q, blur_q, clip_writer, blurrer};

  // On any exit, including an exception in the reader: stop the workers in pipeline order and join.
  struct JoinGuard {
    DropOldestQueue<Gop>& gop_q;
    LatestMailbox<Job>& box;
    std::thread& analysis;
    std::thread& detector;
    ~JoinGuard() {
      gop_q.close();
      if (analysis.joinable()) analysis.join();
      box.close();
      if (detector.joinable()) detector.join();
    }
  } join_guard{gop_q, box, analysis, detector};

  const auto release_due = [&] {
    std::lock_guard lock(pending_m);
    while (!pending.empty() && clock.now() >= clock.due(pending.front().media_t + delay)) {
      box.put(std::move(pending.front()));  // latest wins: a busy detector drops frames
      pending.pop_front();
    }
  };

  const auto take_triggers = [&] {
    std::vector<double> ts;
    {
      std::lock_guard lock(trig_m);
      ts.swap(trig_q);
    }
    for (double t : ts) cutter.add_trigger(t);
  };

  const auto on_gop = [&](Gop& g) {
    ++st.gops;
    if (clips_on) {  // recording: every GOP enters the ring, whatever Stage 0 decides
      ring.push(share_gop(g));
      take_triggers();
      for (ClipPlan& c : cutter.ready(ring)) clip_q.push(std::move(c));
    }
    delay = std::max(delay, g.end_s - g.start_s + (dmx.info().fps > 0 ? 1.0 / dmx.info().fps : 0));
    const std::optional<double> mps = speed.at(g.start_s);
    const Stage0Decision d = gate.decide(g, mps);
    const Stage0Decision would = shadow.decide(g, mps);
    ++st.stage0_reasons[d.reason];
    write("{\"type\":\"gop\",\"i\":" + std::to_string(g.index) + ",\"t\":" + exact_t(g.start_s) + ",\"inter_bytes\":" +
          std::to_string(g.inter_bytes) + ",\"activity\":" + num(d.activity) +
          ",\"speed_mps\":" + (mps ? num(*mps) : std::string("null")) + ",\"decode\":" +
          (d.decode ? "true" : "false") + ",\"reason\":\"" + d.reason + "\",\"stage0\":" +
          (would.decode ? "true" : "false") + "}");
    if (!d.decode) return;
    if (realtime) {
      const int64_t index = g.index;
      // Analysis is two GOPs behind: the oldest waiting GOP is discarded (skip, don't queue).
      if (gop_q.push(std::move(g))) write("{\"type\":\"overrun\",\"pushed_gop\":" + std::to_string(index) + "}");
    } else {
      gop_q.push_wait(std::move(g));
    }
  };

  // Reader: only clock waits, GOP assembly, Stage 0 and frame release happen here, so recording keeps
  // up however slow analysis is.
  while (auto p = dmx.next()) {
    if (cfg.max_media_s > 0 && p->pts_s > cfg.max_media_s) break;
    clock.wait_until(p->pts_s);
    if (realtime) lag_ms.push_back(std::max(0.0, clock.lag(p->pts_s) * 1000.0));
    ++st.packets;
    st.media_s = std::max(st.media_s, p->pts_s);
    if (auto g = gops.push(std::move(*p))) on_gop(*g);
    if (realtime) release_due();
  }
  if (auto g = gops.finish()) on_gop(*g);
  gop_q.close();
  while (realtime && !analysis_done) {  // keep releasing frames while analysis finishes the last GOPs
    release_due();
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  analysis.join();
  while (true) {
    double next_t = 0;
    {
      std::lock_guard lock(pending_m);
      if (pending.empty()) break;
      next_t = pending.front().media_t;
    }
    clock.wait_until(next_t + delay);
    release_due();
  }
  box.close();
  detector.join();
  if (analysis_error) std::rethrow_exception(analysis_error);
  if (detector_error) std::rethrow_exception(detector_error);
  st.wall_s = ms_between(wall0, Clock::now()) / 1000.0;
  if (clips_on) {
    // Triggers raised after the last GOP: cut what the ring holds, then let the writers finish.
    take_triggers();
    for (ClipPlan& c : cutter.ready(ring)) clip_q.push(std::move(c));
    for (ClipPlan& c : cutter.finish(ring)) clip_q.push(std::move(c));
    clip_q.close();
    clip_writer.join();
    blur_q.close();
    if (blurrer.joinable()) blurrer.join();
    if (clip_error) std::rethrow_exception(clip_error);
    if (blur_error) std::rethrow_exception(blur_error);
    st.ring_peak_bytes = ring.peak_bytes();
    st.ring_evicted = ring.evicted();
    st.blur_backlog_max = static_cast<int64_t>(blur_q.max_depth());
    st.blur_s = Percentiles::of(std::move(blur_s));
    st.clip_ready_s = Percentiles::of(std::move(clip_ready_s));
    st.done_wall_s = ms_between(wall0, Clock::now()) / 1000.0;
  }
  st.gops_overrun = static_cast<int64_t>(gop_q.dropped());
  st.analysis_lag_ms = Percentiles::of(std::move(analysis_lag_ms));
  st.track_ms = Percentiles::of(std::move(track_ms));
  for (const RiskEvent& e : risk.finish()) {
    ++st.events[event_name(e.type)];
    write(event_json(e, det.names()));
  }
  st.tracks_started = tracker.tracks_started();
  st.tracks_confirmed = static_cast<int64_t>(confirmed_ids.size());
  if (tracks_csv.is_open() && !tracks_csv.flush()) throw std::runtime_error("failed writing " + cfg.tracks_out);

  const auto counts = box.counts();
  st.frames_dropped = static_cast<int64_t>(counts.dropped);
  st.lag_ms = Percentiles::of(std::move(lag_ms));
  st.decode_ms_per_gop = Percentiles::of(std::move(decode_ms));
  st.infer_ms = Percentiles::of(std::move(infer_ms));
  st.e2e_ms = Percentiles::of(std::move(e2e_ms));
  rusage ru{};
  getrusage(RUSAGE_SELF, &ru);
  st.cpu_user_s = static_cast<double>(ru.ru_utime.tv_sec) + static_cast<double>(ru.ru_utime.tv_usec) / 1e6;
  st.cpu_sys_s = static_cast<double>(ru.ru_stime.tv_sec) + static_cast<double>(ru.ru_stime.tv_usec) / 1e6;
  st.peak_rss_kb = ru.ru_maxrss;
  write(to_json(st, cfg));
  return st;
}

std::string tracks_csv_row(long frame, double t, const TrackState& s, const std::string& class_name) {
  return std::to_string(frame) + "," + num(t) + "," + std::to_string(s.id) + "," + class_name + "," + num(s.score) + "," +
         num(s.box[0]) + "," + num(s.box[1]) + "," + num(s.box[2]) + "," + num(s.box[3]);
}

std::string to_json(const ReplayStats& s, const ReplayConfig& cfg) {
  return "{\"type\":\"summary\",\"video\":\"" + cfg.video + "\",\"speed\":" + num(cfg.speed) + ",\"detect_fps\":" +
         num(cfg.detect_fps) + ",\"threads\":" + std::to_string(cfg.detector.threads) + ",\"stage0\":" +
         (cfg.stage0.enabled ? "true" : "false") + ",\"speed_csv\":" + (cfg.speed_csv.empty() ? "false" : "true") + ",\"media_s\":" + num(s.media_s) + ",\"wall_s\":" + num(s.wall_s) +
         ",\"packets\":" + std::to_string(s.packets) + ",\"gops\":" + std::to_string(s.gops) + ",\"gops_decoded\":" +
         std::to_string(s.gops_decoded) + ",\"gops_overrun\":" + std::to_string(s.gops_overrun) + ",\"stage0_reasons\":" + map_json(s.stage0_reasons) + ",\"frames_decoded\":" +
         std::to_string(s.frames_decoded) + ",\"frames_offered\":" + std::to_string(s.frames_offered) +
         ",\"frames_detected\":" + std::to_string(s.frames_detected) + ",\"frames_dropped\":" +
         std::to_string(s.frames_dropped) + ",\"drop_rate\":" + num(s.drop_rate()) + ",\"lag_ms\":" + pct_json(s.lag_ms) +
         ",\"analysis_lag_ms\":" + pct_json(s.analysis_lag_ms) + ",\"decode_ms_per_gop\":" + pct_json(s.decode_ms_per_gop) + ",\"infer_ms\":" + pct_json(s.infer_ms) + ",\"track_ms\":" + pct_json(s.track_ms) +
         ",\"tracks_started\":" + std::to_string(s.tracks_started) + ",\"tracks_confirmed\":" + std::to_string(s.tracks_confirmed) +
         ",\"e2e_ms\":" + pct_json(s.e2e_ms) + ",\"detections\":" + map_json(s.detections) + ",\"events\":" + map_json(s.events) +
         ",\"max_risk\":" + num(s.max_risk) + ",\"cpu_user_s\":" +
         num(s.cpu_user_s) + ",\"cpu_sys_s\":" + num(s.cpu_sys_s) + ",\"peak_rss_kb\":" + std::to_string(s.peak_rss_kb) +
         (cfg.clip.enabled ? ",\"clips\":{\"triggers\":" + std::to_string(s.triggers) + ",\"clips\":" + std::to_string(s.clips) +
                                 ",\"missing_lead_up\":" + std::to_string(s.clips_missing_lead_up) + ",\"clip_bytes\":" +
                                 std::to_string(s.clip_bytes) + ",\"blurred_bytes\":" + std::to_string(s.blurred_bytes) +
                                 ",\"faces\":" + std::to_string(s.faces) + ",\"plates\":" + std::to_string(s.plates) + ",\"plate_fallbacks\":" + std::to_string(s.plate_fallbacks) +
                                 ",\"ring_peak_bytes\":" + std::to_string(s.ring_peak_bytes) + ",\"ring_evicted\":" +
                                 std::to_string(s.ring_evicted) + ",\"blur_backlog_max\":" + std::to_string(s.blur_backlog_max) +
                                 ",\"blur_s\":" + pct_json(s.blur_s) + ",\"clip_ready_s\":" + pct_json(s.clip_ready_s) +
                                 ",\"blur_cpu_s\":" + num(s.blur_cpu_s) + ",\"done_wall_s\":" + num(s.done_wall_s) + "}"
                              : std::string()) +
         ",\"realtime_ok\":" + (s.realtime_ok() ? "true" : "false") + "}";
}

}  // namespace winnow
