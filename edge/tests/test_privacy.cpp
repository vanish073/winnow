// Face and plate blurring of clips (S8): output decoding, mosaic, timing of the blur, re-encoding.
#include <gtest/gtest.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include "winnow/decode.hpp"
#include "winnow/demux.hpp"
#include "winnow/privacy.hpp"

using namespace winnow;
namespace fs = std::filesystem;

namespace {

std::string run(const std::string& cmd) {
  std::string out;
  FILE* p = popen(cmd.c_str(), "r");
  if (!p) throw std::runtime_error("popen failed");
  char buf[512];
  while (fgets(buf, sizeof buf, p)) out += buf;
  if (pclose(p) != 0) throw std::runtime_error("command failed: " + cmd);
  return out;
}

std::string video_3s() {
  const fs::path out = fs::temp_directory_path() / "winnow_edge_tests" / "blur3.mp4";
  fs::create_directories(out.parent_path());
  if (!fs::exists(out)) {
    const std::string cmd = "ffmpeg -loglevel error -y -f lavfi -i testsrc2=size=640x360:rate=30 -t 3 -c:v libx264 "
                            "-pix_fmt yuv420p -g 30 -bf 0 -b:v 4M -x264-params scenecut=0:open_gop=0 " + out.string();
    if (std::system(cmd.c_str()) != 0) throw std::runtime_error("ffmpeg failed");
  }
  return out.string();
}

std::vector<std::vector<uint8_t>> decode_luma(const std::string& path, int& w, int& h) {
  Demuxer d(path);
  Decoder dec(d.codecpar(), 1);
  std::vector<std::vector<uint8_t>> frames;
  const auto on = [&](const AVFrame& f) {
    w = f.width;
    h = f.height;
    std::vector<uint8_t> y(static_cast<size_t>(f.width) * static_cast<size_t>(f.height));
    for (int r = 0; r < f.height; ++r)
      std::copy_n(f.data[0] + static_cast<ptrdiff_t>(r) * f.linesize[0], f.width, y.begin() + static_cast<ptrdiff_t>(r) * f.width);
    frames.push_back(std::move(y));
  };
  while (auto p = d.next()) dec.decode(p->data.get(), on);
  dec.decode(nullptr, on);
  return frames;
}

// Mean absolute luma difference inside a box.
double region_diff(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, int w, int x0, int y0, int x1, int y1) {
  double s = 0;
  for (int y = y0; y < y1; ++y)
    for (int x = x0; x < x1; ++x) s += std::abs(int(a[static_cast<size_t>(y * w + x)]) - int(b[static_cast<size_t>(y * w + x)]));
  return s / ((x1 - x0) * (y1 - y0));
}

av::FramePtr yuv_frame(int w, int h) {
  av::FramePtr f = av::make_frame();
  f->format = AV_PIX_FMT_YUV420P;
  f->width = w;
  f->height = h;
  if (av_frame_get_buffer(f.get(), 0) < 0) throw std::runtime_error("av_frame_get_buffer");
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) f->data[0][y * f->linesize[0] + x] = static_cast<uint8_t>((x * 7 + y * 13) % 256);
  for (int y = 0; y < h / 2; ++y)
    for (int x = 0; x < w / 2; ++x) {
      f->data[1][y * f->linesize[1] + x] = static_cast<uint8_t>((x * 3) % 256);
      f->data[2][y * f->linesize[2] + x] = static_cast<uint8_t>((y * 5) % 256);
    }
  return f;
}

// Returns a fixed box, but only for frames detected at the given times (seconds from the clip start,
// derived from the call order at detect_fps).
class FixedSource : public BoxSource {
 public:
  FixedSource(PrivacyBox box, std::vector<int> on_calls) : box_(box), on_(std::move(on_calls)) {}
  std::vector<PrivacyBox> detect(const AVFrame&) override {
    const int k = calls_++;
    for (int c : on_)
      if (c == k) return {box_};
    return {};
  }
  int calls() const { return calls_; }

 private:
  PrivacyBox box_;
  std::vector<int> on_;
  int calls_ = 0;
};

}  // namespace

