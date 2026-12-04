// The whole replay pipeline on a generated clip with the committed model.
#include <gtest/gtest.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "winnow/pipeline.hpp"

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
