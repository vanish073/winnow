#pragma once
// Stage 0: decide per GOP, from compressed packet sizes (and vehicle speed when known), whether the
// GOP is worth decoding. Nothing here decodes video. A GOP is all packets from one keyframe to the
// next; skipping must happen per GOP because decoding can only restart at a keyframe (PLAN D5).

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <vector>

#include "winnow/demux.hpp"

namespace winnow {

struct Gop {
  int64_t index = 0;
  double start_s = 0;           // pts of the keyframe
  double end_s = 0;             // pts of the last packet
  int64_t key_bytes = 0;
  int64_t inter_bytes = 0;      // bytes of the non-key packets: how much the picture changed
  std::vector<PacketInfo> packets;
};

// Groups packets into GOPs. A GOP is complete when the next keyframe arrives (or at the end).
class GopAssembler {
 public:
  // Returns the completed previous GOP when `p` starts a new one.
  std::optional<Gop> push(PacketInfo p);
  std::optional<Gop> finish();

 private:
  std::optional<Gop> cur_;
  int64_t next_index_ = 0;
};

struct Stage0Config {
  // Off by default since S7: on the Nexar tune split, skipping GOPs broke the tracks the risk rules
  // need (best AUC@10% 0.066 with Stage 0 vs 0.075 without, eval/results/NOTES.md). `--stage0` turns
  // it on; its decision is logged per GOP either way.
  bool enabled = false;         // false: decode every GOP
  size_t window = 30;           // GOPs in the rolling baseline (median of inter_bytes)
  size_t warmup = 5;            // decode the first GOPs while the baseline fills
  double activity_hi = 1.3;     // decode when inter_bytes >= activity_hi x baseline
  int max_skip = 2;             // never skip more than this many GOPs in a row
  double stopped_mps = 1.0;     // speed below this counts as stopped (needs speed input)
  double activity_hi_stopped = 1.6;
  int max_skip_stopped = 5;
};

struct Stage0Decision {
  bool decode = true;
  double activity = 0;          // inter_bytes / baseline (0 when no baseline yet)
  std::string reason;           // "disabled" | "warmup" | "activity" | "max_skip" | "skip"
};

class Stage0Gate {
 public:
  explicit Stage0Gate(Stage0Config cfg = {}) : cfg_(cfg) {}
  // speed_mps: vehicle speed at the GOP, if known.
  Stage0Decision decide(const Gop& gop, std::optional<double> speed_mps = std::nullopt);
  double baseline() const;

 private:
  Stage0Config cfg_;
  std::deque<int64_t> history_;
  int skipped_in_row_ = 0;
};

}  // namespace winnow