TEST(Privacy, YunetDecodeFollowsOpenCvsFormula) {
  // 64x64 input: grids 8x8, 4x4, 2x2.
  std::vector<float> cls8(64, 0), obj8(64, 0), bbox8(64 * 4, 0), cls16(16, 0), obj16(16, 0), bbox16(64, 0), cls32(4, 0),
      obj32(4, 0), bbox32(16, 0);
  const size_t idx = 2 * 8 + 3;  // row 2, column 3
  cls8[idx] = 0.81f;
  obj8[idx] = 1.5f;  // clamped to 1
  bbox8[idx * 4 + 0] = 0.5f;
  bbox8[idx * 4 + 1] = 0.5f;
  bbox8[idx * 4 + 2] = std::log(2.0f);
  bbox8[idx * 4 + 3] = std::log(4.0f);
  cls16[0] = 0.5f;  // score sqrt(0.5 * 0) = 0: dropped
  YunetOutputs o{{cls8.data(), cls16.data(), cls32.data()}, {obj8.data(), obj16.data(), obj32.data()},
                 {bbox8.data(), bbox16.data(), bbox32.data()}};
  const auto boxes = yunet_decode(o, 64, 64, 0.6f);
  ASSERT_EQ(boxes.size(), 1u);
  EXPECT_NEAR(boxes[0].score, 0.9f, 1e-6);
  EXPECT_NEAR(boxes[0].x0, 20.0f, 1e-4);  // centre (3.5 * 8, 2.5 * 8) = (28, 20), size 16 x 32
  EXPECT_NEAR(boxes[0].y0, 4.0f, 1e-4);
  EXPECT_NEAR(boxes[0].x1, 36.0f, 1e-4);
  EXPECT_NEAR(boxes[0].y1, 36.0f, 1e-4);
  EXPECT_TRUE(yunet_decode(o, 64, 64, 0.95f).empty());
}

TEST(Privacy, NmsKeepsTheBestOfOverlappingBoxes) {
  std::vector<PrivacyBox> b{{PrivacyKind::face, 0, 0, 10, 10, 0.7f},
                            {PrivacyKind::face, 1, 1, 11, 11, 0.9f},
                            {PrivacyKind::face, 50, 50, 60, 60, 0.6f}};
  const auto keep = nms(b, 0.3f);
  ASSERT_EQ(keep.size(), 2u);
  EXPECT_FLOAT_EQ(keep[0].score, 0.9f);
  EXPECT_FLOAT_EQ(keep[1].score, 0.6f);
}

TEST(Privacy, PlateRowsMapFromTheLetterboxToSourcePixels) {
  const Letterbox lb = Letterbox::fit(1280, 720, 640);  // scale 0.5, 140 px bars top and bottom
  const float rows[] = {0, 100, 200, 140, 220, 0, 0.9f,   //
                        0, 300, 300, 320, 310, 0, 0.1f};  // below the score
  const auto boxes = plate_decode(rows, 2, lb, 1280, 720, 0.25f);
  ASSERT_EQ(boxes.size(), 1u);
  EXPECT_EQ(boxes[0].kind, PrivacyKind::plate);
  EXPECT_NEAR(boxes[0].x0, 200, 1e-3);
  EXPECT_NEAR(boxes[0].y0, 120, 1e-3);
  EXPECT_NEAR(boxes[0].x1, 280, 1e-3);
  EXPECT_NEAR(boxes[0].y1, 160, 1e-3);
}

TEST(Privacy, PlateTilesAreSquaresOfTheFrameHeight) {
  EXPECT_EQ(plate_tiles(1920, 1080), (std::vector<int>{0, 840}));
  EXPECT_EQ(plate_tiles(1280, 720), (std::vector<int>{0, 560}));
  EXPECT_EQ(plate_tiles(640, 640), (std::vector<int>{0}));
  EXPECT_EQ(plate_tiles(480, 640), (std::vector<int>{0}));
  EXPECT_EQ(plate_tiles(2560, 720), (std::vector<int>{0, 612, 1226, 1840}));
}

