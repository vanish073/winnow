#pragma once
// Event clips (S8): a ring buffer of compressed GOPs with a fixed memory budget, the trigger that
// turns frame risk into clip requests, and the cutter that picks keyframe-aligned GOPs for each clip.
// No decoding or re-encoding happens here (PLAN D6): a clip is the original compressed packets.
//
// Clip shape (eval/SPEC.md section 5): a trigger at media time t asks for [t - pre_s, t + post_s],
// snapped outward to GOP boundaries. Overlapping requests merge while the clip is still open. A GOP
// goes into at most one clip, so a trigger that overlaps an already cut clip starts its own clip at
// the next GOP (its lead-up is then in the previous clip, which is recorded as `continues`).

#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "winnow/stage0.hpp"

namespace winnow {

struct ClipConfig {
  bool enabled = false;
  std::string out_dir;               // where clips are written
  // Frame risk above which a clip is triggered (rising edge). Default: Winnow's operating point for
  // Recall@5% on the Nexar tune split (eval/results/nexar-tune.json: recall 0.138 at 4.9% of bytes).
  double threshold = 0.393624;
  double pre_s = 15.0;               // lead-up before the trigger
  double post_s = 5.0;               // after the trigger
  double min_gap_s = 5.0;            // minimum time between triggers (SPEC section 5)
  // Ring memory budget for compressed video. 32 MiB holds about 64 s at the 4 Mbit/s reference rate,
  // three times the 20 s clip, so a clip's lead-up is still there when the clip is cut.
  int64_t ring_budget_bytes = int64_t{32} << 20;
  bool blur = true;                  // blur faces and plates, re-encode, delete the raw cut
  bool keep_raw = false;             // keep the unblurred cut too (local spot checks only)
  // Extra trigger times in media seconds, fired by the first detected frame at or after each (a
  // driver's button; also how tests cut clips from synthetic video, whose risk is always 0).
  std::vector<double> manual_triggers;
};

// Owns a reference to every packet of a GOP (av_packet_ref: no copy of the data).
std::shared_ptr<const Gop> share_gop(const Gop& g);

// Compressed bytes of a GOP.
inline int64_t gop_bytes(const Gop& g) { return g.key_bytes + g.inter_bytes; }

// The last GOPs of the recording, within a byte budget. The newest GOP is always kept, even if it
// alone is over budget. Not thread-safe: one thread (the reader) owns it.
class GopRing {
 public:
  explicit GopRing(int64_t budget_bytes) : budget_(budget_bytes) {}
  void push(std::shared_ptr<const Gop> g);
  const std::deque<std::shared_ptr<const Gop>>& gops() const noexcept { return gops_; }
  int64_t bytes() const noexcept { return bytes_; }
  int64_t peak_bytes() const noexcept { return peak_; }
  int64_t evicted() const noexcept { return evicted_; }
  // Media time covered: from the oldest GOP's keyframe to the newest GOP's last packet.
  double span_s() const noexcept;

 private:
  int64_t budget_;
  std::deque<std::shared_ptr<const Gop>> gops_;
  int64_t bytes_ = 0, peak_ = 0, evicted_ = 0;
};

// Rising-edge trigger on the frame risk: fires when risk goes above the threshold (it was at or below
// it on the previous frame), at least min_gap_s after the previous trigger. Same rule as
// eval/winnow_eval/winnow.py rising_triggers, so the edge cuts what the evaluation scored.
class ClipTrigger {
 public:
  ClipTrigger(double threshold, double min_gap_s) : threshold_(threshold), min_gap_(min_gap_s) {}
  bool update(double t, double risk);

 private:
  double threshold_, min_gap_;
  double prev_ = 0;
  std::optional<double> last_;
};

// A clip ready to be written: its GOPs (in order, contiguous) and what was asked for.
struct ClipPlan {
  int id = 0;
  std::vector<double> triggers;      // trigger times merged into this clip
  double want_start = 0, want_end = 0;
  std::vector<std::shared_ptr<const Gop>> gops;
  double start_s = 0, end_s = 0;     // media time covered (first keyframe .. end of last GOP)
  int64_t bytes = 0;
  // Lead-up actually in this clip before its first trigger, and how much of the asked-for lead-up
  // was missing because the ring had already dropped it (0 when complete).
  double lead_up_s = 0, missing_lead_up_s = 0;
  std::optional<int> continues;      // id of the previous clip, if this one starts where it ended
  bool truncated = false;            // the recording ended before want_end
};

// Decides which GOPs go into which clip. The reader thread calls add_trigger() for each trigger and
// ready() after each GOP enters the ring; ready() returns the clips whose end has been recorded.
class ClipCutter {
 public:
  // frame_s: duration of one frame (a GOP covers [start_s, end_s + frame_s)).
  ClipCutter(const ClipConfig& cfg, double frame_s) : cfg_(cfg), frame_s_(frame_s) {}
  void add_trigger(double t);
  std::vector<ClipPlan> ready(const GopRing& ring);
  // End of recording: cut the open clips from what the ring holds.
  std::vector<ClipPlan> finish(const GopRing& ring);
  size_t open() const noexcept { return open_.size(); }

 private:
  ClipPlan cut(ClipPlan c, const GopRing& ring, bool at_end);
  ClipConfig cfg_;
  double frame_s_;
  std::vector<ClipPlan> open_;
  int next_id_ = 0;
  int64_t last_gop_ = -1;            // index of the last GOP already in a clip
  double last_end_ = -1e300;         // media end of the last cut clip
  std::optional<int> last_id_;
};

}  // namespace winnow
