#include <gtest/gtest.h>

#include "winnow/kalman.hpp"

using namespace winnow;

TEST(Kalman, MeasureAndBoxRoundTrip) {
  BoxKalman kf(100, 50, 160, 90, {});
  const auto b = kf.box();
  EXPECT_NEAR(b[0], 100, 1e-9);
  EXPECT_NEAR(b[1], 50, 1e-9);
  EXPECT_NEAR(b[2], 160, 1e-9);
  EXPECT_NEAR(b[3], 90, 1e-9);
  EXPECT_NEAR(kf.scale(), std::sqrt(60.0 * 40.0), 1e-9);
}

TEST(Kalman, LearnsConstantVelocityWithIrregularSteps) {
  // A 40x40 box moving +80 px/s in x and -20 px/s in y, observed at irregular times.
  BoxKalman kf(0, 200, 40, 240, {});
  const double times[] = {0.2, 0.4, 0.6, 1.4, 1.6, 1.8, 2.0, 3.0, 3.2, 3.4, 3.6, 3.8, 4.0};
  double prev = 0;
  for (double t : times) {
    kf.predict(t - prev);
    prev = t;
    kf.update(80 * t, 200 - 20 * t, 80 * t + 40, 240 - 20 * t);
  }
  EXPECT_NEAR(kf.state()(4, 0), 80, 2.0);
  EXPECT_NEAR(kf.state()(5, 0), -20, 2.0);
  EXPECT_NEAR(kf.scale_rate(), 0, 1.0);
  // Prediction across a 2 s gap (as after Stage-0 skips) lands near the true box.
  kf.predict(2.0);
  EXPECT_NEAR(kf.box()[0], 80 * 6.0, 6.0);
}

namespace {
// Box scale s(t) = 1000 / (5 - t): an object closing at constant speed, contact at t = 5, so the
// true time to contact s / (ds/dt) is 5 - t. Returns the filter's estimate at t = 3 (truth: 2 s).
double ttc_at_3s(const KalmanNoise& n) {
  const auto box_at = [](double t) {
    const double s = 1000.0 / (5.0 - t);
    return std::array<double, 4>{640 - s / 2, 360 - s / 2, 640 + s / 2, 360 + s / 2};
  };
  auto b = box_at(0);
  BoxKalman kf(b[0], b[1], b[2], b[3], n);
  for (int k = 1; k <= 15; ++k) {  // 3 s at 5 Hz
    kf.predict(0.2);
    b = box_at(0.2 * k);
    kf.update(b[0], b[1], b[2], b[3]);
  }
  return kf.scale() / kf.scale_rate();
}
}  // namespace

TEST(Kalman, ConstantScaleGrowthGivesTheExactRate) {
  BoxKalman kf(0, 0, 50, 50, {});
  for (int k = 1; k <= 15; ++k) {
    const double s = 50 + 20 * 0.2 * k;  // ds/dt = 20 px/s
    kf.predict(0.2);
    kf.update(25 - s / 2, 25 - s / 2, 25 + s / 2, 25 + s / 2);
  }
  EXPECT_NEAR(kf.scale_rate(), 20.0, 0.2);
}

TEST(Kalman, ApproachTimeToContactIsLateButBounded) {
  // On approach the scale accelerates and a constant-velocity filter lags: time to contact comes
  // out late. With the defaults it was 2.47 s for a true 2.0 s; more process noise lags less but
  // follows detector jitter more. That trade-off is tuned on real data in S7.
  const double ttc = ttc_at_3s({});
  EXPECT_GT(ttc, 2.0);
  EXPECT_LT(ttc, 2.6);
  KalmanNoise fast;
  fast.accel = 4.0;
  EXPECT_LT(ttc_at_3s(fast), ttc);
}

TEST(Kalman, CovarianceStaysSymmetricPositive) {
  BoxKalman kf(10, 10, 30, 50, {});
  for (int k = 0; k < 200; ++k) {
    kf.predict(k % 7 == 0 ? 1.5 : 0.1);
    if (k % 3) kf.update(10 + k, 10, 30 + k, 50);
  }
  const auto& p = kf.covariance();
  Mat<7, 7> inv;
  EXPECT_TRUE(spd_inverse(p, inv));
  for (size_t i = 0; i < 7; ++i)
    for (size_t j = 0; j < 7; ++j) EXPECT_DOUBLE_EQ(p(i, j), p(j, i));
}

TEST(Kalman, ScaleNeverGoesBelowOnePixel) {
  BoxKalman kf(0, 0, 10, 10, {});
  kf.update(4, 4, 6, 6);
  kf.update(4.9, 4.9, 5.1, 5.1);
  kf.predict(10.0);
  EXPECT_GE(kf.scale(), 1.0);
}
