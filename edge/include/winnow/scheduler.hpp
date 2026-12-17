#pragma once
// Upload scheduler (S9, PLAN D12, docs/UPLOAD.md section 2): which clips are uploaded within a daily
// byte budget, and in which order. Pure logic, no I/O: the upload simulation and the real client use
// the same class.
//
// - Admission: online knapsack threshold (Zhou, Chakrabarty and Lukose, WINE 2008) on value density
//   d = value / bytes, with z the fraction of the budget committed. A time term lowers z while
//   spending is behind the day's schedule.
// - Severity lane: severe clips skip the threshold, may use a reserve, and are sent first.
// - Hard cap: may_send() refuses any send that would take the day's wire bytes past the budget,
//   whatever was admitted, so the budget holds without trusting any estimate.

#include <cstdint>
#include <optional>
#include <vector>

namespace winnow {

struct SchedulerConfig {
  int64_t budget_bytes = 200ll << 20;  // wire bytes per day (the data plan)
  double day_s = 8 * 3600.0;           // the day's driving window T, for the time term
  double reserve = 0.10;               // fraction of the budget only severe clips may use
  // The reserve is never smaller than this (bug 61): one 21 s clip at the blur encoder's 4 Mbit/s is
  // 10.0 MiB (10.4-11.0 MB measured in S8), plus wire overhead and headroom. docs/UPLOAD.md section 6.
  int64_t reserve_min_bytes = int64_t{12} << 20;
  double severity_risk = 0.8;          // peak risk at which a clip is severe (not tuned)
  // Bounds on value density, value per MiB of clip. Densities outside are clamped. Defaults: values
  // from the clip threshold 0.39 to 1, clips from 5 to 40 MiB.
  double density_lo = 0.39 / 40, density_hi = 1.0 / 5;
  int64_t chunk_bytes = 256 << 10;     // body bytes per PATCH
  int64_t request_overhead = 2048;     // upper bound on header bytes per request, both directions
};

struct ClipItem {
  int64_t id = 0;
  double value = 0;     // peak frame risk
  int64_t bytes = 0;    // clip file bytes
  bool button = false;  // the driver pressed the button
};

struct Admission {
  bool admitted = false;
  bool severe = false;
  double threshold = 0;  // density threshold applied (0 for severe clips)
  double density = 0;
  const char* reason = "";  // "severe", "threshold", "below_threshold", "no_room"
};

class UploadScheduler {
 public:
  explicit UploadScheduler(SchedulerConfig cfg);

  // Starts a new day at time t (seconds, any clock): the day's sent bytes go back to 0. Admitted
  // clips that aren't finished stay queued and count against the new day.
  void new_day(double t);

  // Decides on a clip that has just been cut, at time t. Admitted clips join the queue.
  Admission offer(const ClipItem& c, double t);

  // Clip to send next (severe first, oldest first; then highest density), or none.
  std::optional<int64_t> next() const;

  // Hard cap: true if `wire_bytes` more can be sent today.
  bool may_send(int64_t wire_bytes) const { return sent_today_ + wire_bytes <= cfg_.budget_bytes; }

  // Books wire bytes actually sent (headers included, cut chunks included), and the clip bytes the
  // server now holds for the clip (its offset).
  void on_sent(int64_t id, int64_t wire_bytes, int64_t server_offset);
  void on_done(int64_t id);

  // Rebuilding after a restart (the client's database holds the truth): an already admitted clip,
  // with its admission order and the bytes the server holds; and the day's booked wire bytes.
  void restore(const ClipItem& c, bool severe, double density, int64_t offset, int64_t seq);
  // (The severe part of the restored bytes is not known; committed_severe() is only reported, never
  // used to admit.)
  void set_sent_today(int64_t wire_bytes) { sent_today_ = wire_bytes; }
  int64_t next_seq() const { return seq_; }

  // Upper bound on the wire bytes still needed for `remaining` clip bytes.
  int64_t wire_estimate(int64_t remaining) const;
  // The knapsack threshold at committed fraction z (time term not applied).
  double psi(double z) const;

  int64_t sent_today() const { return sent_today_; }
  int64_t committed() const;  // sent today + wire estimate of what admitted clips still need
  // The same for severe clips only: their wire bytes sent today + what queued severe clips still need.
  int64_t committed_severe() const;
  // Bytes only severe clips may use: min(budget, max(reserve x budget, reserve_min_bytes)).
  int64_t reserve_bytes() const;
  size_t queued() const { return queue_.size(); }
  const SchedulerConfig& config() const { return cfg_; }

 private:
  struct Entry {
    int64_t id, bytes, offset;
    double density;
    bool severe;
    int64_t seq;  // admission order
  };
  SchedulerConfig cfg_;
  double day_start_ = 0;
  int64_t sent_today_ = 0;
  int64_t sent_severe_today_ = 0;  // the part of sent_today_ booked to severe clips
  int64_t seq_ = 0;
  std::vector<Entry> queue_;
};

}  // namespace winnow
