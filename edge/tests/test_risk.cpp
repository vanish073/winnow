// Risk rules: corridor geometry, hysteresis, TTC (Kalman and raw), each rule, event lifecycle.
#include <gtest/gtest.h>

#include <cmath>

#include "winnow/risk.hpp"
#include "winnow/tracker.hpp"

using namespace winnow;

namespace {
const std::vector<std::string> kNames = {"pedestrian", "rider", "car", "bus", "truck",
                                         "two_wheeler", "bicycle", "autorickshaw", "animal"};
constexpr int kW = 1000, kH = 500;
constexpr int kPed = 0, kRider = 1, kCar = 2, kTwoWheeler = 5, kAnimal = 8;

// A confirmed, matched track whose box has its bottom centre at (x, bottom) (normalised) and the
// given height (fraction of H) and width in pixels.
TrackState track(int id, int cls, double x, double bottom, double height, double width_px = 100) {
  TrackState s;
  s.id = id;
  s.cls = cls;
  s.confirmed = true;
  s.matched_now = true;
  s.hits = 10;
  const double cx = x * kW, y1 = bottom * kH, h = height * kH;
  s.box = {cx - width_px / 2, y1 - h, cx + width_px / 2, y1};
  s.scale = std::sqrt(width_px * h);
  s.meas_scale = s.scale;
  return s;
}

TrackState closing(int id, double ttc_s, double height = 0.3) {
  TrackState s = track(id, kCar, 0.5, 0.9, height);
  s.scale_rate = s.scale / ttc_s;
  return s;
}

// The rule tests use these fixed values (not the tuned defaults), so they keep testing the same
// geometry and formulas when the defaults are re-tuned.
RiskConfig base_config() {
  RiskConfig c;
  c.corridor = Corridor{0.5, 0.5, 0.40, 0.03};
  c.ttc_safe = 4.0;
  c.ttc_critical = 1.0;
  c.ttc_min_height = 0.06;
  c.closing_full_height = 0;
  for (double& w : c.weight) w = 1;
  return c;
}

RiskConfig only(EventType t) {
  RiskConfig c = base_config();
  for (bool& e : c.enabled) e = false;
  c.enabled[static_cast<int>(t)] = true;
  return c;
}
}  // namespace

TEST(Corridor, LateralPositionIsZeroOnTheCentreLineAndOneOnTheEdges) {
  const Corridor c{0.5, 0.5, 0.40, 0.03};  // centre, horizon, half widths at the bottom and the horizon
  EXPECT_NEAR(*c.lateral(0.5, 1.0), 0.0, 1e-12);
  EXPECT_NEAR(*c.lateral(0.9, 1.0), 1.0, 1e-12);
  EXPECT_NEAR(*c.lateral(0.1, 1.0), -1.0, 1e-12);
  EXPECT_NEAR(*c.lateral(0.53, 0.5), 1.0, 1e-12);          // narrow at the horizon
  EXPECT_NEAR(*c.lateral(0.5 + 0.215, 0.75), 1.0, 1e-12);  // half width halfway: 0.03 + 0.37 / 2
  EXPECT_FALSE(c.lateral(0.5, 0.49).has_value());          // above the horizon
}

TEST(Risk, HysteresisNeedsEnterFramesAndEndsAfterExitFrames) {
  RiskEngine r(only(EventType::closing_fast), kNames, kW, kH);  // enter 0.2 x2, exit 0.1 x3
  const double d = (4.0 - 1.5) / 3.0;
  EXPECT_EQ(r.update(0.0, {closing(1, 1.5)}), 0.0);              // one frame above: not yet
  EXPECT_NEAR(r.update(0.2, {closing(1, 1.5)}), d, 1e-9);        // two frames: active
  EXPECT_NEAR(r.update(0.4, {closing(1, 3.8)}), d, 1e-9);        // danger 0.067 < exit: 1 of 3
  EXPECT_NEAR(r.update(0.6, {closing(1, 3.8)}), d, 1e-9);        // 2 of 3
  EXPECT_TRUE(r.take_finished().empty());
  EXPECT_EQ(r.update(0.8, {closing(1, 3.8)}), 0.0);              // 3 of 3: ended
  const auto ev = r.take_finished();
  ASSERT_EQ(ev.size(), 1u);
  EXPECT_EQ(ev[0].type, EventType::closing_fast);
  EXPECT_EQ(ev[0].track, 1);
  EXPECT_DOUBLE_EQ(ev[0].t_start, 0.0);
  EXPECT_DOUBLE_EQ(ev[0].t_end, 0.2);      // last frame at or above the exit level
  EXPECT_NEAR(ev[0].score, d, 1e-9);
}

