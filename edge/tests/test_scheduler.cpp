#include <gtest/gtest.h>

#include <cmath>
#include <stdexcept>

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

namespace {
// The S11 shakedown (bug 61): 25 MiB a day, 10% reserve, normal clips that fill the normal budget,
// then a severe clip of one blurred 21 s clip (10.5 MB).
constexpr int64_t kClip = 10'500'000;

UploadScheduler shakedown(int64_t reserve_min) {
  SchedulerConfig c = cfg100();
  c.budget_bytes = 25 * MiB;
  c.reserve_min_bytes = reserve_min;
  UploadScheduler s(c);
  for (int i = 0; i < 10; ++i) s.offer({.id = i, .value = 0.79, .bytes = 4 * MiB}, 0);
  return s;
}
}  // namespace

TEST(Scheduler, ReserveIsTheLargerOfTheFractionAndTheMinimumCappedAtTheBudget) {
  SchedulerConfig c = cfg100();
  EXPECT_EQ(c.reserve_min_bytes, 12 * MiB);  // the default (docs/UPLOAD.md section 6)
  EXPECT_EQ(UploadScheduler(c).reserve_bytes(), 12 * MiB);  // 10% of 100 MiB is 10 MiB: the minimum wins
  c.budget_bytes = 500 * MiB;
  EXPECT_EQ(UploadScheduler(c).reserve_bytes(), 50 * MiB);  // 10% wins
  c.budget_bytes = 8 * MiB;
  EXPECT_EQ(UploadScheduler(c).reserve_bytes(), 8 * MiB);  // never more than the budget
  c.reserve_min_bytes = 0;
  c.budget_bytes = 25 * MiB;
  EXPECT_EQ(UploadScheduler(c).reserve_bytes(), static_cast<int64_t>(0.1 * 25 * MiB));  // the old rule
  c.reserve_min_bytes = -1;
  EXPECT_THROW(UploadScheduler{c}, std::invalid_argument);
}

TEST(Scheduler, OldReserveRefusedASevereClipAtSmallBudgets) {
  // Reproduces bug 61: with only the 10% reserve (2.5 MiB), normal clips leave no room for one clip.
  UploadScheduler s = shakedown(0);
  const Admission a = s.offer({.id = 50, .value = 0.86, .bytes = kClip}, 0);
  EXPECT_TRUE(a.severe);
  EXPECT_FALSE(a.admitted);
  EXPECT_STREQ(a.reason, "no_room");
}

TEST(Scheduler, ReserveOfOneClipKeepsRoomForASevereClip) {
  UploadScheduler s = shakedown(12 * MiB);
  EXPECT_LE(s.committed(), 25 * MiB - 12 * MiB);  // normal clips stayed out of the reserve
  const Admission a = s.offer({.id = 50, .value = 0.86, .bytes = kClip}, 0);
  EXPECT_TRUE(a.severe && a.admitted);
  EXPECT_EQ(s.next(), 50);
}

TEST(Scheduler, NoNormalClipWhenTheReserveIsTheWholeBudget) {
  SchedulerConfig c = cfg100();
  c.budget_bytes = 8 * MiB;  // smaller than the 12 MiB minimum: all of it is reserve
  UploadScheduler s(c);
  const Admission n = s.offer({.id = 1, .value = 0.79, .bytes = 1 * MiB}, 0);
  EXPECT_FALSE(n.admitted);
  EXPECT_STREQ(n.reason, "no_room");
  EXPECT_TRUE(s.offer({.id = 2, .value = 0.9, .bytes = 1 * MiB}, 0).admitted);  // severe
}

TEST(Scheduler, CommittedSevereCountsOnlySevereClipsAndResetsEachDay) {
  UploadScheduler s(cfg100());
  s.offer({.id = 1, .value = 0.79, .bytes = 2 * MiB}, 0);                 // normal
  s.offer({.id = 2, .value = 0.5, .bytes = 3 * MiB, .button = true}, 0);  // severe
  EXPECT_EQ(s.committed_severe(), s.wire_estimate(3 * MiB));
  s.on_sent(1, 1 * MiB, 1 * MiB);
  EXPECT_EQ(s.committed_severe(), s.wire_estimate(3 * MiB));  // normal bytes don't count
  s.on_sent(2, 1 * MiB + 4096, 1 * MiB);
  EXPECT_EQ(s.committed_severe(), 1 * MiB + 4096 + s.wire_estimate(2 * MiB));
  s.on_done(2);
  EXPECT_EQ(s.committed_severe(), 1 * MiB + 4096);
  s.new_day(1000);
  EXPECT_EQ(s.committed_severe(), 0);
}
