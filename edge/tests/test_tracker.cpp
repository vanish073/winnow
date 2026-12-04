#include <gtest/gtest.h>

#include <map>

#include "winnow/tracker.hpp"

using namespace winnow;

namespace {
const std::vector<std::string> kNames = {"pedestrian", "rider", "car", "bus", "truck", "two_wheeler",
                                         "bicycle", "autorickshaw", "animal"};
constexpr int kPed = 0, kCar = 2, kTruck = 4;
Detection det(int cls, float score, double cx, double cy, double w, double h) {
  return Detection{cls, score, static_cast<float>(cx - w / 2), static_cast<float>(cy - h / 2),
                   static_cast<float>(cx + w / 2), static_cast<float>(cy + h / 2)};
}
Tracker make(TrackerConfig cfg = {}) { return Tracker(cfg, class_families(kNames)); }
std::map<int, TrackState> by_id(const std::vector<TrackState>& v) {
  std::map<int, TrackState> m;
  for (const auto& s : v) m[s.id] = s;
  return m;
}
}  // namespace

TEST(Tracker, ConfirmsAfterMinHitsAndKeepsTheId) {
  TrackerConfig cfg;
  cfg.min_hits = 3;
  auto tr = make(cfg);
  for (int k = 0; k < 5; ++k) {
    const auto& out = tr.update(0.2 * k, {det(kCar, 0.9f, 100 + 10 * k, 300, 80, 60)});
    ASSERT_EQ(out.size(), 1u);
    EXPECT_EQ(out[0].id, 1);
    EXPECT_EQ(out[0].confirmed, k >= 2);
  }
  EXPECT_EQ(tr.tracks_started(), 1);
}

TEST(Tracker, TentativeTrackDiesOnFirstMiss) {
  auto tr = make();
  tr.update(0.0, {det(kCar, 0.9f, 100, 300, 80, 60)});
  EXPECT_TRUE(tr.update(0.2, {}).empty());
}

TEST(Tracker, ConfirmedTrackCoastsThroughMissesThenDies) {
  TrackerConfig cfg;
  cfg.max_misses = 2;
  auto tr = make(cfg);
  double t = 0;
  for (int k = 0; k < 4; ++k, t += 0.2) tr.update(t, {det(kCar, 0.9f, 100 + 10 * k, 300, 80, 60)});
  EXPECT_EQ(tr.update(t, {}).size(), 1u);       // miss 1
  EXPECT_EQ(tr.update(t + 0.2, {}).size(), 1u); // miss 2
  EXPECT_TRUE(tr.update(t + 0.4, {}).empty());  // miss 3 > max_misses
}

TEST(Tracker, StageZeroGapKeepsIdentityWhenTheObjectIsWherePredicted) {
  auto tr = make();
  double t = 0;
  for (int k = 0; k < 5; ++k, t = 0.2 * k) tr.update(t, {det(kCar, 0.9f, 100 + 50 * t, 300, 80, 60)});
  // No frames for 2 s (two skipped GOPs): time passes, misses don't. The car kept moving at 50 px/s.
  const double t2 = 0.8 + 2.2;
  const auto& out = tr.update(t2, {det(kCar, 0.9f, 100 + 50 * t2, 300, 80, 60)});
  ASSERT_EQ(out.size(), 1u);
  EXPECT_EQ(out[0].id, 1);
  EXPECT_TRUE(out[0].matched_now);
}

TEST(Tracker, GapLongerThanMaxCoastEndsTheTrack) {
  auto tr = make();
  for (int k = 0; k < 4; ++k) tr.update(0.2 * k, {det(kCar, 0.9f, 100, 300, 80, 60)});
  const auto& out = tr.update(0.6 + 3.5, {det(kCar, 0.9f, 100, 300, 80, 60)});
  ASSERT_EQ(out.size(), 1u);
  EXPECT_EQ(out[0].id, 2);  // new track
}

