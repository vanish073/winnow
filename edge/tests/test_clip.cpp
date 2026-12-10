// Ring buffer, clip trigger, clip cutting and the stream-copy remux (S8).
#include <gtest/gtest.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>

#include "winnow/clip.hpp"
#include "winnow/decode.hpp"
#include "winnow/demux.hpp"
#include "winnow/pipeline.hpp"
#include "winnow/remux.hpp"
#include "winnow/uploader.hpp"

using namespace winnow;
namespace fs = std::filesystem;

namespace {

// A GOP of `frames` frames at 30 fps starting at second `index`, `bytes` compressed bytes, no packet data.
std::shared_ptr<const Gop> fake_gop(int64_t index, int64_t bytes = 1000, int frames = 30) {
  auto g = std::make_shared<Gop>();
  g->index = index;
  g->start_s = static_cast<double>(index);
  g->end_s = g->start_s + (frames - 1) / 30.0;
  g->key_bytes = bytes;
  return g;
}

constexpr double kFrame = 1.0 / 30.0;

ClipConfig clip_cfg(int64_t budget = int64_t{1} << 30) {
  ClipConfig c;
  c.enabled = true;
  c.ring_budget_bytes = budget;
  return c;
}

// Feeds GOPs [from, to) into the ring and collects what the cutter makes ready.
std::vector<ClipPlan> feed(GopRing& ring, ClipCutter& cut, int64_t from, int64_t to) {
  std::vector<ClipPlan> out;
  for (int64_t i = from; i < to; ++i) {
    ring.push(fake_gop(i));
    for (ClipPlan& c : cut.ready(ring)) out.push_back(std::move(c));
  }
  return out;
}

std::string run(const std::string& cmd) {
  std::string out;
  FILE* p = popen(cmd.c_str(), "r");
  if (!p) throw std::runtime_error("popen failed");
  char buf[512];
  while (fgets(buf, sizeof buf, p)) out += buf;
  if (pclose(p) != 0) throw std::runtime_error("command failed: " + cmd);
  return out;
}

// 10 s of 640x360 at 30 fps with 1 s GOPs and no B-frames, like the reference encoding.
std::string video_10s() {
  const fs::path out = fs::temp_directory_path() / "winnow_edge_tests" / "clip10.mp4";
  fs::create_directories(out.parent_path());
  if (!fs::exists(out)) {
    const std::string cmd = "ffmpeg -loglevel error -y -f lavfi -i testsrc2=size=640x360:rate=30 -t 10 -c:v libx264 "
                            "-pix_fmt yuv420p -g 30 -bf 0 -x264-params scenecut=0:open_gop=0 " + out.string();
    if (std::system(cmd.c_str()) != 0) throw std::runtime_error("ffmpeg failed");
  }
  return out.string();
}

std::vector<std::shared_ptr<const Gop>> read_gops(const std::string& path) {
  Demuxer d(path);
  GopAssembler a;
  std::vector<std::shared_ptr<const Gop>> gops;
  while (auto p = d.next())
    if (auto g = a.push(std::move(*p))) gops.push_back(share_gop(*g));
  if (auto g = a.finish()) gops.push_back(share_gop(*g));
  return gops;
}

// Luma plane of every decoded frame.
std::vector<std::vector<uint8_t>> decode_luma(const std::string& path) {
  Demuxer d(path);
  Decoder dec(d.codecpar(), 1);
  std::vector<std::vector<uint8_t>> frames;
  const auto on = [&](const AVFrame& f) {
    std::vector<uint8_t> y(static_cast<size_t>(f.width) * static_cast<size_t>(f.height));
    for (int r = 0; r < f.height; ++r)
      std::copy_n(f.data[0] + static_cast<ptrdiff_t>(r) * f.linesize[0], f.width, y.begin() + static_cast<ptrdiff_t>(r) * f.width);
    frames.push_back(std::move(y));
  };
  while (auto p = d.next()) dec.decode(p->data.get(), on);
  dec.decode(nullptr, on);
  return frames;
}

std::string probe(const std::string& path, const std::string& entries) {
  return run("ffprobe -v error -select_streams v:0 -count_frames -show_entries " + entries + " -of default=nw=1 " + path);
}

}  // namespace

// --- ring ---