TEST(Risk, DangerBetweenExitAndEnterKeepsTheCurrentState) {
  RiskEngine r(only(EventType::closing_fast), kNames, kW, kH);
  const double between = 4.0 - 0.15 * 3.0;  // danger 0.15: below enter (0.2), above exit (0.1)
  for (int k = 0; k < 5; ++k) EXPECT_EQ(r.update(0.2 * k, {closing(1, between)}), 0.0);  // never enters
  r.update(1.0, {closing(1, 2.0)});
  const double peak = r.update(1.2, {closing(1, 2.0)});
  EXPECT_GT(peak, 0.0);
  for (int k = 0; k < 5; ++k) EXPECT_EQ(r.update(1.4 + 0.2 * k, {closing(1, between)}), peak);  // stays active
}

TEST(Risk, ScoreIsTheRunningMaximumAndTheFrameRiskIsTheHighestActiveScore) {
  RiskEngine r(only(EventType::closing_fast), kNames, kW, kH);
  r.update(0.0, {closing(1, 3.0), closing(2, 1.0)});
  EXPECT_NEAR(r.update(0.2, {closing(1, 3.0), closing(2, 1.0)}), 1.0, 1e-9);
  EXPECT_NEAR(r.update(0.4, {closing(1, 2.0), closing(2, 2.5)}), 1.0, 1e-9);  // track 2's peak stays
}

TEST(Risk, TtcUsesTheKalmanRateOrTheRawFiniteDifference) {
  RiskConfig smooth = only(EventType::closing_fast);
  RiskConfig raw = smooth;
  raw.smooth_ttc = false;
  RiskEngine a(smooth, kNames, kW, kH), b(raw, kNames, kW, kH);
  // Measured scale 100 + 50 t; the Kalman rate is set to something else on purpose.
  for (int k = 0; k < 4; ++k) {
    const double t = 0.2 * k;
    TrackState s = track(1, kCar, 0.5, 0.9, 0.3);
    s.meas_scale = 100 + 50 * t;
    s.scale = 120;
    s.scale_rate = 30;
    a.update(t, {s});
    b.update(t, {s});
    EXPECT_NEAR(*a.ttc(s), 4.0, 1e-9);
    if (k == 0) {
      EXPECT_FALSE(b.ttc(s).has_value());  // needs a previous measurement
    } else {
      EXPECT_NEAR(*b.ttc(s), (100 + 50 * t) / 50.0, 1e-9);
    }
  }
}

TEST(Risk, ClosingFastIgnoresObjectsOutsideTheCorridorFarAwayOrReceding) {
  RiskEngine r(only(EventType::closing_fast), kNames, kW, kH);
  TrackState side = closing(1, 1.0);
  side = track(1, kCar, 0.95, 0.9, 0.3);       // lateral ~ +1.2
  side.scale_rate = side.scale;
  TrackState far = closing(2, 1.0, 0.03);       // shorter than ttc_min_height
  TrackState away = closing(3, 1.0);
  away.scale_rate = -away.scale;
  for (const auto& s : {side, far, away}) EXPECT_EQ(r.danger(s, std::nullopt)[0], 0.0);
  EXPECT_NEAR(r.danger(closing(4, 1.0), std::nullopt)[0], 1.0, 1e-12);
}

TEST(Risk, ClosingDangerCanBeScaledByProximity) {
  RiskConfig c = only(EventType::closing_fast);
  c.closing_full_height = 0.6;
  RiskEngine r(c, kNames, kW, kH);
  EXPECT_NEAR(r.danger(closing(1, 1.0, 0.3), std::nullopt)[0], 0.5, 1e-12);   // half the full height
  EXPECT_NEAR(r.danger(closing(1, 1.0, 0.75), std::nullopt)[0], 1.0, 1e-12);  // capped at 1
}

