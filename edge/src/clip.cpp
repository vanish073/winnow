#include "winnow/clip.hpp"

#include <algorithm>

namespace winnow {

std::shared_ptr<const Gop> share_gop(const Gop& g) {
  auto out = std::make_shared<Gop>();
  out->index = g.index;
  out->start_s = g.start_s;
  out->end_s = g.end_s;
  out->key_bytes = g.key_bytes;
  out->inter_bytes = g.inter_bytes;
  out->packets.reserve(g.packets.size());
  for (const PacketInfo& p : g.packets) {
    PacketInfo q;
    q.pts_s = p.pts_s;
    q.size = p.size;
    q.keyframe = p.keyframe;
    if (p.data) {
      q.data = av::make_packet();
      av::check(av_packet_ref(q.data.get(), p.data.get()), "av_packet_ref");
    }
    out->packets.push_back(std::move(q));
  }
  return out;
}

void GopRing::push(std::shared_ptr<const Gop> g) {
  bytes_ += gop_bytes(*g);
  gops_.push_back(std::move(g));
  peak_ = std::max(peak_, bytes_);
  while (bytes_ > budget_ && gops_.size() > 1) {
    bytes_ -= gop_bytes(*gops_.front());
    gops_.pop_front();
    ++evicted_;
  }
}

double GopRing::span_s() const noexcept {
  return gops_.empty() ? 0.0 : gops_.back()->end_s - gops_.front()->start_s;
}

bool ClipTrigger::update(double t, double risk) {
  const bool fire = risk > threshold_ && threshold_ >= prev_ && (!last_ || t - *last_ >= min_gap_);
  prev_ = risk;
  if (fire) last_ = t;
  return fire;
}

void ClipCutter::add_trigger(double t) {
  const double start = t - cfg_.pre_s, end = t + cfg_.post_s;
  if (!open_.empty() && start <= open_.back().want_end) {
    ClipPlan& c = open_.back();
    c.want_end = std::max(c.want_end, end);
    c.triggers.push_back(t);
    return;
  }
  ClipPlan c;
  c.id = next_id_++;
  c.triggers = {t};
  c.want_start = start;
  c.want_end = end;
  open_.push_back(std::move(c));
}

std::vector<ClipPlan> ClipCutter::ready(const GopRing& ring) {
  std::vector<ClipPlan> out;
  if (ring.gops().empty()) return out;
  const double recorded = ring.gops().back()->end_s + frame_s_;
  constexpr double eps = 1e-6;
  while (!open_.empty() && recorded >= open_.front().want_end - eps) {
    out.push_back(cut(std::move(open_.front()), ring, false));
    open_.erase(open_.begin());
  }
  return out;
}

std::vector<ClipPlan> ClipCutter::finish(const GopRing& ring) {
  std::vector<ClipPlan> out;
  for (ClipPlan& c : open_) out.push_back(cut(std::move(c), ring, true));
  open_.clear();
  return out;
}

ClipPlan ClipCutter::cut(ClipPlan c, const GopRing& ring, bool at_end) {
  constexpr double eps = 1e-6;
  for (const auto& g : ring.gops()) {
    if (g->index <= last_gop_) continue;  // already in a previous clip
    if (g->start_s < c.want_end - eps && g->end_s + frame_s_ > c.want_start + eps) c.gops.push_back(g);
  }
  const double first_trigger = c.triggers.front();
  const bool after_previous = last_id_ && c.want_start < last_end_ - eps;
  if (c.gops.empty()) {
    c.missing_lead_up_s = after_previous ? 0.0 : first_trigger - std::max(c.want_start, 0.0);
    c.truncated = at_end;
    return c;
  }
  c.start_s = c.gops.front()->start_s;
  c.end_s = c.gops.back()->end_s + frame_s_;
  for (const auto& g : c.gops) c.bytes += gop_bytes(*g);
  c.lead_up_s = std::max(0.0, first_trigger - c.start_s);
  if (after_previous && c.gops.front()->index == last_gop_ + 1) {
    c.continues = last_id_;
  } else {
    // The GOP holding want_start starts at or before it; if it is gone the ring dropped lead-up.
    c.missing_lead_up_s = std::max(0.0, c.start_s - std::max(c.want_start, 0.0));
  }
  c.truncated = at_end && c.end_s < c.want_end - eps;
  last_gop_ = c.gops.back()->index;
  last_end_ = c.end_s;
  last_id_ = c.id;
  return c;
}

}  // namespace winnow
