#pragma once
// Minimum-cost assignment (Hungarian / Kuhn-Munkres with potentials, O(n^2 m)), written by hand.
// Rectangular matrices are fine: every row of the smaller side is assigned.

#include <vector>

namespace winnow {

// cost: rows x cols, row-major. Returns, for each row, its column or -1 (when rows > cols).
std::vector<int> hungarian(const std::vector<double>& cost, int rows, int cols);

// Assignment with gating: pairs whose cost exceeds max_cost are never matched. Gated entries are
// given a cost above any feasible total, so the optimum among feasible pairs is found first and
// gated pairs are only used when nothing else fits; those are then returned as -1.
std::vector<int> assign_gated(const std::vector<double>& cost, int rows, int cols, double max_cost);

}  // namespace winnow
