// The whole replay pipeline on a generated clip with the committed model.
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "winnow/clip_history.hpp"
#include "winnow/pipeline.hpp"
#include "winnow/replay_log.hpp"

using namespace winnow;
namespace fs = std::filesystem;

namespace {
std::string clip_10s() {
  const fs::path out = fs::temp_directory_path() / "winnow_edge_tests" / "p10.mp4";
  fs::create_directories(out.parent_path());
  if (!fs::exists(out)) {
    const std::string cmd = "ffmpeg -loglevel error -y -f lavfi -i testsrc2=size=640x360:rate=30 -t 10 -c:v libx264 "
                            "-pix_fmt yuv420p -g 30 -bf 0 -x264-params scenecut=0:open_gop=0 " + out.string();
    if (std::system(cmd.c_str()) != 0) throw std::runtime_error("ffmpeg failed");
  }
  return out.string();
}
ReplayConfig base() {
  ReplayConfig c;
  c.video = clip_10s();
  c.model = WINNOW_MODEL_PATH;
  c.speed = 0;  // as fast as possible
  c.detect_fps = 2;
  return c;
}
}  // namespace

TEST(Pipeline, AccountsForEveryGopAndFrame) {
  auto cfg = base();
  cfg.stage0.enabled = false;
  std::ostringstream log;
  const auto s = run_replay(cfg, &log);
  EXPECT_EQ(s.packets, 300);
  EXPECT_EQ(s.gops, 10);
  EXPECT_EQ(s.gops_decoded, 10);
  EXPECT_EQ(s.frames_decoded, 300);
  EXPECT_EQ(s.frames_offered, 20);                            // 2 per media second
  EXPECT_EQ(s.frames_dropped, 0);                             // as-fast mode waits for the detector
  EXPECT_EQ(s.frames_detected, s.frames_offered);
  EXPECT_EQ(s.infer_ms.n, static_cast<size_t>(s.frames_detected));
  const std::string text = log.str();
  EXPECT_NE(text.find("\"type\":\"summary\""), std::string::npos);
  size_t gop_lines = 0;
  for (size_t pos = 0; (pos = text.find("\"type\":\"gop\"", pos)) != std::string::npos; ++pos) ++gop_lines;
  EXPECT_EQ(gop_lines, 10u);
}

TEST(Pipeline, Stage0SkipsGopsAndTheirFramesNeverReachTheDetector) {
  auto cfg = base();
  cfg.stage0 = {.enabled = true, .window = 30, .warmup = 2, .activity_hi = 100.0, .max_skip = 2};  // skip when allowed
  const auto s = run_replay(cfg);
  EXPECT_EQ(s.gops, 10);
  // warmup 2, then the pattern skip, skip, max_skip: decoded = 2 + (8 GOPs -> 2 max_skip decodes) = 4
  EXPECT_EQ(s.gops_decoded, 4);
  EXPECT_EQ(s.frames_decoded, 4 * 30);
  EXPECT_EQ(s.frames_offered, 4 * 2);
  EXPECT_EQ(s.frames_detected, 4 * 2);
  EXPECT_EQ(s.stage0_reasons.at("skip"), 6);
}

TEST(Pipeline, RealTimeReplayKeepsUpOnAShortClip) {
  auto cfg = base();
  cfg.speed = 4.0;          // 10 s of media in 2.5 s of wall time
  cfg.max_media_s = 4.0;
  const auto s = run_replay(cfg);
  EXPECT_NEAR(s.wall_s, (4.0 + 1.0) / 4.0, 0.6);   // media plus one GOP of release delay, at 4x
  EXPECT_GT(s.e2e_ms.n, 0u);
  EXPECT_EQ(s.frames_detected + s.frames_dropped, s.frames_offered);  // real time: drops allowed, all counted
}

TEST(Pipeline, MissingModelThrows) {
  auto cfg = base();
  cfg.model = "/nonexistent/model.onnx";
  EXPECT_ANY_THROW(run_replay(cfg));
}