TEST(Privacy, FallbackBandsCoverTwoWheelerPlatesAndPaintedAutoNumbers) {
  const std::vector<std::string> names{"pedestrian", "two_wheeler", "car", "autorickshaw"};
  PrivacyConfig cfg;
  const std::vector<Detection> v{
      {1, 0.9f, 100, 100, 200, 300},  // tall, confident, no plate: band
      {1, 0.9f, 400, 100, 500, 300},  // has a plate inside: nothing
      {1, 0.2f, 600, 100, 700, 300},  // not confident enough
      {1, 0.9f, 800, 100, 850, 150},  // too small (50 px)
      {2, 0.9f, 900, 100, 1000, 300}, // a car: the plate model's job
      {3, 0.9f, 1000, 400, 1400, 800},  // an auto 400 px tall: painted-number band, even with a plate
      {3, 0.9f, 1500, 400, 1600, 550},  // an auto 150 px tall: too small
  };
  const std::vector<PrivacyBox> plates{{PrivacyKind::plate, 440, 200, 470, 215, 0.8f},
                                       {PrivacyKind::plate, 1180, 700, 1220, 720, 0.8f}};
  const auto bands = fallback_bands(v, names, plates, cfg);
  ASSERT_EQ(bands.size(), 2u);
  EXPECT_FLOAT_EQ(bands[1].x0, 1020);  // 5%..95% of the width, 55%..85% of the height
  EXPECT_FLOAT_EQ(bands[1].x1, 1380);
  EXPECT_FLOAT_EQ(bands[1].y0, 620);
  EXPECT_FLOAT_EQ(bands[1].y1, 740);
  EXPECT_EQ(bands[0].kind, PrivacyKind::plate_fallback);
  EXPECT_FLOAT_EQ(bands[0].x0, 115);  // 15%..85% of the width, 15%..60% of the height
  EXPECT_FLOAT_EQ(bands[0].x1, 185);
  EXPECT_FLOAT_EQ(bands[0].y0, 130);
  EXPECT_FLOAT_EQ(bands[0].y1, 220);
  EXPECT_STREQ(kind_name(bands[0].kind), "plate_fallback");
}

TEST(Privacy, GrownBoxesStayInsideTheImage) {
  const PrivacyBox g = grown({PrivacyKind::plate, 2, 10, 42, 30, 1}, 0.25f, 40, 100);
  EXPECT_FLOAT_EQ(g.x0, 0);
  EXPECT_FLOAT_EQ(g.y0, 5);
  EXPECT_FLOAT_EQ(g.x1, 40);
  EXPECT_FLOAT_EQ(g.y1, 35);
}

TEST(Privacy, MosaicFillsCellsWithTheirMeanAndTouchesNothingElse) {
  av::FramePtr f = yuv_frame(64, 64);
  av::FramePtr before = yuv_frame(64, 64);
  mosaic(*f, {PrivacyKind::face, 9.5f, 9.5f, 30.2f, 30.2f, 1}, 8);  // outward to even: [8, 32)
  for (int y = 0; y < 64; ++y)
    for (int x = 0; x < 64; ++x) {
      const bool inside = x >= 8 && x < 32 && y >= 8 && y < 32;
      const uint8_t v = f->data[0][y * f->linesize[0] + x], v0 = before->data[0][y * before->linesize[0] + x];
      if (!inside) {
        ASSERT_EQ(v, v0) << x << "," << y;
        continue;
      }
      // 8 px cells starting at 8: every pixel equals its cell's first pixel, which is the cell mean.
      const int cx = 8 + (x - 8) / 8 * 8, cy = 8 + (y - 8) / 8 * 8;
      ASSERT_EQ(v, f->data[0][cy * f->linesize[0] + cx]);
    }
  // Cell [8, 16) x [8, 16): the rounded mean of the original values.
  int sum = 0;
  for (int y = 8; y < 16; ++y)
    for (int x = 8; x < 16; ++x) sum += before->data[0][y * before->linesize[0] + x];
  EXPECT_EQ(f->data[0][8 * f->linesize[0] + 8], (sum + 32) / 64);
  // Chroma: the matching half-size region is constant per cell, outside unchanged.
  EXPECT_EQ(f->data[1][4 * f->linesize[1] + 4], f->data[1][7 * f->linesize[1] + 7]);
  EXPECT_EQ(f->data[1][2 * f->linesize[1] + 2], before->data[1][2 * before->linesize[1] + 2]);
}

TEST(Privacy, MosaicCellsGrowWithTheBox) {
  av::FramePtr f = yuv_frame(256, 256);
  mosaic(*f, {PrivacyKind::plate, 0, 0, 120, 60, 1}, 8);  // longest side 120 -> 20 px cells
  const auto y = [&](int x, int r) { return f->data[0][r * f->linesize[0] + x]; };
  EXPECT_EQ(y(0, 0), y(19, 19));
  EXPECT_NE(y(0, 0), y(20, 0));
}

TEST(Privacy, MosaicRejectsOtherPixelFormats) {
  av::FramePtr f = yuv_frame(16, 16);
  f->format = AV_PIX_FMT_RGB24;
  EXPECT_THROW(mosaic(*f, {PrivacyKind::face, 0, 0, 8, 8, 1}, 8), std::invalid_argument);
}