TEST(Risk, KalmanTtcThroughTheTrackerMatchesTheTrueTimeToContact) {
  // A car ahead whose size grows as 1 / distance with distance closing at a constant speed:
  // true TTC at time t is T0 - t.
  Tracker tracker(TrackerConfig{}, class_families(kNames));
  RiskEngine r(only(EventType::closing_fast), kNames, kW, kH);
  const double t0 = 6.0;
  double last_ttc = 0;
  for (int k = 0; k <= 15; ++k) {
    const double t = 0.2 * k;
    const double size = 40.0 * t0 / (t0 - t);  // pixels
    const Detection d{kCar, 0.9f, static_cast<float>(500 - size), static_cast<float>(450 - size),
                      static_cast<float>(500 + size), 450.0f};
    const auto& tracks = tracker.update(t, {d});
    r.update(t, tracks);
    for (const auto& s : tracks)
      if (s.confirmed && s.hits >= 8) last_ttc = r.ttc(s).value_or(0);
  }
  EXPECT_NEAR(last_ttc, t0 - 3.0, 0.5);  // constant-velocity filter on an accelerating scale lags a little
}

TEST(Risk, CutInNeedsAVehicleThatWasOutsideMovingInsideAndNear) {
  RiskConfig c = only(EventType::cut_in);
  const auto run = [&](int cls, double height, double x_from, double x_to, double vx) {
    RiskEngine r(c, kNames, kW, kH);
    double risk = 0;
    for (int k = 0; k <= 5; ++k) {
      const double x = x_from + (x_to - x_from) * k / 5.0;
      TrackState s = track(1, cls, x, 0.9, height);
      s.vx = vx;
      risk = std::max(risk, r.update(0.2 * k, {s}));
    }
    return risk;
  };
  EXPECT_GT(run(kCar, 0.3, 0.92, 0.55, -300), 0.0);          // from lateral ~1.2 to ~0.15
  EXPECT_GT(run(kTwoWheeler, 0.3, 0.08, 0.45, 300), 0.0);    // from the left
  EXPECT_EQ(run(kCar, 0.05, 0.92, 0.55, -300), 0.0);         // too far away
  EXPECT_EQ(run(kCar, 0.3, 0.6, 0.55, -300), 0.0);           // never outside
  EXPECT_EQ(run(kCar, 0.3, 0.92, 0.55, +300), 0.0);          // inside but moving outward
  EXPECT_EQ(run(kPed, 0.3, 0.92, 0.55, -300), 0.0);          // not a vehicle
}

TEST(Risk, PedestrianInPathNeedsAPedestrianInsideTheCorridorAndNear) {
  RiskEngine r(only(EventType::pedestrian_in_path), kNames, kW, kH);
  const auto d = [&](int cls, double x, double h) {
    return r.danger(track(1, cls, x, 0.9, h, 40), std::nullopt)[static_cast<int>(EventType::pedestrian_in_path)];
  };
  EXPECT_DOUBLE_EQ(d(kPed, 0.5, 0.10), 0.25);   // at the minimum height: the presence floor
  EXPECT_DOUBLE_EQ(d(kPed, 0.5, 0.40), 1.0);
  EXPECT_DOUBLE_EQ(d(kPed, 0.5, 0.05), 0.0);    // far
  EXPECT_DOUBLE_EQ(d(kPed, 0.95, 0.3), 0.0);    // beside the corridor
  EXPECT_DOUBLE_EQ(d(kRider, 0.5, 0.3), 0.0);   // riders are on two-wheelers, not pedestrians
}

TEST(Risk, AnimalOnRoad) {
  RiskEngine r(only(EventType::animal_on_road), kNames, kW, kH);
  const int i = static_cast<int>(EventType::animal_on_road);
  EXPECT_GT(r.danger(track(1, kAnimal, 0.45, 0.8, 0.2), std::nullopt)[i], 0.25);
  EXPECT_EQ(r.danger(track(1, kAnimal, 0.05, 0.8, 0.2), std::nullopt)[i], 0.0);
  EXPECT_EQ(r.danger(track(1, kCar, 0.45, 0.8, 0.2), std::nullopt)[i], 0.0);
}

