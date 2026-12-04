#pragma once
// Plays recorded footage at real speed: media time t is due at wall time start + t / speed.
// The clock and the sleep are injected so tests run instantly and deterministically.

#include <chrono>
#include <functional>
#include <thread>
#include <utility>

namespace winnow {

class ReplayClock {
 public:
  using Clock = std::chrono::steady_clock;
  using Now = std::function<Clock::time_point()>;
  using SleepUntil = std::function<void(Clock::time_point)>;

  // speed 1.0 = real time; 0 = as fast as possible (no waiting).
  explicit ReplayClock(double speed = 1.0, Now now = &Clock::now,
                       SleepUntil sleep_until = [](Clock::time_point t) { std::this_thread::sleep_until(t); })
      : speed_(speed), now_(std::move(now)), sleep_until_(std::move(sleep_until)) {}

  void start() { start_ = now_(); }

  // Wall time at which media time t (seconds) is due.
  Clock::time_point due(double t) const {
    if (speed_ <= 0) return start_;
    return start_ + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(t / speed_));
  }

  // Sleeps until media time t is due (returns at once in as-fast-as-possible mode or if late).
  void wait_until(double t) const {
    if (speed_ <= 0) return;
    const auto d = due(t);
    if (now_() < d) sleep_until_(d);
  }

  // How far behind schedule we are at media time t, in seconds (negative = early).
  double lag(double t) const {
    if (speed_ <= 0) return 0;
    return std::chrono::duration<double>(now_() - due(t)).count();
  }

  Clock::time_point now() const { return now_(); }
  bool realtime() const { return speed_ > 0; }

 private:
  double speed_;
  Now now_;
  SleepUntil sleep_until_;
  Clock::time_point start_{};
};

}  // namespace winnow