TEST(Tracker, CrossingObjectsKeepTheirIds) {
  // Two pedestrians walking towards each other along the same line; they overlap mid-way.
  auto tr = make();
  std::map<int, double> first_x;
  for (int k = 0; k <= 20; ++k) {
    const double t = 0.1 * k;
    const auto& out = tr.update(t, {det(kPed, 0.8f, 200 + 100 * t, 300, 40, 100),
                                    det(kPed, 0.8f, 400 - 100 * t, 302, 40, 100)});
    if (k == 3)
      for (const auto& s : out) first_x[s.id] = (s.box[0] + s.box[2]) / 2;
    if (k == 20) {
      ASSERT_EQ(out.size(), 2u);
      for (const auto& s : out) {
        const double x = (s.box[0] + s.box[2]) / 2;
        // The track that started on the left must now be on the right, and vice versa.
        EXPECT_EQ(first_x[s.id] < 300, x > 300) << "id " << s.id << " swapped";
      }
    }
  }
  EXPECT_EQ(tr.tracks_started(), 2);
}

TEST(Tracker, NoMatchingAcrossClassFamilies) {
  auto tr = make();
  for (int k = 0; k < 3; ++k) tr.update(0.2 * k, {det(kCar, 0.9f, 100, 300, 80, 80)});
  const auto out = by_id(tr.update(0.6, {det(kPed, 0.9f, 100, 300, 80, 80)}));
  ASSERT_EQ(out.size(), 2u);
  EXPECT_FALSE(out.at(1).matched_now);  // the car track coasts
  EXPECT_EQ(out.at(2).cls, kPed);       // the pedestrian starts its own track
}

TEST(Tracker, ClassIsTheScoreWeightedVoteWithinAFamily) {
  auto tr = make();
  tr.update(0.0, {det(kTruck, 0.5f, 100, 300, 80, 80)});
  tr.update(0.2, {det(kCar, 0.9f, 100, 300, 80, 80)});
  const auto& out = tr.update(0.4, {det(kCar, 0.8f, 100, 300, 80, 80)});
  ASSERT_EQ(out.size(), 1u);
  EXPECT_EQ(out[0].cls, kCar);
}

TEST(Tracker, LowScoreDetectionsExtendButDontStartTracks) {
  auto tr = make();
  EXPECT_TRUE(tr.update(0.0, {det(kCar, 0.3f, 100, 300, 80, 80)}).empty());
  tr.update(0.2, {det(kCar, 0.9f, 100, 300, 80, 80)});
  const auto& out = tr.update(0.4, {det(kCar, 0.3f, 101, 300, 80, 80)});
  ASSERT_EQ(out.size(), 1u);
  EXPECT_TRUE(out[0].matched_now);
}

TEST(Tracker, RejectsTimeGoingBackwards) {
  auto tr = make();
  tr.update(1.0, {});
  EXPECT_THROW(tr.update(0.5, {}), std::invalid_argument);
}

TEST(Tracker, SameVehicleDetectedAsCarAndTruckMakesOneTrack) {
  auto tr = make();
  for (int k = 0; k < 6; ++k) {
    const double x = 100 + 10 * k;
    tr.update(0.1 * k, {det(kCar, 0.8f, x, 300, 80, 60), det(kTruck, 0.6f, x + 2, 301, 82, 60)});
  }
  EXPECT_EQ(tr.tracks_started(), 1);
  ASSERT_EQ(tr.tracks().size(), 1u);
  EXPECT_EQ(tr.tracks()[0].cls, kCar);
}

TEST(Tracker, FamilyNmsKeepsDifferentFamiliesAndSeparateObjects) {
  auto tr = make();
  // A rider on a two-wheeler overlaps it heavily but is a different family: both are kept.
  // Two cars side by side (IoU 0) are both kept.
  const auto& out = tr.update(0.0, {det(kPed + 1, 0.9f, 300, 280, 40, 90), det(5, 0.9f, 300, 300, 50, 70),
                                    det(kCar, 0.9f, 500, 300, 80, 60), det(kCar, 0.9f, 600, 300, 80, 60)});
  EXPECT_EQ(out.size(), 4u);
}