TEST(GopRing, KeepsTheNewestGopsWithinTheBudget) {
  GopRing ring(3500);
  for (int i = 0; i < 6; ++i) ring.push(fake_gop(i));
  ASSERT_EQ(ring.gops().size(), 3u);
  EXPECT_EQ(ring.gops().front()->index, 3);
  EXPECT_EQ(ring.bytes(), 3000);
  EXPECT_EQ(ring.evicted(), 3);
  EXPECT_EQ(ring.peak_bytes(), 4000);  // measured before evicting
  EXPECT_NEAR(ring.span_s(), 5 + 29 / 30.0 - 3, 1e-9);
}

TEST(GopRing, AlwaysKeepsTheNewestGopEvenOverBudget) {
  GopRing ring(500);
  ring.push(fake_gop(0, 1000));
  ring.push(fake_gop(1, 2000));
  ASSERT_EQ(ring.gops().size(), 1u);
  EXPECT_EQ(ring.gops().front()->index, 1);
}

// --- trigger: the same cases as eval/tests/test_winnow.py (rising policy) ---

TEST(ClipTrigger, FiresOnRisingCrossingsAtLeastTheGapApart) {
  ClipTrigger trig(0.5, 5.0);
  std::vector<double> fired;
  for (int k = 0; k < 300; ++k) {
    const double t = k * 0.2;
    const bool high = (k >= 150 && k < 200) || (k >= 260 && k < 265);  // 30.0-39.8 s, 52.0-52.8 s
    if (trig.update(t, high ? 0.6 : 0.0)) fired.push_back(t);
  }
  ASSERT_EQ(fired.size(), 2u);
  EXPECT_NEAR(fired[0], 30.0, 1e-9);
  EXPECT_NEAR(fired[1], 52.0, 1e-9);
}

TEST(ClipTrigger, StrictlyAboveAndRespectsTheGap) {
  ClipTrigger trig(0.5, 5.0);
  EXPECT_FALSE(trig.update(0.0, 0.5));   // equal is not above
  EXPECT_TRUE(trig.update(1.0, 0.6));
  EXPECT_FALSE(trig.update(2.0, 0.0));
  EXPECT_FALSE(trig.update(4.0, 0.9));   // rising again, but within 5 s
  EXPECT_FALSE(trig.update(5.0, 0.0));
  EXPECT_TRUE(trig.update(6.0, 0.9));    // exactly 5 s after the first
}

// --- cutter ---

TEST(ClipCutter, CutsTheCommonClipShapeOnGopBoundaries) {
  GopRing ring(int64_t{1} << 30);
  ClipCutter cut(clip_cfg(), kFrame);
  auto early = feed(ring, cut, 0, 31);
  cut.add_trigger(30.4);                         // wants [15.4, 35.4)
  EXPECT_TRUE(early.empty());
  EXPECT_TRUE(feed(ring, cut, 31, 35).empty());  // GOP 35 (holding 35.4) not recorded yet
  auto clips = feed(ring, cut, 35, 37);
  ASSERT_EQ(clips.size(), 1u);
  const ClipPlan& c = clips[0];
  ASSERT_EQ(c.gops.size(), 21u);                 // GOPs 15..35, snapped outward
  EXPECT_EQ(c.gops.front()->index, 15);
  EXPECT_EQ(c.gops.back()->index, 35);
  EXPECT_DOUBLE_EQ(c.start_s, 15.0);
  EXPECT_NEAR(c.end_s, 36.0, 1e-9);
  EXPECT_NEAR(c.lead_up_s, 15.4, 1e-9);
  EXPECT_EQ(c.missing_lead_up_s, 0.0);
  EXPECT_FALSE(c.continues);
  EXPECT_EQ(c.bytes, 21 * 1000);
  EXPECT_EQ(cut.open(), 0u);
}

TEST(ClipCutter, ExactBoundaryTriggerTakesNoExtraGop) {
  GopRing ring(int64_t{1} << 30);
  ClipCutter cut(clip_cfg(), kFrame);
  feed(ring, cut, 0, 31);
  cut.add_trigger(30.0);  // wants [15, 35): GOPs 15..34
  auto clips = feed(ring, cut, 31, 36);
  ASSERT_EQ(clips.size(), 1u);
  EXPECT_EQ(clips[0].gops.front()->index, 15);
  EXPECT_EQ(clips[0].gops.back()->index, 34);
}

TEST(ClipCutter, NearTheStartTheLeadUpIsWhatWasRecorded) {
  GopRing ring(int64_t{1} << 30);
  ClipCutter cut(clip_cfg(), kFrame);
  feed(ring, cut, 0, 6);
  cut.add_trigger(5.0);
  auto clips = feed(ring, cut, 6, 12);
  ASSERT_EQ(clips.size(), 1u);
  EXPECT_EQ(clips[0].gops.front()->index, 0);
  EXPECT_NEAR(clips[0].lead_up_s, 5.0, 1e-9);
  EXPECT_EQ(clips[0].missing_lead_up_s, 0.0);
}

