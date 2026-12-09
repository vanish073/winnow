// Where and when a clip was recorded (docs/SEARCH.md section 1).
#include <gtest/gtest.h>

#include <cmath>
#include <filesystem>
#include <fstream>

#include "winnow/geo.hpp"

using namespace winnow;
namespace fs = std::filesystem;

namespace {
GpsLog three_fixes(bool illustrative = false) {
  return GpsLog({{0, 12.90, 77.60}, {2, 12.92, 77.64}, {10, 13.00, 77.70}}, illustrative);
}
}  // namespace

TEST(GpsLog, InterpolatesBetweenTheTwoFixesAroundT) {
  const GpsLog g = three_fixes();
  auto p = g.at(1.0);
  ASSERT_TRUE(p);
  EXPECT_NEAR(p->lat, 12.91, 1e-12);
  EXPECT_NEAR(p->lon, 77.62, 1e-12);
  p = g.at(2.0);  // exactly on a fix
  ASSERT_TRUE(p);
  EXPECT_DOUBLE_EQ(p->lat, 12.92);
  p = g.at(0.0);
  ASSERT_TRUE(p);
  EXPECT_DOUBLE_EQ(p->lon, 77.60);
}

TEST(GpsLog, NeverExtrapolatesOrBridgesAGapOverFiveSeconds) {
  const GpsLog g = three_fixes();
  EXPECT_FALSE(g.at(-0.01));
  EXPECT_FALSE(g.at(10.01));
  EXPECT_FALSE(g.at(5.0));  // fixes at 2 and 10 are 8 s apart
  EXPECT_FALSE(GpsLog().at(1.0));
  // A gap of exactly 5 s is bridged.
  EXPECT_TRUE(GpsLog({{0, 1, 1}, {5, 2, 2}}).at(2.5));
}

TEST(GpsLog, RefusesUnsortedOrImpossibleFixes) {
  EXPECT_THROW(GpsLog({{0, 1, 1}, {0, 1, 1}}), std::invalid_argument);
  EXPECT_THROW(GpsLog({{1, 1, 1}, {0, 1, 1}}), std::invalid_argument);
  EXPECT_THROW(GpsLog({{0, 91, 1}}), std::invalid_argument);
  EXPECT_THROW(GpsLog({{0, 1, -181}}), std::invalid_argument);
  EXPECT_THROW(GpsLog({{0, std::nan(""), 1}}), std::invalid_argument);
}

TEST(GpsLog, LoadsTheCsvWithItsHeader) {
  const fs::path p = fs::temp_directory_path() / "winnow_edge_tests" / "gps.csv";
  fs::create_directories(p.parent_path());
  std::ofstream(p) << "t,lat,lon\n0,12.9,77.6\n# comment\n1.5,12.95,77.65\n";
  const GpsLog g = GpsLog::load(p.string(), true);
  EXPECT_TRUE(g.illustrative());
  ASSERT_TRUE(g.at(0.75));
  EXPECT_NEAR(g.at(0.75)->lat, 12.925, 1e-12);
  std::ofstream(p) << "t,lat,lon\n0;12.9;77.6\n";
  EXPECT_THROW(GpsLog::load(p.string()), std::invalid_argument);
}

TEST(WallTime, ParsesOffsetsAndFormatsInTheSameOffset) {
  const WallTime t = WallTime::parse("2026-11-20T08:15:00+05:30");
  EXPECT_EQ(t.offset_min, 330);
  EXPECT_EQ(t.unix_ms, 1795142700000LL);  // 2026-11-20T02:45:00Z (checked with Python datetime)
  EXPECT_EQ(t.format(), "2026-11-20T08:15:00.000+05:30");
  EXPECT_EQ(WallTime::parse("2026-11-20T02:45:00Z").unix_ms, t.unix_ms);
  EXPECT_EQ(WallTime::parse("2026-11-19T21:45:00-05:00").unix_ms, t.unix_ms);
  EXPECT_EQ(WallTime::parse("2026-11-20T08:15:00.25+05:30").format(), "2026-11-20T08:15:00.250+05:30");
}

TEST(WallTime, AddsSecondsAcrossMidnightAndYearEnd) {
  EXPECT_EQ(WallTime::parse("2026-12-31T23:59:50+05:30").plus_seconds(15.5).format(), "2027-01-01T00:00:05.500+05:30");
  // Midnight in the local offset is not midnight in UTC.
  EXPECT_EQ(WallTime::parse("2026-11-20T05:29:59-04:00").plus_seconds(1).format(), "2026-11-20T05:30:00.000-04:00");
  EXPECT_EQ(WallTime::parse("2028-02-28T23:00:00Z").plus_seconds(3600).format(), "2028-02-29T00:00:00.000+00:00");
  EXPECT_EQ(WallTime::parse("1969-12-31T23:59:59Z").plus_seconds(0.5).format(), "1969-12-31T23:59:59.500+00:00");
}

TEST(WallTime, RefusesTimesWithoutAnOffsetOrImpossibleDates) {
  for (const char* bad : {"2026-11-20T08:15:00", "2026-11-20 08:15:00Z", "2026-02-29T00:00:00Z", "2026-13-01T00:00:00Z",
                          "2026-11-20T24:00:00Z", "2026-11-20T08:15:00+5:30", "2026-11-20T08:15:00.Z", "garbage"}) {
    EXPECT_THROW(WallTime::parse(bad), std::invalid_argument) << bad;
  }
}

TEST(ClipPlace, AddsRecordedAtAndThePositionAtTheFirstTrigger) {
  const auto t0 = WallTime::parse("2026-11-20T08:15:00+05:30");
  EXPECT_EQ(clip_place_json(100, 121, {1.0, 9.0}, three_fixes(), t0),
            ",\"recorded_at\":\"2026-11-20T08:16:40.000+05:30\",\"location\":{\"lat\":12.9100000,\"lon\":77.6200000},"
            "\"location_source\":\"gps\"");
  // No trigger: the midpoint (5 s here, inside an 8 s gap: no position).
  EXPECT_EQ(clip_place_json(0, 10, {}, three_fixes(true), std::nullopt), "");
  EXPECT_EQ(clip_place_json(0, 2, {}, three_fixes(true), std::nullopt),
            ",\"location\":{\"lat\":12.9100000,\"lon\":77.6200000},\"location_source\":\"illustrative\"");
  EXPECT_EQ(clip_place_json(0, 2, {}, GpsLog(), std::nullopt), "");
}
