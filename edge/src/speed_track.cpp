#include "winnow/speed_track.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace winnow {

SpeedTrack::SpeedTrack(std::vector<Sample> samples, double max_age_s)
    : samples_(std::move(samples)), max_age_s_(max_age_s) {
  for (size_t i = 0; i < samples_.size(); ++i) {
    const Sample& s = samples_[i];
    if (!std::isfinite(s.t_s) || !std::isfinite(s.mps) || s.mps < 0)
      throw std::invalid_argument("speed sample " + std::to_string(i) + " is not a finite, non-negative value");
    if (i > 0 && s.t_s <= samples_[i - 1].t_s)
      throw std::invalid_argument("speed samples must be strictly increasing in time (row " + std::to_string(i) + ")");
  }
}

SpeedTrack SpeedTrack::load(const std::string& path, double max_age_s) {
  std::ifstream f(path);
  if (!f) throw std::runtime_error("can't read " + path);
  std::vector<Sample> out;
  std::string line;
  int row = 0;
  while (std::getline(f, line)) {
    ++row;
    if (line.empty() || line[0] == '#') continue;
    std::istringstream ss(line);
    Sample s{};
    char comma = 0;
    if (!(ss >> s.t_s >> comma >> s.mps) || comma != ',') {
      if (out.empty() && row == 1) continue;  // header
      throw std::invalid_argument(path + ":" + std::to_string(row) + ": expected t_s,speed_mps");
    }
    out.push_back(s);
  }
  return SpeedTrack(std::move(out), max_age_s);
}

std::optional<double> SpeedTrack::at(double t) const {
  auto it = std::upper_bound(samples_.begin(), samples_.end(), t, [](double v, const Sample& s) { return v < s.t_s; });
  if (it == samples_.begin()) return std::nullopt;
  --it;
  if (t - it->t_s > max_age_s_) return std::nullopt;
  return it->mps;
}

}  // namespace winnow
