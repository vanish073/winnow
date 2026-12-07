#include <gtest/gtest.h>

#include <fstream>
#include <limits>
#include <sstream>
#include <string>

#include "winnow/hungarian.hpp"

using winnow::assign_gated;
using winnow::hungarian;

namespace {
double total(const std::vector<double>& c, int cols, const std::vector<int>& a) {
  double s = 0;
  for (size_t i = 0; i < a.size(); ++i)
    if (a[i] >= 0) s += c[i * static_cast<size_t>(cols) + static_cast<size_t>(a[i])];
  return s;
}
void expect_valid(const std::vector<int>& a, int rows, int cols) {
  std::vector<int> seen(static_cast<size_t>(cols), 0);
  int assigned = 0;
  for (int j : a) {
    if (j < 0) continue;
    ASSERT_LT(j, cols);
    EXPECT_EQ(seen[static_cast<size_t>(j)]++, 0) << "column used twice";
    ++assigned;
  }
  EXPECT_EQ(assigned, std::min(rows, cols));
}
}  // namespace

TEST(Hungarian, KnownSquareCase) {
  // Rows pick columns 1, 0, 2: 1 + 2 + 2 = 5 (every other permutation costs 6 or more).
  const std::vector<double> c = {4, 1, 3, 2, 0, 5, 3, 2, 2};
  auto a = hungarian(c, 3, 3);
  EXPECT_EQ(a, (std::vector<int>{1, 0, 2}));
  EXPECT_DOUBLE_EQ(total(c, 3, a), 5.0);
}

TEST(Hungarian, RectangularBothWays) {
  const std::vector<double> wide = {9, 1, 9, 9, 9, 9, 9, 2};  // 2 x 4
  EXPECT_EQ(hungarian(wide, 2, 4), (std::vector<int>{1, 3}));
  const std::vector<double> tall = {9, 9, 1, 9, 9, 9, 9, 2};  // 4 x 2
  EXPECT_EQ(hungarian(tall, 4, 2), (std::vector<int>{-1, 0, -1, 1}));
}

TEST(Hungarian, EmptyAndInvalid) {
  EXPECT_TRUE(hungarian({}, 0, 3).empty());
  EXPECT_EQ(hungarian({}, 2, 0), (std::vector<int>{-1, -1}));
  EXPECT_THROW(hungarian({1, 2, 3}, 2, 2), std::invalid_argument);
  EXPECT_THROW(hungarian({std::numeric_limits<double>::infinity()}, 1, 1), std::invalid_argument);
}

TEST(Hungarian, MatchesScipyOptimalTotals) {
  std::ifstream f(std::string(WINNOW_TEST_DATA) + "/hungarian_scipy.txt");
  ASSERT_TRUE(f);
  std::string line;
  int cases = 0;
  while (std::getline(f, line)) {
    if (line.empty() || line[0] == '#') continue;
    std::istringstream head(line);
    int r = 0, c = 0;
    double ref = 0;
    head >> r >> c >> ref;
    ASSERT_TRUE(std::getline(f, line));
    std::istringstream body(line);
    std::vector<double> m(static_cast<size_t>(r * c));
    for (double& x : m) body >> x;
    const auto a = hungarian(m, r, c);
    expect_valid(a, r, c);
    EXPECT_NEAR(total(m, c, a), ref, 1e-9) << "case " << cases << " (" << r << "x" << c << ")";
    ++cases;
  }
  EXPECT_EQ(cases, 60);
}

TEST(AssignGated, PrefersMoreFeasiblePairsOverLowerCost) {
  // Row 0 could take col 0 cheaply, but then row 1 (which only fits col 0) would be unmatched.
  // Gated (>0.7) pairs count as impossible: the best answer matches both rows.
  const std::vector<double> c = {0.1, 0.6,
                                 0.2, 0.95};
  EXPECT_EQ(assign_gated(c, 2, 2, 0.7), (std::vector<int>{1, 0}));
}

TEST(AssignGated, GatedPairsAreNeverReturned) {
  const std::vector<double> c = {0.9, 0.95, 0.2, 0.99};
  EXPECT_EQ(assign_gated(c, 2, 2, 0.7), (std::vector<int>{-1, 0}));
}
