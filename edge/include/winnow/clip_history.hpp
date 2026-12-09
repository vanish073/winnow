#pragma once

#include <algorithm>
#include <deque>
#include <mutex>
#include <set>
#include <string>
#include <utility>

#include "winnow/risk.hpp"

namespace winnow {

// What the detector thread saw recently, for the meta of clips queued for upload: frame risks,
// confirmed tracks matched per frame, and finished risk events. Kept for 10 minutes of media time,
// and further back while a cut clip is still waiting to be queued (`hold` at the cut, `release`
// after its meta is read): a long blur backlog must not lose a clip's value (docs/BUGS.md #63).
struct ClipHistory {
  struct Seen {
    double t;
    int track;
    std::string cls;
  };
  static constexpr double kKeepS = 600;
  std::mutex m;
  std::deque<std::pair<double, double>> risk;
  std::deque<Seen> seen;
  std::deque<RiskEvent> events;
  std::multiset<double> held;  // start times of clips cut but not yet queued

  // Call with `m` held.
  void prune(double now) {
    double keep = now - kKeepS;
    if (!held.empty()) keep = std::min(keep, *held.begin());
    while (!risk.empty() && risk.front().first < keep) risk.pop_front();
    while (!seen.empty() && seen.front().t < keep) seen.pop_front();
    while (!events.empty() && events.front().t_end < keep) events.pop_front();
  }
  void hold(double start) {
    std::lock_guard lock(m);
    held.insert(start);
  }
  void release(double start) {
    std::lock_guard lock(m);
    if (auto it = held.find(start); it != held.end()) held.erase(it);
  }
};

}  // namespace winnow
