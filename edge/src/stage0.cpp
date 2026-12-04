#include "winnow/stage0.hpp"

#include <algorithm>

namespace winnow {

std::optional<Gop> GopAssembler::push(PacketInfo p) {
  std::optional<Gop> done;
  if (p.keyframe && cur_ && !cur_->packets.empty()) {
    done = std::move(cur_);
    cur_.reset();
  }
  if (!cur_) {
    if (!p.keyframe) return done;  // packets before the first keyframe can't be decoded: drop them
    cur_.emplace();
    cur_->index = next_index_++;
    cur_->start_s = p.pts_s;
  }
  (p.keyframe ? cur_->key_bytes : cur_->inter_bytes) += p.size;
  cur_->end_s = std::max(cur_->end_s, p.pts_s);
  cur_->packets.push_back(std::move(p));
  return done;
}

std::optional<Gop> GopAssembler::finish() {
  std::optional<Gop> done = std::move(cur_);
  cur_.reset();
  return done;
}

double Stage0Gate::baseline() const {
  if (history_.empty()) return 0;
  std::vector<int64_t> v(history_.begin(), history_.end());
  const auto mid = v.begin() + static_cast<std::ptrdiff_t>(v.size() / 2);
  std::nth_element(v.begin(), mid, v.end());
  return static_cast<double>(*mid);
}

Stage0Decision Stage0Gate::decide(const Gop& gop, std::optional<double> speed_mps) {
  Stage0Decision d;
  const double base = baseline();
  d.activity = base > 0 ? static_cast<double>(gop.inter_bytes) / base : 0.0;
  const bool stopped = speed_mps && *speed_mps < cfg_.stopped_mps;
  const double hi = stopped ? cfg_.activity_hi_stopped : cfg_.activity_hi;
  const int max_skip = stopped ? cfg_.max_skip_stopped : cfg_.max_skip;

  if (!cfg_.enabled) {
    d.reason = "disabled";
  } else if (history_.size() < cfg_.warmup) {
    d.reason = "warmup";
  } else if (d.activity >= hi) {
    d.reason = "activity";
  } else if (skipped_in_row_ >= max_skip) {
    d.reason = "max_skip";
  } else {
    d.decode = false;
    d.reason = "skip";
  }
  skipped_in_row_ = d.decode ? 0 : skipped_in_row_ + 1;
  // The baseline learns from every GOP, decoded or not: sizes are known without decoding.
  history_.push_back(gop.inter_bytes);
  if (history_.size() > cfg_.window) history_.pop_front();
  return d;
}

}  // namespace winnow
