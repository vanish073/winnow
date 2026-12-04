#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>

#include "winnow/speed_track.hpp"

using winnow::SpeedTrack;

TEST(SpeedTrack, LatestSampleWithinMaxAge) {
  SpeedTrack s({{0.0, 10.0}, {1.0, 5.0}, {10.0, 0.0}}, 2.0);
  EXPECT_EQ(s.at(-0.1), std::nullopt);    // before the first sample
  EXPECT_EQ(s.at(0.0), 10.0);
  EXPECT_EQ(s.at(2.9), 5.0);
  EXPECT_EQ(s.at(3.1), std::nullopt);     // 2.1 s old: stale
  EXPECT_EQ(s.at(10.5), 0.0);
}

TEST(SpeedTrack, RejectsBadSamples) {
  EXPECT_THROW(SpeedTrack({{1.0, 1.0}, {1.0, 2.0}}), std::invalid_argument);
  EXPECT_THROW(SpeedTrack({{0.0, -1.0}}), std::invalid_argument);
}

TEST(SpeedTrack, LoadsCsvWithHeaderAndComments) {
  const auto p = std::filesystem::temp_directory_path() / "winnow_speed.csv";
  std::ofstream(p) << "t_s,speed_mps\n# stopped at a light\n0,8.5\n1.5,0\n";
  auto s = SpeedTrack::load(p.string());
  EXPECT_EQ(s.size(), 2u);
  EXPECT_EQ(s.at(1.0), 8.5);
  EXPECT_EQ(s.at(2.0), 0.0);
  std::ofstream(p) << "0,1\nbroken\n";
  EXPECT_THROW(SpeedTrack::load(p.string()), std::invalid_argument);
}