TEST(Privacy, BlurAppliesEachDetectionWithinTheHoldWindowOnly) {
  const std::string in = video_3s();
  const fs::path out = fs::temp_directory_path() / "winnow_edge_tests" / "blur3_out.mp4";
  fs::remove(out);
  PrivacyConfig cfg;
  cfg.detect_fps = 5;  // detections on frames 0, 6, 12, ... (call k -> frame 6k)
  cfg.hold_s = 0.2;
  cfg.grow = 0;
  // A box only in the detection at t = 1.0 s (call 5, frame 30): frames within 0.2 s, 24..36, are blurred.
  FixedSource src({PrivacyKind::plate, 200, 100, 440, 260, 0.9f}, {5});
  const BlurStats st = blur_clip(in, out.string(), src, cfg);
  EXPECT_EQ(st.frames, 90);
  EXPECT_EQ(st.detected_frames, 15);
  EXPECT_EQ(src.calls(), 15);
  EXPECT_EQ(st.plates, 1);
  EXPECT_EQ(st.bytes_out, static_cast<int64_t>(fs::file_size(out)));

  int w = 0, h = 0;
  const auto a = decode_luma(in, w, h), b = decode_luma(out.string(), w, h);
  ASSERT_EQ(b.size(), 90u);
  for (int i = 0; i < 90; ++i) {
    const double d = region_diff(a[static_cast<size_t>(i)], b[static_cast<size_t>(i)], w, 200, 100, 440, 260);
    if (i >= 24 && i <= 36) EXPECT_GT(d, 8.0) << "frame " << i << " should be pixelated";
    else EXPECT_LT(d, 4.0) << "frame " << i << " should only differ by re-encoding";
  }
}

TEST(Privacy, TheAutomaticHoldCoversOneMissedDetection) {
  const std::string in = video_3s();  // 30 fps
  const fs::path out = fs::temp_directory_path() / "winnow_edge_tests" / "blur3_missed.mp4";
  fs::remove(out);
  PrivacyConfig cfg;
  cfg.detect_fps = 5;  // detections on frames 0, 6, 12, ... (call k -> frame 6k)
  ASSERT_EQ(cfg.hold_s, 0.0);  // automatic: 0.2 s + one frame = 7 frames
  cfg.grow = 0;
  // Found at calls 4 and 6 (frames 24 and 36), missed at call 5 (frame 30, itself a detection frame).
  FixedSource src({PrivacyKind::plate, 200, 100, 440, 260, 0.9f}, {4, 6});
  blur_clip(in, out.string(), src, cfg);
  int w = 0, h = 0;
  const auto a = decode_luma(in, w, h), b = decode_luma(out.string(), w, h);
  ASSERT_EQ(b.size(), 90u);
  for (int i = 0; i < 90; ++i) {
    const double d = region_diff(a[static_cast<size_t>(i)], b[static_cast<size_t>(i)], w, 200, 100, 440, 260);
    if (i >= 17 && i <= 43) EXPECT_GT(d, 8.0) << "frame " << i << " should be pixelated";
    else EXPECT_LT(d, 4.0) << "frame " << i << " should only differ by re-encoding";
  }
}

TEST(Privacy, BridgePairsNearbyBoxesOfTheSameKindIntoHulls) {
  const std::vector<PrivacyBox> a{{PrivacyKind::face, 100, 100, 120, 120, 0.9f}, {PrivacyKind::plate, 500, 500, 540, 520, 0.8f}};
  const std::vector<PrivacyBox> b{{PrivacyKind::face, 190, 104, 210, 124, 0.7f},   // moved 90 px: 4.5 sides
                                  {PrivacyKind::face, 900, 100, 920, 120, 0.9f},   // too far
                                  {PrivacyKind::plate, 505, 500, 545, 520, 0.6f}};
  const auto h = bridge(a, b);
  ASSERT_EQ(h.size(), 2u);
  EXPECT_EQ(h[0].kind, PrivacyKind::face);
  EXPECT_FLOAT_EQ(h[0].x0, 100);
  EXPECT_FLOAT_EQ(h[0].y0, 100);
  EXPECT_FLOAT_EQ(h[0].x1, 210);
  EXPECT_FLOAT_EQ(h[0].y1, 124);
  EXPECT_FLOAT_EQ(h[0].score, 0.7f);
  EXPECT_EQ(h[1].kind, PrivacyKind::plate);
  EXPECT_FLOAT_EQ(h[1].x1, 545);
  // A box is not paired with another kind, nor with one of very different size.
  EXPECT_TRUE(bridge({{PrivacyKind::face, 0, 0, 10, 10, 1}}, {{PrivacyKind::plate, 0, 0, 10, 10, 1}}).empty());
  EXPECT_TRUE(bridge({{PrivacyKind::face, 0, 0, 10, 10, 1}}, {{PrivacyKind::face, 0, 0, 30, 30, 1}}).empty());
}