TEST(Risk, WrongSideNeedsEgoSpeedFieldOfViewAndAnOncomingVehicleOnTheEgoSide) {
  RiskConfig c = only(EventType::wrong_side);
  c.hfov_deg = 90;  // focal length = W / 2 = 500 px
  const int i = static_cast<int>(EventType::wrong_side);
  // Car 90 px wide -> distance 500 * 1.8 / 90 = 10 m; TTC 1 s -> closing at 10 m/s.
  const auto car = [&](double x) {
    TrackState s = track(1, kCar, x, 0.9, 0.12, 90);
    s.scale_rate = s.scale / 1.0;
    return s;
  };
  RiskEngine r(c, kNames, kW, kH);
  EXPECT_NEAR(r.danger(car(0.4), 3.0)[i], 1.0, 1e-12);     // ego 3 m/s: the car moves toward us at 7 m/s
  EXPECT_EQ(r.danger(car(0.4), 8.0)[i], 0.0);              // ego 8 m/s: 10 < 8 + 3, could be a stopped car
  EXPECT_EQ(r.danger(car(0.4), std::nullopt)[i], 0.0);     // no ego speed: rule off
  EXPECT_EQ(r.danger(car(0.8), 3.0)[i], 0.0);              // oncoming lane (right) in left-hand traffic
  c.left_hand_traffic = false;
  RiskEngine us(c, kNames, kW, kH);
  EXPECT_NEAR(us.danger(car(0.8), 3.0)[i], 1.0, 1e-12);    // right-hand traffic: the right is our side
  EXPECT_EQ(us.danger(car(0.2), 3.0)[i], 0.0);
  c.hfov_deg = 0;
  RiskEngine off(c, kNames, kW, kH);
  EXPECT_EQ(off.danger(car(0.4), 3.0)[i], 0.0);
}

TEST(Risk, WeaveCountsLateralReversalsWithinTheWindow) {
  const auto run = [&](const std::vector<double>& vx_seq, double height) {
    RiskEngine r(only(EventType::two_wheeler_weave), kNames, kW, kH);
    double risk = 0;
    for (size_t k = 0; k < vx_seq.size(); ++k) {
      TrackState s = track(1, kTwoWheeler, 0.6, 0.9, height, 50);
      s.vx = vx_seq[k];  // 50 px wide: 60 px/s = 1.2 widths per second
      risk = std::max(risk, r.update(0.2 * static_cast<double>(k), {s}));
    }
    return risk;
  };
  EXPECT_GT(run({60, 60, -60, -60, 60, 60, 60, 60}, 0.3), 0.0);       // two reversals in 0.8 s
  EXPECT_EQ(run({60, 60, -60, -60, -60, -60, -60, -60}, 0.3), 0.0);   // one reversal
  EXPECT_EQ(run({10, 10, -10, -10, 10, 10, 10, 10}, 0.3), 0.0);       // too slow to count
  EXPECT_EQ(run({60, 60, -60, -60, 60, 60, 60, 60}, 0.05), 0.0);      // far away
  std::vector<double> slow;  // reversals 2 s apart: only one is ever within the 3 s window... plus one
  for (int k = 0; k < 40; ++k) slow.push_back((k / 10) % 2 ? -60 : 60);
  EXPECT_GT(run(slow, 0.3), 0.0);  // flips at 2, 4, 6 s: two within 3 s once the second flip arrives
  std::vector<double> rare;
  for (int k = 0; k < 60; ++k) rare.push_back((k / 20) % 2 ? -60 : 60);  // flips 4 s apart
  EXPECT_EQ(run(rare, 0.3), 0.0);
}

TEST(Risk, EventsEndWhenTheTrackDisappearsAndAtTheEndOfTheStream) {
  RiskEngine r(only(EventType::closing_fast), kNames, kW, kH);
  r.update(0.0, {closing(1, 1.0), closing(2, 1.0)});
  r.update(0.2, {closing(1, 1.0), closing(2, 1.0)});
  EXPECT_GT(r.update(0.4, {closing(2, 1.0)}), 0.0);   // track 1 gone
  auto ev = r.take_finished();
  ASSERT_EQ(ev.size(), 1u);
  EXPECT_EQ(ev[0].track, 1);
  EXPECT_DOUBLE_EQ(ev[0].t_end, 0.2);
  ev = r.finish();
  ASSERT_EQ(ev.size(), 1u);
  EXPECT_EQ(ev[0].track, 2);
  EXPECT_DOUBLE_EQ(ev[0].t_end, 0.4);
}

TEST(Risk, CoastingAndUnconfirmedTracksDoNotAdvanceTheStateMachines) {
  RiskEngine r(only(EventType::closing_fast), kNames, kW, kH);
  TrackState coast = closing(1, 1.0);
  coast.matched_now = false;
  TrackState young = closing(2, 1.0);
  young.hits = 2;  // below min_hits (3)
  TrackState tentative = closing(3, 1.0);
  tentative.confirmed = false;
  for (int k = 0; k < 5; ++k) EXPECT_EQ(r.update(0.2 * k, {coast, young, tentative}), 0.0);
  r.update(1.0, {closing(1, 1.0)});                        // first matched frame of track 1
  EXPECT_GT(r.update(1.2, {closing(1, 1.0)}), 0.0);        // second: active
  EXPECT_GT(r.update(1.4, {coast}), 0.0);                  // coasting: still active, nothing counted
}