TEST(ClipCutter, OverlappingTriggersMergeWhileTheClipIsOpen) {
  GopRing ring(int64_t{1} << 30);
  ClipCutter cut(clip_cfg(), kFrame);
  feed(ring, cut, 0, 31);
  cut.add_trigger(30.0);
  feed(ring, cut, 31, 34);
  cut.add_trigger(33.0);  // [18, 38) overlaps [15, 35)
  auto clips = feed(ring, cut, 34, 40);
  ASSERT_EQ(clips.size(), 1u);
  EXPECT_EQ(clips[0].triggers.size(), 2u);
  EXPECT_EQ(clips[0].gops.front()->index, 15);
  EXPECT_EQ(clips[0].gops.back()->index, 37);
}

TEST(ClipCutter, ATriggerAfterACutClipContinuesItWithoutRepeatingGops) {
  GopRing ring(int64_t{1} << 30);
  ClipCutter cut(clip_cfg(), kFrame);
  feed(ring, cut, 0, 31);
  cut.add_trigger(30.0);
  auto first = feed(ring, cut, 31, 36);
  ASSERT_EQ(first.size(), 1u);
  feed(ring, cut, 36, 41);
  cut.add_trigger(40.0);  // wants [25, 45); 25..34 are already in clip 0
  auto second = feed(ring, cut, 41, 46);
  ASSERT_EQ(second.size(), 1u);
  EXPECT_EQ(second[0].gops.front()->index, 35);
  EXPECT_EQ(second[0].gops.back()->index, 44);
  ASSERT_TRUE(second[0].continues);
  EXPECT_EQ(*second[0].continues, first[0].id);
  EXPECT_EQ(second[0].missing_lead_up_s, 0.0);
  EXPECT_NEAR(second[0].lead_up_s, 5.0, 1e-9);
}

TEST(ClipCutter, ReportsLeadUpTheRingHadAlreadyDropped) {
  GopRing ring(10 * 1000);  // only 10 one-second GOPs fit
  ClipCutter cut(clip_cfg(), kFrame);
  feed(ring, cut, 0, 31);
  cut.add_trigger(30.0);
  auto clips = feed(ring, cut, 31, 36);
  ASSERT_EQ(clips.size(), 1u);
  EXPECT_EQ(clips[0].gops.front()->index, 25);  // ring held 25..34 when GOP 34 completed
  EXPECT_NEAR(clips[0].missing_lead_up_s, 10.0, 1e-9);
  EXPECT_NEAR(clips[0].lead_up_s, 5.0, 1e-9);
}

TEST(ClipCutter, FinishCutsOpenClipsAsTruncated) {
  GopRing ring(int64_t{1} << 30);
  ClipCutter cut(clip_cfg(), kFrame);
  feed(ring, cut, 0, 59);
  cut.add_trigger(58.0);
  feed(ring, cut, 59, 60);
  EXPECT_EQ(cut.open(), 1u);
  auto clips = cut.finish(ring);
  ASSERT_EQ(clips.size(), 1u);
  EXPECT_TRUE(clips[0].truncated);
  EXPECT_EQ(clips[0].gops.front()->index, 43);
  EXPECT_EQ(clips[0].gops.back()->index, 59);
}

// --- remux ---

TEST(Remux, StreamCopyKeepsEveryFrameBitExact) {
  const std::string src = video_10s();
  const auto gops = read_gops(src);
  ASSERT_EQ(gops.size(), 10u);
  const fs::path out = fs::temp_directory_path() / "winnow_edge_tests" / "remux_3_6.mp4";
  fs::remove(out);
  Demuxer d(src);
  const std::vector<std::shared_ptr<const Gop>> part(gops.begin() + 3, gops.begin() + 7);
  const int64_t bytes = write_mp4(out.string(), d.codecpar(), d.time_base(), part);
  EXPECT_EQ(bytes, static_cast<int64_t>(fs::file_size(out)));
  EXPECT_FALSE(fs::exists(out.string() + ".tmp"));

  const std::string info = probe(out.string(), "stream=codec_name,nb_read_frames,start_time,duration");
  EXPECT_NE(info.find("codec_name=h264"), std::string::npos) << info;
  EXPECT_NE(info.find("nb_read_frames=120"), std::string::npos) << info;
  EXPECT_NE(info.find("start_time=0.000000"), std::string::npos) << info;
  EXPECT_NE(info.find("duration=4.000000"), std::string::npos) << info;
  // The first frame is a keyframe and the clip decodes without errors.
  EXPECT_EQ(run("ffprobe -v error -select_streams v:0 -show_entries frame=key_frame -of csv=p=0 -read_intervals %+#1 " +
                out.string()), "1\n");
  EXPECT_EQ(run("ffmpeg -v error -i " + out.string() + " -f null - 2>&1"), "");

  const auto all = decode_luma(src), clip = decode_luma(out.string());
  ASSERT_EQ(clip.size(), 120u);
  for (size_t i = 0; i < clip.size(); ++i) ASSERT_EQ(clip[i], all[90 + i]) << "frame " << i;
}

