#include "winnow/kalman.hpp"

#include <algorithm>

namespace winnow {

namespace {
constexpr double kMinScale = 1.0;  // pixels; a box never shrinks below this
}

Mat<4, 1> BoxKalman::measure(double x0, double y0, double x1, double y1) {
  const double w = std::max(x1 - x0, 1e-3), h = std::max(y1 - y0, 1e-3);
  Mat<4, 1> z;
  z(0, 0) = (x0 + x1) / 2;
  z(1, 0) = (y0 + y1) / 2;
  z(2, 0) = std::sqrt(w * h);
  z(3, 0) = w / h;
  return z;
}

BoxKalman::BoxKalman(double x0, double y0, double x1, double y1, const KalmanNoise& n) : n_(n) {
  const Mat<4, 1> z = measure(x0, y0, x1, y1);
  for (size_t i = 0; i < 4; ++i) x_(i, 0) = z(i, 0);
  const Mat<4, 4> r = meas_noise();
  for (size_t i = 0; i < 4; ++i) p_(i, i) = r(i, i);
  const double v = n_.init_vel * x_(2, 0);
  for (size_t i = 4; i < 7; ++i) p_(i, i) = v * v;
}

Mat<4, 4> BoxKalman::meas_noise() const {
  Mat<4, 4> r;
  const double sp = n_.meas_pos * x_(2, 0), sa = n_.meas_aspect * x_(3, 0);
  r(0, 0) = r(1, 1) = r(2, 2) = sp * sp;
  r(3, 3) = sa * sa;
  return r;
}

void BoxKalman::predict(double dt) {
  if (dt <= 0) return;
  // Don't let the scale shrink through zero.
  if (x_(2, 0) + dt * x_(6, 0) < kMinScale) x_(6, 0) = 0;
  Mat<7, 7> f = Mat<7, 7>::identity();
  f(0, 4) = f(1, 5) = f(2, 6) = dt;
  // Discrete white-noise acceleration for each (position, rate) pair; random walk for the aspect.
  Mat<7, 7> q;
  const double sa = n_.accel * x_(2, 0);
  const double q_pp = sa * sa * dt * dt * dt * dt / 4, q_pv = sa * sa * dt * dt * dt / 2, q_vv = sa * sa * dt * dt;
  for (size_t i = 0; i < 3; ++i) {
    q(i, i) = q_pp;
    q(i, i + 4) = q(i + 4, i) = q_pv;
    q(i + 4, i + 4) = q_vv;
  }
  const double sr = n_.aspect_rate * x_(3, 0);
  q(3, 3) = sr * sr * dt;
  x_ = f * x_;
  x_(2, 0) = std::max(x_(2, 0), kMinScale);
  p_ = f * p_ * transpose(f) + q;
}

bool BoxKalman::update(double x0, double y0, double x1, double y1) {
  const Mat<4, 1> z = measure(x0, y0, x1, y1);
  Mat<4, 7> h;
  for (size_t i = 0; i < 4; ++i) h(i, i) = 1;
  const Mat<4, 4> r = meas_noise();
  const Mat<4, 4> s = h * p_ * transpose(h) + r;
  Mat<4, 4> s_inv;
  if (!spd_inverse(s, s_inv)) return false;
  const Mat<7, 4> k = p_ * transpose(h) * s_inv;
  x_ = x_ + k * (z - h * x_);
  x_(2, 0) = std::max(x_(2, 0), kMinScale);
  x_(3, 0) = std::max(x_(3, 0), 1e-3);
  // Joseph form keeps P symmetric positive semi-definite despite rounding.
  const Mat<7, 7> i_kh = Mat<7, 7>::identity() - k * h;
  p_ = i_kh * p_ * transpose(i_kh) + k * r * transpose(k);
  for (size_t i = 0; i < 7; ++i)
    for (size_t j = i + 1; j < 7; ++j) p_(i, j) = p_(j, i) = (p_(i, j) + p_(j, i)) / 2;
  return true;
}

std::array<double, 4> BoxKalman::box() const {
  const double s = x_(2, 0), r = x_(3, 0);
  const double w = s * std::sqrt(r), h = s / std::sqrt(r);
  return {x_(0, 0) - w / 2, x_(1, 0) - h / 2, x_(0, 0) + w / 2, x_(1, 0) + h / 2};
}

}  // namespace winnow