TEST(Risk, WeightsScaleScoresButNotTheHysteresis) {
  RiskConfig c = only(EventType::closing_fast);
  c.weight[0] = 0.5;
  RiskEngine r(c, kNames, kW, kH);
  r.update(0.0, {closing(1, 1.0)});
  EXPECT_NEAR(r.update(0.2, {closing(1, 1.0)}), 0.5, 1e-12);
}

TEST(Risk, DefaultsAreTheTunedSettings) {
  // eval/results/nexar-tune-risk-grid-r2.json "best"; change only together with a new tuning run.
  const RiskConfig c;
  EXPECT_TRUE(c.smooth_ttc);
  EXPECT_DOUBLE_EQ(c.corridor.bottom_half_width, 0.20);
  EXPECT_DOUBLE_EQ(c.ttc_safe, 4.0);
  EXPECT_DOUBLE_EQ(c.ttc_critical, 0.5);
  EXPECT_DOUBLE_EQ(c.ttc_min_height, 0.08);
  EXPECT_DOUBLE_EQ(c.closing_full_height, 0.6);
  EXPECT_EQ(c.closing.enter_frames, 2);
  EXPECT_DOUBLE_EQ(c.weight[0], 1.0);
  for (int t = 1; t < kEventTypes; ++t) EXPECT_DOUBLE_EQ(c.weight[t], 0.0) << event_name(static_cast<EventType>(t));
}

TEST(Risk, ZeroWeightRulesLogEventsButNeverRaiseTheRisk) {
  RiskEngine r(RiskConfig{}, kNames, kW, kH);  // defaults: only closing_fast has weight
  const TrackState ped = track(1, kPed, 0.5, 0.9, 0.35, 40);
  EXPECT_EQ(r.update(0.0, {ped}), 0.0);
  EXPECT_EQ(r.update(0.2, {ped}), 0.0);
  const auto ev = r.finish();
  ASSERT_EQ(ev.size(), 1u);
  EXPECT_EQ(ev[0].type, EventType::pedestrian_in_path);
  EXPECT_EQ(ev[0].score, 0.0);
}

TEST(Risk, TimeMustNotGoBackwards) {
  RiskEngine r(RiskConfig{}, kNames, kW, kH);
  r.update(1.0, {});
  EXPECT_THROW(r.update(0.5, {}), std::invalid_argument);
}

TEST(RiskOptions, ParsesNumbersListsAndRejectsUnknowns) {
  RiskConfig c;
  EXPECT_TRUE(risk_option("--risk-ttc-safe", "5", c));
  EXPECT_DOUBLE_EQ(c.ttc_safe, 5.0);
  EXPECT_TRUE(risk_option("--risk-smooth-ttc", "0", c));
  EXPECT_FALSE(c.smooth_ttc);
  EXPECT_TRUE(risk_option("--risk-enter-frames", "3", c));
  EXPECT_EQ(c.cut_in.enter_frames, 3);
  EXPECT_EQ(c.weave.enter_frames, 3);
  EXPECT_TRUE(risk_option("--risk-only", "closing_fast,cut_in", c));
  EXPECT_TRUE(c.enabled[0] && c.enabled[1] && !c.enabled[2] && !c.enabled[5]);
  EXPECT_TRUE(risk_option("--risk-weight-cut_in", "0.7", c));
  EXPECT_DOUBLE_EQ(c.weight[1], 0.7);
  EXPECT_TRUE(risk_option("--risk-traffic", "right", c));
  EXPECT_FALSE(c.left_hand_traffic);
  EXPECT_FALSE(risk_option("--iou-min", "0.3", c));
  EXPECT_THROW(risk_option("--risk-nope", "1", c), std::invalid_argument);
  EXPECT_THROW(risk_option("--risk-only", "closing_fast,typo", c), std::invalid_argument);
  EXPECT_THROW(risk_option("--risk-ttc-safe", "4x", c), std::invalid_argument);
  EXPECT_THROW(risk_option("--risk-traffic", "middle", c), std::invalid_argument);
}