TEST(Remux, RefusesGapsAndLeavesNoFileBehind) {
  const std::string src = video_10s();
  const auto gops = read_gops(src);
  const fs::path out = fs::temp_directory_path() / "winnow_edge_tests" / "remux_gap.mp4";
  fs::remove(out);
  Demuxer d(src);
  EXPECT_THROW(write_mp4(out.string(), d.codecpar(), d.time_base(), {gops[1], gops[3]}), std::invalid_argument);
  EXPECT_FALSE(fs::exists(out));
  EXPECT_FALSE(fs::exists(out.string() + ".tmp"));
}

// --- the replay pipeline with clips ---

TEST(PipelineClips, ManualTriggerCutsAValidClipWithItsLeadUp) {
  ReplayConfig cfg;
  cfg.video = video_10s();
  cfg.model = WINNOW_MODEL_PATH;
  cfg.speed = 0;
  cfg.detect_fps = 2;
  const fs::path dir = fs::temp_directory_path() / "winnow_edge_tests" / "clips_manual";
  fs::remove_all(dir);
  cfg.clip.enabled = true;
  cfg.clip.out_dir = dir.string();
  cfg.clip.blur = false;
  cfg.clip.pre_s = 3;
  cfg.clip.post_s = 2;
  cfg.clip.manual_triggers = {6.0};  // detected frames are at 0, 0.5, ... so this fires at 6.0
  std::ostringstream log;
  const ReplayStats s = run_replay(cfg, &log);
  EXPECT_EQ(s.triggers, 1);
  EXPECT_EQ(s.clips, 1);
  EXPECT_EQ(s.clips_missing_lead_up, 0);
  const fs::path clip = dir / "clip_0000.mp4";
  ASSERT_TRUE(fs::exists(clip));
  EXPECT_EQ(s.clip_bytes, static_cast<int64_t>(fs::file_size(clip)));
  // [3, 8) -> GOPs 3..7: 5 s, 150 frames, identical to the source frames 90..239.
  const auto all = decode_luma(cfg.video), part = decode_luma(clip.string());
  ASSERT_EQ(part.size(), 150u);
  EXPECT_EQ(part.front(), all[90]);
  EXPECT_EQ(part.back(), all[239]);
  const std::string text = log.str();
  EXPECT_NE(text.find("\"type\":\"trigger\",\"t\":6,"), std::string::npos) << text.substr(0, 400);
  EXPECT_NE(text.find("\"type\":\"clip\",\"id\":0,\"triggers\":[6]"), std::string::npos);
  EXPECT_NE(text.find("\"lead_up_s\":3.000"), std::string::npos);
  EXPECT_NE(text.find("\"clips\":{\"triggers\":1,\"clips\":1,"), std::string::npos);
}

