#pragma once
// Constant-velocity Kalman filter for one bounding box, written by hand.
//
// State x = [cx, cy, s, r, vx, vy, vs]: box centre, linear scale s = sqrt(w*h), aspect r = w/h, and
// the rates of cx, cy and s per second. Using the linear scale (not the area, as SORT does) makes
// time-to-collision from scale growth simply s / vs (S7). Measurement z = [cx, cy, s, r].
// Time steps come from timestamps, because Stage 0 and frame drops make them irregular. Noise
// scales with s, so near (large) and far (small) objects are treated alike.

#include <array>
#include <cmath>
#include <cstddef>

namespace winnow {

template <size_t R, size_t C>
struct Mat {
  std::array<double, R * C> a{};
  double& operator()(size_t i, size_t j) { return a[i * C + j]; }
  double operator()(size_t i, size_t j) const { return a[i * C + j]; }
  static Mat identity() {
    static_assert(R == C);
    Mat m;
    for (size_t i = 0; i < R; ++i) m(i, i) = 1;
    return m;
  }
};

template <size_t R, size_t K, size_t C>
Mat<R, C> operator*(const Mat<R, K>& x, const Mat<K, C>& y) {
  Mat<R, C> out;
  for (size_t i = 0; i < R; ++i)
    for (size_t k = 0; k < K; ++k) {
      const double v = x(i, k);
      if (v == 0) continue;
      for (size_t j = 0; j < C; ++j) out(i, j) += v * y(k, j);
    }
  return out;
}

template <size_t R, size_t C>
Mat<R, C> operator+(Mat<R, C> x, const Mat<R, C>& y) {
  for (size_t k = 0; k < R * C; ++k) x.a[k] += y.a[k];
  return x;
}

template <size_t R, size_t C>
Mat<R, C> operator-(Mat<R, C> x, const Mat<R, C>& y) {
  for (size_t k = 0; k < R * C; ++k) x.a[k] -= y.a[k];
  return x;
}

template <size_t R, size_t C>
Mat<C, R> transpose(const Mat<R, C>& x) {
  Mat<C, R> out;
  for (size_t i = 0; i < R; ++i)
    for (size_t j = 0; j < C; ++j) out(j, i) = x(i, j);
  return out;
}

// Inverse of a symmetric positive-definite matrix by Cholesky. Returns false if not SPD.
template <size_t N>
bool spd_inverse(const Mat<N, N>& m, Mat<N, N>& inv) {
  Mat<N, N> l;
  for (size_t i = 0; i < N; ++i)
    for (size_t j = 0; j <= i; ++j) {
      double sum = m(i, j);
      for (size_t k = 0; k < j; ++k) sum -= l(i, k) * l(j, k);
      if (i == j) {
        if (!(sum > 0)) return false;
        l(i, i) = std::sqrt(sum);
      } else {
        l(i, j) = sum / l(j, j);
      }
    }
  // inv = L^-T L^-1: solve column by column.
  for (size_t c = 0; c < N; ++c) {
    std::array<double, N> y{};
    for (size_t i = 0; i < N; ++i) {
      double sum = (i == c) ? 1.0 : 0.0;
      for (size_t k = 0; k < i; ++k) sum -= l(i, k) * y[k];
      y[i] = sum / l(i, i);
    }
    for (size_t ii = N; ii-- > 0;) {
      double sum = y[ii];
      for (size_t k = ii + 1; k < N; ++k) sum -= l(k, ii) * inv(k, c);
      inv(ii, c) = sum / l(ii, ii);
    }
  }
  return true;
}

struct KalmanNoise {
  double meas_pos = 0.05;    // measurement std of cx, cy, s, as a fraction of s
  double meas_aspect = 0.1;  // measurement std of r, as a fraction of r
  double accel = 1.0;        // process: std of acceleration of cx, cy, s, in s per second^2
  double aspect_rate = 0.1;  // process: std of r's random walk per sqrt(second), as a fraction of r
  double init_vel = 1.0;     // initial std of vx, vy, vs, in s per second
};

class BoxKalman {
 public:
  using State = Mat<7, 1>;
  using Cov = Mat<7, 7>;

  BoxKalman() = default;
  // Starts from a measured box (x0, y0, x1, y1) with unknown velocity.
  BoxKalman(double x0, double y0, double x1, double y1, const KalmanNoise& n);

  void predict(double dt);
  // Returns false (and leaves the state unchanged) if the innovation covariance is degenerate.
  bool update(double x0, double y0, double x1, double y1);

  const State& state() const noexcept { return x_; }
  const Cov& covariance() const noexcept { return p_; }
  // Current box as x0, y0, x1, y1.
  std::array<double, 4> box() const;
  double scale() const noexcept { return x_(2, 0); }
  double scale_rate() const noexcept { return x_(6, 0); }

  static Mat<4, 1> measure(double x0, double y0, double x1, double y1);

 private:
  Mat<4, 4> meas_noise() const;
  State x_;
  Cov p_;
  KalmanNoise n_;
};

}  // namespace winnow