namespace {
// A box that moves 120 px to the right per detection (one detection every 6 frames).
class MovingSource : public BoxSource {
 public:
  std::vector<PrivacyBox> detect(const AVFrame&) override {
    const float x = 40.0f + 120.0f * static_cast<float>(calls_++);
    return {{PrivacyKind::face, x, 150, x + 40, 190, 0.9f}};
  }

 private:
  int calls_ = 0;
};
}  // namespace

TEST(Privacy, AFastMoverIsCoveredBetweenDetections) {
  const std::string in = video_3s();
  const fs::path out = fs::temp_directory_path() / "winnow_edge_tests" / "blur3_moving.mp4";
  fs::remove(out);
  PrivacyConfig cfg;
  cfg.detect_fps = 5;
  cfg.hold_s = 0.2;
  cfg.grow = 0;
  MovingSource src;
  blur_clip(in, out.string(), src, cfg);
  int w = 0, h = 0;
  const auto a = decode_luma(in, w, h), b = decode_luma(out.string(), w, h);
  // Frame 3 lies halfway between the detections at frames 0 (x 40-80) and 6 (x 160-200): an object
  // moving steadily is at x 100-140 there, outside both detected boxes but inside their hull.
  EXPECT_GT(region_diff(a[3], b[3], w, 100, 150, 140, 190), 8.0);
}

TEST(Privacy, BlurredClipIsAValidReferenceLikeEncoding) {
  const std::string in = video_3s();
  const fs::path out = fs::temp_directory_path() / "winnow_edge_tests" / "blur3_probe.mp4";
  fs::remove(out);
  PrivacyConfig cfg;
  FixedSource none({}, {});
  blur_clip(in, out.string(), none, cfg);
  EXPECT_EQ(run("ffprobe -v error -select_streams v:0 -count_frames -show_entries "
                "stream=codec_name,profile,width,height,nb_read_frames,has_b_frames -of default=nw=1 " + out.string()),
            "codec_name=h264\nprofile=High\nwidth=640\nheight=360\nhas_b_frames=0\nnb_read_frames=90\n");
  // A keyframe every 30 frames (1 s GOPs), as the reference encoding.
  EXPECT_EQ(run("ffprobe -v error -select_streams v:0 -show_entries frame=key_frame -of csv=p=0 " + out.string() +
                " | grep -n '^1' | cut -d: -f1 | tr '\\n' ' '"),
            "1 31 61 ");
  EXPECT_EQ(run("ffmpeg -v error -i " + out.string() + " -f null - 2>&1"), "");
}

TEST(Privacy, BlurredClipReadsBackAtItsOwnFrameRate) {
  // The blurred clip's duration ends at its last frame's start, so its average frame rate is
  // 90 / 2.967 = 30.34; the frame rate the edge reads back, and writes in the replay's video line
  // for the dashboard, must still be 30 (bug 65).
  const std::string in = video_3s();
  const fs::path out = fs::temp_directory_path() / "winnow_edge_tests" / "blur3_fps.mp4";
  fs::remove(out);
  PrivacyConfig cfg;
  FixedSource none({}, {});
  blur_clip(in, out.string(), none, cfg);
  EXPECT_DOUBLE_EQ(Demuxer(in).info().fps, 30.0);
  EXPECT_DOUBLE_EQ(Demuxer(out.string()).info().fps, 30.0);
}

TEST(Privacy, ModelsLoadAndFindNothingInATestPattern) {
  PrivacyConfig cfg;
  cfg.face_model = WINNOW_FACE_MODEL;
  cfg.plate_model = WINNOW_PLATE_MODEL;
  cfg.vehicle_model = WINNOW_MODEL_PATH;
  PrivacyDetector det(cfg);
  Demuxer d(video_3s());
  Decoder dec(d.codecpar(), 1);
  int frames = 0;
  std::vector<PrivacyBox> found;
  const auto on = [&](const AVFrame& f) {
    if (frames++ % 30 == 0)
      for (const PrivacyBox& b : det.detect(f)) found.push_back(b);
  };
  while (auto p = d.next()) dec.decode(p->data.get(), on);
  dec.decode(nullptr, on);
  EXPECT_EQ(frames, 90);
  EXPECT_TRUE(found.empty()) << found.size() << " boxes in a test pattern";
}

TEST(Privacy, FaceModelMustHaveADynamicInput) {
  PrivacyConfig cfg;
  cfg.face_model = WINNOW_MODEL_PATH;  // the vehicle detector: fixed 640x640
  cfg.plate_model = WINNOW_PLATE_MODEL;
  EXPECT_THROW(PrivacyDetector det(cfg), std::exception);
}