TEST(Pipeline, SpeedTrackMakesAStoppedVehicleSkipLonger) {
  // Stopped (0 m/s) for the whole clip: max_skip_stopped (5) applies instead of max_skip (2).
  const auto csv = fs::temp_directory_path() / "winnow_edge_tests" / "stopped.csv";
  {
    std::ofstream f(csv);
    f << "t_s,speed_mps\n";
    for (int t = 0; t <= 10; ++t) f << t << ",0\n";
  }
  auto cfg = base();
  cfg.stage0 = {.enabled = true, .window = 30, .warmup = 2, .activity_hi = 100.0, .max_skip = 2,
                .stopped_mps = 1.0, .activity_hi_stopped = 100.0, .max_skip_stopped = 5};
  const auto moving = run_replay(cfg);
  cfg.speed_csv = csv.string();
  const auto stopped = run_replay(cfg);
  EXPECT_EQ(moving.gops_decoded, 4);    // warmup (GOPs 0, 1) + max_skip decodes at GOPs 4 and 7
  EXPECT_EQ(stopped.gops_decoded, 3);   // warmup (GOPs 0, 1) + one max_skip decode at GOP 7
}

TEST(Pipeline, TracksCsvAndCountsAreConsistent) {
  auto cfg = base();
  cfg.stage0.enabled = false;
  cfg.tracks_out = (fs::temp_directory_path() / "winnow_edge_tests" / "tracks.csv").string();
  const auto s = run_replay(cfg);
  EXPECT_EQ(s.track_ms.n, static_cast<size_t>(s.frames_detected));  // tracker ran on every detected frame
  EXPECT_LE(s.tracks_confirmed, s.tracks_started);
  std::ifstream f(cfg.tracks_out);
  std::string header, line;
  ASSERT_TRUE(std::getline(f, header));
  EXPECT_EQ(header, "frame,t,id,class,score,x0,y0,x1,y1");
  int rows = 0;
  while (std::getline(f, line)) {
    ++rows;
    EXPECT_EQ(std::count(line.begin(), line.end(), ','), 8) << line;
  }
  EXPECT_EQ(rows == 0, s.tracks_confirmed == 0);
}

TEST(Pipeline, RetrackingTheLogReproducesTheReplayTracksExactly) {
  // Detections are logged at exact float precision, so re-running the tracker on the log
  // (winnow_edge track, used for tuning) must reproduce the replay's own tracks byte for byte.
  auto cfg = base();
  cfg.stage0.enabled = false;
  cfg.detector.post.conf = 0.01f;  // many low-score boxes, so the test pattern yields detections
  std::stringstream log;
  run_replay(cfg, &log);
  ReplayLog rl;
  std::string line;
  while (std::getline(log, line)) rl.parse_line(line);
  ASSERT_FALSE(rl.frames.empty());
  size_t boxes = 0;
  for (const auto& f : rl.frames) boxes += f.dets.size();
  EXPECT_GT(boxes, 0u) << "need detections to make this test meaningful";
  // Re-track and compare with the tracks the replay logged (ids and boxes, as text).
  TrackerConfig tc = cfg.tracker;
  tc.image_w = rl.width;
  tc.image_h = rl.height;
  Tracker tr(tc, class_families(rl.names));
  std::stringstream again;
  for (const auto& f : rl.frames)
    for (const auto& s : tr.update(f.t, f.dets))
      if (s.confirmed && s.matched_now) again << tracks_csv_row(std::lround(f.t * rl.fps), f.t, s, rl.names[static_cast<size_t>(s.cls)]) << '\n';
  cfg.tracks_out = (fs::temp_directory_path() / "winnow_edge_tests" / "tracks_exact.csv").string();
  run_replay(cfg);
  std::ifstream csv(cfg.tracks_out);
  std::string header;
  std::getline(csv, header);
  std::stringstream original;
  original << csv.rdbuf();
  EXPECT_FALSE(original.str().empty()) << "need confirmed tracks to make this test meaningful";
  EXPECT_EQ(again.str(), original.str());
}

