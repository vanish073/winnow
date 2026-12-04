#pragma once
// Vehicle speed over media time, for Stage 0's stopped-vehicle rule. Loaded from a CSV of
// "t_s,speed_mps" rows (header optional, '#' comments allowed), sorted by time.

#include <optional>
#include <string>
#include <vector>

namespace winnow {

class SpeedTrack {
 public:
  struct Sample {
    double t_s, mps;
  };
  SpeedTrack() = default;
  explicit SpeedTrack(std::vector<Sample> samples, double max_age_s = 2.0);
  static SpeedTrack load(const std::string& path, double max_age_s = 2.0);

  // The latest sample at or before t, if it is at most max_age_s old; otherwise unknown.
  std::optional<double> at(double t) const;
  size_t size() const noexcept { return samples_.size(); }

 private:
  std::vector<Sample> samples_;
  double max_age_s_ = 2.0;
};

}  // namespace winnow
