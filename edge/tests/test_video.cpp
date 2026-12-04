// Demux, GOP grouping, decoding and letterboxing on small clips generated with the ffmpeg CLI.
#include <gtest/gtest.h>

#include <cstdlib>
#include <filesystem>
#include <string>

#include "winnow/decode.hpp"
#include "winnow/demux.hpp"
#include "winnow/stage0.hpp"

using namespace winnow;
namespace fs = std::filesystem;

namespace {
// 3 s of 320x240 at 30 fps, closed 1 s GOPs, no B-frames: the reference-encoding shape (SPEC).
std::string make_clip(const std::string& name, int w, int h) {
  const fs::path dir = fs::temp_directory_path() / "winnow_edge_tests";
  fs::create_directories(dir);
  const fs::path out = dir / name;
  if (!fs::exists(out)) {
    const std::string cmd = "ffmpeg -loglevel error -y -f lavfi -i testsrc2=size=" + std::to_string(w) + "x" +
                            std::to_string(h) + ":rate=30 -t 3 -c:v libx264 -pix_fmt yuv420p -g 30 -bf 0 "
                            "-x264-params scenecut=0:open_gop=0 " + out.string();
    if (std::system(cmd.c_str()) != 0) throw std::runtime_error("ffmpeg failed: " + cmd);
  }
  return out.string();
}
}  // namespace

TEST(Demuxer, ReadsInfoAndAllPacketsInOrder) {
  Demuxer d(make_clip("a.mp4", 320, 240));
  EXPECT_EQ(d.info().width, 320);
  EXPECT_EQ(d.info().height, 240);
  EXPECT_NEAR(d.info().fps, 30.0, 1e-6);
  EXPECT_EQ(d.info().codec, "h264");
  int n = 0, keys = 0;
  double last = -1;
  while (auto p = d.next()) {
    EXPECT_GT(p->pts_s, last);
    last = p->pts_s;
    EXPECT_GT(p->size, 0);
    if (p->keyframe) {
      EXPECT_NEAR(p->pts_s, keys * 1.0, 1e-6);
      ++keys;
    }
    ++n;
  }
  EXPECT_EQ(n, 90);
  EXPECT_EQ(keys, 3);
}

TEST(Pipeline, GopsDecodeIndependentlyAfterASkip) {
  Demuxer d(make_clip("a.mp4", 320, 240));
  GopAssembler a;
  std::vector<Gop> gops;
  while (auto p = d.next())
    if (auto g = a.push(std::move(*p))) gops.push_back(std::move(*g));
  if (auto g = a.finish()) gops.push_back(std::move(*g));
  ASSERT_EQ(gops.size(), 3u);
  for (const Gop& g : gops) EXPECT_EQ(g.packets.size(), 30u);

  // The pipeline's assumption: with one decoder thread and no B-frames, every packet of a GOP yields
  // its frame before the GOP ends, so a GOP can be decoded, the next skipped entirely, and decoding
  // restarted at the following keyframe with reset() alone (no end-of-stream drain).
  Decoder dec(d.codecpar(), 1);
  for (size_t i : {0u, 2u}) {
    dec.reset();
    int frames = 0;
    double first = -1;
    for (const PacketInfo& p : gops[i].packets)
      dec.decode(p.data.get(), [&](const AVFrame& f) {
        if (frames++ == 0) first = static_cast<double>(f.pts);
      });
    EXPECT_EQ(frames, 30) << "GOP " << i;
    EXPECT_GE(first, 0) << "GOP " << i;
  }
}

TEST(Letterboxer, ProducesPaddedRgbTensor) {
  Demuxer d(make_clip("wide.mp4", 640, 360));
  Decoder dec(d.codecpar(), 1);
  Letterboxer lbx(640);
  std::vector<float> t;
  Letterbox geo;
  bool got = false;
  while (!got) {
    auto p = d.next();
    ASSERT_TRUE(p);
    dec.decode(p->data.get(), [&](const AVFrame& f) {
      if (!got) { geo = lbx.run(f, t); got = true; }
    });
  }
  ASSERT_EQ(t.size(), 3u * 640 * 640);
  EXPECT_EQ(geo.pad_y, 140);
  EXPECT_FLOAT_EQ(t[0], 114.0f / 255.0f);                       // top padding, R plane
  EXPECT_FLOAT_EQ(t[2 * 640 * 640 + 639 * 640 + 639], 114.0f / 255.0f);  // bottom-right, B plane
  float lo = 1, hi = 0;
  for (size_t i = 140 * 640; i < 500 * 640; ++i) { lo = std::min(lo, t[i]); hi = std::max(hi, t[i]); }
  EXPECT_LT(lo, 0.2f);   // the test pattern has dark and bright areas inside the image band
  EXPECT_GT(hi, 0.8f);
}
