#include <gtest/gtest.h>

#include <cmath>

#include "winnow/scheduler.hpp"

using namespace winnow;

namespace {
constexpr int64_t MiB = 1 << 20;

SchedulerConfig cfg100() {
  SchedulerConfig c;
  c.budget_bytes = 100 * MiB;
  c.day_s = 1000;
  c.reserve = 0.1;
  c.density_lo = 0.01;
  c.density_hi = 0.2;
  return c;
}
}  // namespace

TEST(Scheduler, ThresholdIsFlatThenRisesToTheUpperBound) {
  UploadScheduler s(cfg100());
  const double z0 = 1.0 / (1.0 + std::log(0.2 / 0.01));
  EXPECT_DOUBLE_EQ(s.psi(0), 0.01);
  EXPECT_DOUBLE_EQ(s.psi(z0), 0.01);
  EXPECT_NEAR(s.psi(z0 + 1e-9), 0.01, 1e-9);  // continuous at z0
  EXPECT_NEAR(s.psi(1.0), 0.2, 1e-12);
  EXPECT_GT(s.psi(0.8), s.psi(0.6));
}

TEST(Scheduler, AdmitsWhileTheBudgetIsEmptyAndGetsPickierAsItFills) {
  UploadScheduler s(cfg100());
  // Low-density clips (0.4 per 10 MiB = 0.04/MiB) fill the budget up to where the threshold passes 0.04.
  int admitted = 0;
  for (int i = 0; i < 20; ++i)
    admitted += s.offer({.id = i, .value = 0.4, .bytes = 10 * MiB}, 0).admitted;
  EXPECT_GE(admitted, 3);
  EXPECT_LT(admitted, 9);  // never into the reserve (90 MiB of normal budget)
  // A dense clip is still admitted where weak ones no longer are.
  EXPECT_FALSE(s.offer({.id = 100, .value = 0.4, .bytes = 10 * MiB}, 0).admitted);
  EXPECT_TRUE(s.offer({.id = 101, .value = 0.79, .bytes = 5 * MiB}, 0).admitted);
}

TEST(Scheduler, SevereClipsUseTheReserveAndGoFirst) {
  UploadScheduler s(cfg100());
  for (int i = 0; i < 8; ++i) s.offer({.id = i, .value = 0.79, .bytes = 10 * MiB}, 0);
  const int64_t before = s.committed();
  EXPECT_FALSE(s.offer({.id = 50, .value = 0.79, .bytes = 10 * MiB}, 0).admitted);  // no normal room
  auto a = s.offer({.id = 51, .value = 0.5, .bytes = 10 * MiB, .button = true}, 0);
  EXPECT_TRUE(a.admitted && a.severe);
  EXPECT_STREQ(a.reason, "severe");
  EXPECT_GT(s.committed(), before);
  EXPECT_EQ(s.next(), 51);
  auto b = s.offer({.id = 52, .value = 0.85, .bytes = 1 * MiB}, 0);  // severe by risk
  EXPECT_TRUE(b.severe && b.admitted);
  EXPECT_EQ(s.next(), 51);  // severe clips in arrival order
  s.on_done(51);
  EXPECT_EQ(s.next(), 52);
  // A severe clip that doesn't fit even with the reserve is refused.
  EXPECT_STREQ(s.offer({.id = 53, .value = 0.9, .bytes = 50 * MiB}, 0).reason, "no_room");
}

TEST(Scheduler, NormalClipsGoByDensity) {
  UploadScheduler s(cfg100());
  s.offer({.id = 1, .value = 0.5, .bytes = 10 * MiB}, 0);
  s.offer({.id = 2, .value = 0.5, .bytes = 5 * MiB}, 0);
  s.offer({.id = 3, .value = 0.4, .bytes = 5 * MiB}, 0);
  EXPECT_EQ(s.next(), 2);
  s.on_done(2);
  EXPECT_EQ(s.next(), 3);
  s.on_done(3);
  EXPECT_EQ(s.next(), 1);
  s.on_done(1);
  EXPECT_FALSE(s.next().has_value());
}

TEST(Scheduler, BehindScheduleLowersTheThreshold) {
  // Commit about 60% of the normal budget, then offer the same clip early and late in the day.
  auto fill = [](UploadScheduler& s) {
    for (int i = 0; i < 5; ++i) s.offer({.id = i, .value = 1.0, .bytes = 10 * MiB}, 0);
  };
  UploadScheduler early(cfg100()), late(cfg100());
  fill(early);
  fill(late);
  const auto a = early.offer({.id = 9, .value = 0.5, .bytes = 10 * MiB}, 0);
  const auto b = late.offer({.id = 9, .value = 0.5, .bytes = 10 * MiB}, 900);
  EXPECT_LT(b.threshold, a.threshold);
  EXPECT_GE(b.threshold, 0.01);
}

TEST(Scheduler, HardCapAndDayReset) {
  UploadScheduler s(cfg100());
  EXPECT_TRUE(s.may_send(100 * MiB));
  EXPECT_FALSE(s.may_send(100 * MiB + 1));
  s.offer({.id = 1, .value = 1, .bytes = 20 * MiB}, 0);
  s.on_sent(1, 99 * MiB, 10 * MiB);
  EXPECT_TRUE(s.may_send(1 * MiB));
  EXPECT_FALSE(s.may_send(1 * MiB + 1));
  // The unfinished clip carries over and counts against the new day.
  s.new_day(5000);
  EXPECT_EQ(s.sent_today(), 0);
  EXPECT_EQ(s.committed(), s.wire_estimate(10 * MiB));
  EXPECT_EQ(s.next(), 1);
}

TEST(Scheduler, WireEstimateBoundsChunkHeaders) {
  SchedulerConfig c = cfg100();
  c.chunk_bytes = 1000;
  c.request_overhead = 10;
  UploadScheduler s(c);
  EXPECT_EQ(s.wire_estimate(0), 0);
  EXPECT_EQ(s.wire_estimate(1000), 1000 + 3 * 10);
  EXPECT_EQ(s.wire_estimate(1001), 1001 + 4 * 10);
}

TEST(Scheduler, RejectsBadConfig) {
  SchedulerConfig c = cfg100();
  c.density_hi = c.density_lo;
  EXPECT_THROW(UploadScheduler{c}, std::invalid_argument);
  c = cfg100();
  c.reserve = 1;
  EXPECT_THROW(UploadScheduler{c}, std::invalid_argument);
}
