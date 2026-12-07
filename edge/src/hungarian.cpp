#include "winnow/hungarian.hpp"

#include <cmath>
#include <limits>
#include <stdexcept>

namespace winnow {

namespace {

// Requires n <= m. a is 1-indexed internally: a[i][j] = cost(i-1, j-1).
std::vector<int> solve(const std::vector<double>& c, int n, int m) {
  const double inf = std::numeric_limits<double>::infinity();
  std::vector<double> u(static_cast<size_t>(n) + 1, 0.0), v(static_cast<size_t>(m) + 1, 0.0);
  std::vector<int> p(static_cast<size_t>(m) + 1, 0), way(static_cast<size_t>(m) + 1, 0);
  const auto a = [&](int i, int j) { return c[static_cast<size_t>((i - 1) * m + (j - 1))]; };
  for (int i = 1; i <= n; ++i) {
    p[0] = i;
    int j0 = 0;
    std::vector<double> minv(static_cast<size_t>(m) + 1, inf);
    std::vector<char> used(static_cast<size_t>(m) + 1, 0);
    do {
      used[static_cast<size_t>(j0)] = 1;
      const int i0 = p[static_cast<size_t>(j0)];
      double delta = inf;
      int j1 = 0;
      for (int j = 1; j <= m; ++j) {
        if (used[static_cast<size_t>(j)]) continue;
        const double cur = a(i0, j) - u[static_cast<size_t>(i0)] - v[static_cast<size_t>(j)];
        if (cur < minv[static_cast<size_t>(j)]) {
          minv[static_cast<size_t>(j)] = cur;
          way[static_cast<size_t>(j)] = j0;
        }
        if (minv[static_cast<size_t>(j)] < delta) {
          delta = minv[static_cast<size_t>(j)];
          j1 = j;
        }
      }
      for (int j = 0; j <= m; ++j) {
        if (used[static_cast<size_t>(j)]) {
          u[static_cast<size_t>(p[static_cast<size_t>(j)])] += delta;
          v[static_cast<size_t>(j)] -= delta;
        } else {
          minv[static_cast<size_t>(j)] -= delta;
        }
      }
      j0 = j1;
    } while (p[static_cast<size_t>(j0)] != 0);
    do {
      const int j1 = way[static_cast<size_t>(j0)];
      p[static_cast<size_t>(j0)] = p[static_cast<size_t>(j1)];
      j0 = j1;
    } while (j0 != 0);
  }
  std::vector<int> row_to_col(static_cast<size_t>(n), -1);
  for (int j = 1; j <= m; ++j)
    if (p[static_cast<size_t>(j)] != 0) row_to_col[static_cast<size_t>(p[static_cast<size_t>(j)] - 1)] = j - 1;
  return row_to_col;
}

}  // namespace

std::vector<int> hungarian(const std::vector<double>& cost, int rows, int cols) {
  if (rows < 0 || cols < 0 || cost.size() != static_cast<size_t>(rows) * static_cast<size_t>(cols))
    throw std::invalid_argument("hungarian: cost size doesn't match rows x cols");
  for (double x : cost)
    if (!std::isfinite(x)) throw std::invalid_argument("hungarian: costs must be finite");
  if (rows == 0) return {};
  if (cols == 0) return std::vector<int>(static_cast<size_t>(rows), -1);
  if (rows <= cols) return solve(cost, rows, cols);
  // More rows than columns: solve the transpose, then invert the result.
  std::vector<double> t(cost.size());
  for (int i = 0; i < rows; ++i)
    for (int j = 0; j < cols; ++j)
      t[static_cast<size_t>(j * rows + i)] = cost[static_cast<size_t>(i * cols + j)];
  const std::vector<int> col_to_row = solve(t, cols, rows);
  std::vector<int> row_to_col(static_cast<size_t>(rows), -1);
  for (int j = 0; j < cols; ++j)
    if (col_to_row[static_cast<size_t>(j)] >= 0) row_to_col[static_cast<size_t>(col_to_row[static_cast<size_t>(j)])] = j;
  return row_to_col;
}

std::vector<int> assign_gated(const std::vector<double>& cost, int rows, int cols, double max_cost) {
  // A gated entry costs more than any sum of feasible ones, so each gated pair used adds more than
  // every feasible pair could save: the solver maximises the number of feasible pairs first.
  double big = 1.0;
  for (double x : cost)
    if (std::isfinite(x) && x <= max_cost) big += std::abs(x);
  big *= static_cast<double>(std::min(rows, cols) + 1);
  std::vector<double> c(cost.size());
  for (size_t k = 0; k < cost.size(); ++k) c[k] = (std::isfinite(cost[k]) && cost[k] <= max_cost) ? cost[k] : big;
  std::vector<int> a = hungarian(c, rows, cols);
  for (int i = 0; i < rows; ++i) {
    const int j = a[static_cast<size_t>(i)];
    if (j >= 0 && c[static_cast<size_t>(i * cols + j)] >= big) a[static_cast<size_t>(i)] = -1;
  }
  return a;
}

}  // namespace winnow