TEST(Pipeline, FullLogFilteredByShadowStage0MatchesAStage0RunExactly) {
  // A run with Stage 0 off logs what Stage 0 would have decided per GOP. Keeping only the frames of
  // those GOPs must give exactly the detections of a real Stage-0 run (so one detector pass per clip
  // serves both settings when tuning).
  auto cfg = base();
  cfg.detect_fps = 5;
  cfg.detector.post.conf = 0.01f;
  cfg.stage0 = {.enabled = true, .window = 30, .warmup = 2, .activity_hi = 100.0, .max_skip = 2};
  std::stringstream on_log, off_log;
  run_replay(cfg, &on_log);
  cfg.stage0.enabled = false;
  run_replay(cfg, &off_log);
  ReplayLog on, off;
  std::string line;
  while (std::getline(on_log, line)) on.parse_line(line);
  while (std::getline(off_log, line)) off.parse_line(line);
  ASSERT_EQ(off.gops.size(), 10u);
  ASSERT_EQ(on.gops.size(), 10u);
  for (size_t i = 0; i < 10; ++i) {
    EXPECT_TRUE(off.gops[i].decoded);
    EXPECT_EQ(off.gops[i].stage0, on.gops[i].stage0) << i;
    EXPECT_EQ(on.gops[i].decoded, on.gops[i].stage0) << i;
  }
  const auto filtered = off.stage0_frames();
  ASSERT_EQ(filtered.size(), on.frames.size());
  ASSERT_EQ(on.frames.size(), 4u * 5u);
  for (size_t i = 0; i < filtered.size(); ++i) {
    EXPECT_EQ(filtered[i].t, on.frames[i].t);
    ASSERT_EQ(filtered[i].dets.size(), on.frames[i].dets.size()) << i;
    for (size_t j = 0; j < filtered[i].dets.size(); ++j) {
      EXPECT_EQ(filtered[i].dets[j].cls, on.frames[i].dets[j].cls);
      EXPECT_EQ(filtered[i].dets[j].score, on.frames[i].dets[j].score);
      EXPECT_EQ(filtered[i].dets[j].x0, on.frames[i].dets[j].x0);
      EXPECT_EQ(filtered[i].dets[j].y1, on.frames[i].dets[j].y1);
    }
  }
}

// BUGS.md #63: a clip whose blur finished more than 10 minutes of media after its window lost its
// value and events. History is kept while a cut clip waits.
TEST(ClipHistory, KeepsAWaitingClipsWindowPastTheRetention) {
  winnow::ClipHistory h;
  {
    std::lock_guard lock(h.m);
    for (int i = 0; i <= 50; ++i) h.risk.emplace_back(900.0 + i * 0.2, i == 25 ? 0.9 : 0.1);
  }
  h.hold(905.0);
  {
    std::lock_guard lock(h.m);
    h.prune(900.0 + 782);  // the blur backlog in M4 run 2
    ASSERT_FALSE(h.risk.empty());
    EXPECT_LE(h.risk.front().first, 905.0);
    double peak = 0;
    for (const auto& [t, r] : h.risk) peak = std::max(peak, r);
    EXPECT_DOUBLE_EQ(peak, 0.9);
  }
  h.release(905.0);
  std::lock_guard lock(h.m);
  h.prune(900.0 + 782);
  EXPECT_TRUE(h.risk.empty());  // nothing waits: the usual 10 minutes apply again
}

TEST(ClipHistory, ReleaseRemovesOneHoldOnly) {
  winnow::ClipHistory h;
  h.hold(10.0);
  h.hold(10.0);
  h.release(10.0);
  {
    std::lock_guard lock(h.m);
    for (int i = 0; i < 5; ++i) h.risk.emplace_back(10.0 + i, 0.5);
    h.prune(2000);
    EXPECT_EQ(h.risk.size(), 5u);
  }
  h.release(10.0);
  h.release(99.0);  // unknown: ignored
  std::lock_guard lock(h.m);
  h.prune(2000);
  EXPECT_TRUE(h.risk.empty());
}
