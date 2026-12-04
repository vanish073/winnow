#include <gtest/gtest.h>

#include <chrono>
#include <vector>

#include "winnow/replay_clock.hpp"

using winnow::ReplayClock;
using namespace std::chrono_literals;

namespace {
struct FakeTime {
  ReplayClock::Clock::time_point t{};
  std::vector<ReplayClock::Clock::time_point> sleeps;
  ReplayClock make(double speed) {
    return ReplayClock(speed, [this] { return t; }, [this](ReplayClock::Clock::time_point until) {
      sleeps.push_back(until);
      t = until;
    });
  }
};
}  // namespace

TEST(ReplayClock, RealTimeSleepsUntilMediaTimeIsDue) {
  FakeTime ft;
  auto clock = ft.make(1.0);
  clock.start();
  clock.wait_until(0.5);
  ASSERT_EQ(ft.sleeps.size(), 1u);
  EXPECT_EQ(ft.sleeps[0] - ReplayClock::Clock::time_point{}, std::chrono::duration_cast<ReplayClock::Clock::duration>(500ms));
  EXPECT_NEAR(clock.lag(0.5), 0.0, 1e-9);
}

TEST(ReplayClock, LateFramesDontSleepAndReportLag) {
  FakeTime ft;
  auto clock = ft.make(1.0);
  clock.start();
  ft.t += 2s;                // processing fell behind
  clock.wait_until(1.0);
  EXPECT_TRUE(ft.sleeps.empty());
  EXPECT_NEAR(clock.lag(1.0), 1.0, 1e-9);
}

TEST(ReplayClock, DoubleSpeedHalvesTheWait) {
  FakeTime ft;
  auto clock = ft.make(2.0);
  clock.start();
  clock.wait_until(1.0);
  EXPECT_NEAR(std::chrono::duration<double>(ft.t - ReplayClock::Clock::time_point{}).count(), 0.5, 1e-9);
}

TEST(ReplayClock, AsFastAsPossibleNeverSleeps) {
  FakeTime ft;
  auto clock = ft.make(0.0);
  clock.start();
  clock.wait_until(100.0);
  EXPECT_TRUE(ft.sleeps.empty());
  EXPECT_FALSE(clock.realtime());
  EXPECT_EQ(clock.lag(100.0), 0.0);
}