TEST(Tracker, PeopleNmsIsSeparateFromVehicles) {
  TrackerConfig cfg;
  cfg.family_nms_iou = 0.5f;
  cfg.people_nms_iou = 1.1f;  // off for people
  auto tr = make(cfg);
  // Two people side by side overlapping at IoU ~0.6 are both kept; two car boxes at IoU ~0.6 merge.
  const auto& out = tr.update(0.0, {det(kPed, 0.9f, 300, 300, 40, 100), det(kPed, 0.8f, 310, 300, 40, 100),
                                    det(kCar, 0.9f, 600, 300, 80, 60), det(kCar, 0.8f, 620, 300, 80, 60)});
  int people = 0, cars = 0;
  for (const auto& s : out) (s.cls == kPed ? people : cars)++;
  EXPECT_EQ(people, 2);
  EXPECT_EQ(cars, 1);
}

TEST(Tracker, FastLateralMoverKeepsItsIdFromBirth) {
  // A 50 px wide car moving 40 px (0.8 box lengths) per frame: consecutive boxes overlap at IoU ~0.1,
  // below the IoU gate. Without the centre fallback a new track would start every frame.
  TrackerConfig cfg;
  cfg.center_gate = 1.0f;
  auto tr = make(cfg);
  for (int k = 0; k < 10; ++k) tr.update(0.1 * k, {det(kCar, 0.9f, 1000 - 40 * k, 200, 50, 30)});
  EXPECT_EQ(tr.tracks_started(), 1);
}

TEST(Tracker, CentreFallbackDoesNotJoinDifferentSizesOrFarObjects) {
  TrackerConfig cfg;
  cfg.min_hits = 1;
  auto tr = make(cfg);
  tr.update(0.0, {det(kCar, 0.9f, 500, 300, 50, 30)});
  // Same place but 3x the size: a different object, not a match.
  tr.update(0.1, {det(kCar, 0.9f, 520, 300, 150, 90)});
  // Far away (beyond one box scale): not a match either.
  tr.update(0.2, {det(kCar, 0.9f, 900, 300, 50, 30)});
  EXPECT_EQ(tr.tracks_started(), 3);
}

TEST(Tracker, OverlapIsPreferredOverCentreFallback) {
  TrackerConfig cfg;
  cfg.min_hits = 1;
  auto tr = make(cfg);
  tr.update(0.0, {det(kCar, 0.9f, 500, 300, 60, 40)});
  // Two candidates: at x 510 overlapping (IoU ~0.71), at x 545 only within the centre gate (IoU ~0.14).
  // The overlapping one wins; the other starts a new track.
  const auto& out = tr.update(0.1, {det(kCar, 0.9f, 545, 300, 60, 40), det(kCar, 0.9f, 510, 300, 60, 40)});
  bool found = false;
  for (const auto& s : out) {
    if (s.id != 1) continue;
    found = true;
    EXPECT_NEAR((s.box[0] + s.box[2]) / 2, 510, 6);
  }
  EXPECT_TRUE(found);
}

TEST(Tracker, ReportsDetectionBoxWhenMatchedAndFilteredBoxWhenCoasting) {
  auto tr = make();
  for (int k = 0; k < 4; ++k) tr.update(0.1 * k, {det(kCar, 0.9f, 100 + 30 * k, 300, 60, 40)});
  const auto matched = tr.tracks()[0];
  EXPECT_NEAR(matched.box[0], 100 + 30 * 3 - 30, 1e-4);  // exactly the detection
  const auto& coast = tr.update(0.4, {});
  ASSERT_EQ(coast.size(), 1u);
  EXPECT_GT(coast[0].box[0], matched.box[0] + 10);  // predicted forward by the filter
  TrackerConfig f;
  f.report_detection = false;
  auto tf = make(f);
  for (int k = 0; k < 4; ++k) tf.update(0.1 * k, {det(kCar, 0.9f, 100 + 30 * k, 300, 60, 40)});
  EXPECT_NE(tf.tracks()[0].box[0], matched.box[0]);  // Kalman estimate, not the raw detection
}