TEST(PipelineClips, FinishedClipsAreQueuedForUploadWithTheirMeta) {
  ReplayConfig cfg;
  cfg.video = video_10s();
  cfg.model = WINNOW_MODEL_PATH;
  cfg.speed = 0;
  cfg.detect_fps = 2;
  const fs::path dir = fs::temp_directory_path() / "winnow_edge_tests" / "clips_queue";
  fs::remove_all(dir);
  fs::create_directories(dir);
  cfg.clip.enabled = true;
  cfg.clip.out_dir = (dir / "clips").string();
  cfg.clip.blur = false;
  cfg.clip.pre_s = 3;
  cfg.clip.post_s = 2;
  // The button is pressed at 5.7 s; it fires at the next detected frame, 6.0 s.
  cfg.clip.manual_triggers = {5.7};
  cfg.upload_db = (dir / "q.sqlite").string();
  cfg.vehicle_id = "car-1";
  cfg.config_version = 3;
  std::ostringstream log;
  const ReplayStats s = run_replay(cfg, &log);
  ASSERT_EQ(s.clips, 1);
  UploadDb q(cfg.upload_db);
  const auto pending = q.clips("pending");
  ASSERT_EQ(pending.size(), 1u);
  const QueuedClip& c = pending[0];
  EXPECT_EQ(c.path, (dir / "clips" / "clip_0000.mp4").string());
  EXPECT_EQ(c.bytes, static_cast<int64_t>(fs::file_size(c.path)));
  EXPECT_TRUE(c.button);
  EXPECT_DOUBLE_EQ(c.value, 0);  // synthetic video: no risk event, so frame risk 0
  const std::string stem = fs::path(cfg.video).stem().string();
  EXPECT_EQ(c.meta.rfind("{\"v\":1,\"vehicle\":\"car-1\",\"drive\":\"" + stem + "\",", 0), 0u) << c.meta;
  EXPECT_NE(c.meta.find("\"drive\":\"" + stem + "\",\"config\":3,\"clip\":{"), std::string::npos) << c.meta;
  EXPECT_NE(log.str().find("{\"type\":\"config\",\"version\":3,"), std::string::npos);
  EXPECT_NE(c.meta.find("\"clip\":{\"start\":3,\"end\":8,\"triggers\":[6],\"value\":0,\"button\":true}"),
            std::string::npos) << c.meta;
  // The detector tracks one shape of the test pattern as a bus; only its frames inside [3, 8) count.
  EXPECT_NE(c.meta.find("\"events\":[],\"tracks\":[{\"track\":3,\"class\":\"bus\",\"first\":5.5,\"last\":7.5,"
                        "\"frames\":2,\"max_risk\":0}]}"),
            std::string::npos) << c.meta;
  EXPECT_NE(log.str().find("\"type\":\"queued\",\"id\":0,"), std::string::npos);
}

TEST(PipelineClips, QueuedMetaCarriesWhereAndWhenWithItsSource) {
  ReplayConfig cfg;
  cfg.video = video_10s();
  cfg.model = WINNOW_MODEL_PATH;
  cfg.speed = 0;
  cfg.detect_fps = 2;
  const fs::path dir = fs::temp_directory_path() / "winnow_edge_tests" / "clips_place";
  fs::remove_all(dir);
  fs::create_directories(dir);
  cfg.clip.enabled = true;
  cfg.clip.out_dir = (dir / "clips").string();
  cfg.clip.blur = false;
  cfg.clip.pre_s = 3;
  cfg.clip.post_s = 2;
  cfg.clip.manual_triggers = {5.7};  // fires at 6.0 s, as above
  cfg.upload_db = (dir / "q.sqlite").string();
  {
    std::ofstream g(dir / "route.csv");
    g << "t,lat,lon\n";
    for (int t = 0; t <= 10; ++t) g << t << "," << 12.9 + 0.001 * t << "," << 77.6 + 0.002 * t << "\n";
  }
  cfg.gps_csv = (dir / "route.csv").string();
  cfg.gps_illustrative = true;
  cfg.start_time = "2026-11-20T23:59:58+05:30";
  std::ostringstream log;
  ASSERT_EQ(run_replay(cfg, &log).clips, 1);
  const auto pending = UploadDb(cfg.upload_db).clips("pending");
  ASSERT_EQ(pending.size(), 1u);
  const std::string& m = pending[0].meta;
  // The clip starts at 3 s: two seconds before midnight plus three is the next day.
  EXPECT_NE(m.find(",\"recorded_at\":\"2026-11-21T00:00:01.000+05:30\""), std::string::npos) << m;
  // Position at the trigger, 6 s.
  EXPECT_NE(m.find(",\"location\":{\"lat\":12.9060000,\"lon\":77.6120000},\"location_source\":\"illustrative\","),
            std::string::npos) << m;
}

TEST(PipelineClips, ClipsAreOffByDefaultAndRiskBelowTheThresholdCutsNothing) {
  ReplayConfig cfg;
  cfg.video = video_10s();
  cfg.model = WINNOW_MODEL_PATH;
  cfg.speed = 0;
  cfg.detect_fps = 2;
  EXPECT_FALSE(cfg.clip.enabled);
  const fs::path dir = fs::temp_directory_path() / "winnow_edge_tests" / "clips_none";
  fs::remove_all(dir);
  cfg.clip.enabled = true;
  cfg.clip.out_dir = dir.string();
  cfg.clip.blur = false;
  const ReplayStats s = run_replay(cfg);
  EXPECT_EQ(s.triggers, 0);  // a test pattern has no risk
  EXPECT_EQ(s.clips, 0);
  EXPECT_TRUE(fs::is_empty(dir));
}
