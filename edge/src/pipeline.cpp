#include "winnow/pipeline.hpp"

#include <sys/resource.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <deque>
#include <exception>
#include <fstream>
#include <set>
#include <iomanip>
#include <mutex>
#include <sstream>
#include <thread>

#include "winnow/decode.hpp"
#include "winnow/demux.hpp"
#include "winnow/mailbox.hpp"
#include "winnow/replay_clock.hpp"
#include "winnow/speed_track.hpp"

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
  const double step = cfg.detect_fps > 0 ? 1.0 / cfg.detect_fps : 0;
  const bool realtime = clock.realtime();

  {
    std::string names = "[";
    for (size_t i = 0; i < det.names().size(); ++i) names += (i ? ",\"" : "\"") + det.names()[i] + "\"";
    write("{\"type\":\"video\",\"width\":" + std::to_string(src_w) + ",\"height\":" + std::to_string(src_h) +
          ",\"fps\":" + num(dmx.info().fps) + ",\"names\":" + names + "]}");
  }
  clock.start();
  const Clock::time_point wall0 = clock.now();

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
        for (const RiskEvent& e : risk.take_finished()) {
          ++st.events[event_name(e.type)];
          write(event_json(e, det.names()));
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

  const auto on_gop = [&](Gop& g) {
    ++st.gops;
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

  st.wall_s = ms_between(wall0, Clock::now()) / 1000.0;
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
         ",\"realtime_ok\":" + (s.realtime_ok() ? "true" : "false") + "}";
}

}  // namespace winnow
