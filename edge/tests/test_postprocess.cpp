#include <gtest/gtest.h>

#include <vector>

#include "winnow/detector.hpp"

using namespace winnow;

namespace {
// Builds a [4 + classes, anchors] output tensor (batch dimension dropped).
struct Out {
  int classes, anchors;
  std::vector<float> v;
  Out(int c, int a) : classes(c), anchors(a), v(static_cast<size_t>((4 + c) * a), 0.0f) {}
  void set(int a, float cx, float cy, float w, float h, int cls, float score) {
    const auto at = [&](int row) -> float& { return v[static_cast<size_t>(row * anchors + a)]; };
    at(0) = cx; at(1) = cy; at(2) = w; at(3) = h;
    at(4 + cls) = score;
  }
};
}  // namespace

TEST(Postprocess, KeepsBestClassAboveThresholdStrictly) {
  Out o(3, 4);
  o.set(0, 100, 100, 20, 40, 2, 0.9f);
  o.set(1, 300, 300, 10, 10, 0, 0.25f);   // exactly conf: dropped (strict, as Ultralytics)
  o.set(2, 500, 500, 10, 10, 1, 0.1f);
  auto d = postprocess(o.v.data(), 4 + 3, 4, {});
  ASSERT_EQ(d.size(), 1u);
  EXPECT_EQ(d[0].cls, 2);
  EXPECT_FLOAT_EQ(d[0].x0, 90);
  EXPECT_FLOAT_EQ(d[0].y1, 120);
}

TEST(Postprocess, NmsIsPerClass) {
  Out o(2, 3);
  o.set(0, 100, 100, 50, 50, 0, 0.9f);
  o.set(1, 102, 100, 50, 50, 0, 0.8f);   // same class, IoU ~0.92 > 0.7: suppressed
  o.set(2, 102, 100, 50, 50, 1, 0.8f);   // other class at the same place: kept
  auto d = postprocess(o.v.data(), 6, 3, {});
  ASSERT_EQ(d.size(), 2u);
  EXPECT_EQ(d[0].cls, 0);
  EXPECT_EQ(d[1].cls, 1);
}

TEST(Postprocess, MaxDetCapsOutputInScoreOrder) {
  Out o(1, 5);
  for (int a = 0; a < 5; ++a) o.set(a, 100.0f * static_cast<float>(a + 1), 100, 10, 10, 0, 0.3f + 0.1f * static_cast<float>(a));
  auto d = postprocess(o.v.data(), 5, 5, {.conf = 0.25f, .iou = 0.7f, .max_det = 2});
  ASSERT_EQ(d.size(), 2u);
  EXPECT_FLOAT_EQ(d[0].score, 0.7f);
  EXPECT_FLOAT_EQ(d[1].score, 0.6f);
}

TEST(Postprocess, IouKnownValues) {
  Detection a{0, 1, 0, 0, 10, 10}, b{0, 1, 5, 0, 15, 10}, c{0, 1, 20, 20, 30, 30};
  EXPECT_FLOAT_EQ(iou(a, b), 50.0f / 150.0f);
  EXPECT_FLOAT_EQ(iou(a, c), 0.0f);
  EXPECT_FLOAT_EQ(iou(a, a), 1.0f);
}

TEST(Letterbox, GeometryMatchesPythonLetterbox) {
  // ml/winnow_ml/quantize.py: 1280x720 -> 640x360 at y offset 140.
  auto lb = Letterbox::fit(1280, 720, 640);
  EXPECT_EQ(lb.new_w, 640);
  EXPECT_EQ(lb.new_h, 360);
  EXPECT_EQ(lb.pad_x, 0);
  EXPECT_EQ(lb.pad_y, 140);
  EXPECT_DOUBLE_EQ(lb.to_src_y(140), 0.0);
  EXPECT_DOUBLE_EQ(lb.to_src_x(320), 640.0);
}

TEST(Letterbox, ToSourceMapsAndClips) {
  auto lb = Letterbox::fit(1280, 720, 640);
  std::vector<Detection> d{{0, 1, -10, 130, 320, 500}};
  to_source(d, lb, 1280, 720);
  EXPECT_FLOAT_EQ(d[0].x0, 0);       // clipped
  EXPECT_FLOAT_EQ(d[0].y0, 0);       // 130 is inside the top padding: clipped to 0
  EXPECT_FLOAT_EQ(d[0].x1, 640);
  EXPECT_FLOAT_EQ(d[0].y1, 720);     // (500 - 140) * 2 = 720
}

TEST(Names, ParsesUltralyticsMetadata) {
  auto n = parse_names("{0: 'pedestrian', 1: 'rider', 2: 'two_wheeler'}");
  EXPECT_EQ(n, (std::vector<std::string>{"pedestrian", "rider", "two_wheeler"}));
  EXPECT_THROW(parse_names("{0: 'a', 2: 'c'}"), std::invalid_argument);
}
