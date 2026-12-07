#include <gtest/gtest.h>

#include "winnow/stage0.hpp"

using namespace winnow;

namespace {
PacketInfo pkt(double t, int size, bool key) {
  PacketInfo p;
  p.pts_s = t;
  p.size = size;
  p.keyframe = key;
  return p;
}
Gop gop_with(int64_t inter) {
  Gop g;
  g.inter_bytes = inter;
  return g;
}
}  // namespace

TEST(GopAssembler, GroupsPacketsFromKeyframeToKeyframe) {
  GopAssembler a;
  EXPECT_FALSE(a.push(pkt(-0.1, 50, false)));      // before the first keyframe: dropped
  EXPECT_FALSE(a.push(pkt(0.0, 1000, true)));
  EXPECT_FALSE(a.push(pkt(0.5, 100, false)));
  auto g0 = a.push(pkt(1.0, 900, true));
  ASSERT_TRUE(g0);
  EXPECT_EQ(g0->index, 0);
  EXPECT_EQ(g0->packets.size(), 2u);
  EXPECT_EQ(g0->key_bytes, 1000);
  EXPECT_EQ(g0->inter_bytes, 100);
  EXPECT_DOUBLE_EQ(g0->start_s, 0.0);
  EXPECT_DOUBLE_EQ(g0->end_s, 0.5);
  auto g1 = a.finish();
  ASSERT_TRUE(g1);
  EXPECT_EQ(g1->index, 1);
  EXPECT_EQ(g1->key_bytes, 900);
  EXPECT_FALSE(a.finish());
}

TEST(Stage0, DisabledDecodesEverything) {
  Stage0Gate gate({.enabled = false});
  for (int i = 0; i < 20; ++i) EXPECT_TRUE(gate.decide(gop_with(100)).decode);
}

TEST(Stage0, WarmupThenSkipsQuietGopsUpToMaxSkip) {
  Stage0Gate gate({.enabled = true, .window = 10, .warmup = 3, .activity_hi = 1.3, .max_skip = 2});
  std::vector<std::string> reasons;
  for (int i = 0; i < 9; ++i) reasons.push_back(gate.decide(gop_with(1000)).reason);
  EXPECT_EQ(reasons, (std::vector<std::string>{"warmup", "warmup", "warmup", "skip", "skip", "max_skip", "skip",
                                               "skip", "max_skip"}));
}

TEST(Stage0, ActivityAboveBaselineDecodes) {
  Stage0Gate gate({.enabled = true, .window = 10, .warmup = 3, .activity_hi = 1.3, .max_skip = 100});
  for (int i = 0; i < 5; ++i) gate.decide(gop_with(1000));
  auto quiet = gate.decide(gop_with(1200));
  EXPECT_FALSE(quiet.decode);
  EXPECT_NEAR(quiet.activity, 1.2, 1e-9);
  auto busy = gate.decide(gop_with(1300));
  EXPECT_TRUE(busy.decode);
  EXPECT_EQ(busy.reason, "activity");
}

TEST(Stage0, StoppedVehicleNeedsMoreChangeAndSkipsLonger) {
  Stage0Gate gate({.enabled = true, .window = 10, .warmup = 3, .activity_hi = 1.3, .max_skip = 2, .stopped_mps = 1.0,
                   .activity_hi_stopped = 1.6, .max_skip_stopped = 4});
  for (int i = 0; i < 3; ++i) gate.decide(gop_with(1000));
  EXPECT_FALSE(gate.decide(gop_with(1400), 0.0).decode);  // 1.4x: enough when moving, not when stopped
  EXPECT_TRUE(gate.decide(gop_with(1400), 10.0).decode);
  int skips = 0;
  while (!gate.decide(gop_with(1000), 0.0).decode) ++skips;
  EXPECT_EQ(skips, 4);
}

TEST(Stage0, BaselineIsTheRollingMedian) {
  Stage0Gate gate({.enabled = true, .window = 3, .warmup = 0});
  for (int v : {100, 900, 200, 300}) gate.decide(gop_with(v));
  EXPECT_DOUBLE_EQ(gate.baseline(), 300.0);  // window keeps 900, 200, 300
}
