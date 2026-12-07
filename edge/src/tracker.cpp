#include "winnow/tracker.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "winnow/hungarian.hpp"

namespace winnow {

std::vector<int> class_families(const std::vector<std::string>& names) {
  const std::map<std::string, int> known = {
      {"pedestrian", kPeopleFamily}, {"rider", kPeopleFamily},            // people
      {"car", 1},        {"bus", 1},   {"truck", 1}, {"autorickshaw", 1}, // four-wheelers (and autos)
      {"two_wheeler", 2}, {"bicycle", 2},                                 // two-wheelers
      {"animal", 3}};
  std::vector<int> out;
  int next = 4;
  for (const auto& n : names) {
    auto it = known.find(n);
    out.push_back(it != known.end() ? it->second : next++);
  }
  return out;
}

Tracker::Tracker(TrackerConfig cfg, std::vector<int> families) : cfg_(cfg), families_(std::move(families)) {}

int Tracker::family(int cls) const {
  return cls >= 0 && static_cast<size_t>(cls) < families_.size() ? families_[static_cast<size_t>(cls)] : -1 - cls;
}

namespace {
double box_iou(const std::array<double, 4>& a, const Detection& d) {
  const double ix = std::max(0.0, std::min(a[2], static_cast<double>(d.x1)) - std::max(a[0], static_cast<double>(d.x0)));
  const double iy = std::max(0.0, std::min(a[3], static_cast<double>(d.y1)) - std::max(a[1], static_cast<double>(d.y0)));
  const double inter = ix * iy;
  const double ua = (a[2] - a[0]) * (a[3] - a[1]) + static_cast<double>(d.x1 - d.x0) * static_cast<double>(d.y1 - d.y0) - inter;
  return ua > 0 ? inter / ua : 0.0;
}
}  // namespace

const std::vector<TrackState>& Tracker::update(double t, const std::vector<Detection>& raw) {
  if (t < t_) throw std::invalid_argument("Tracker::update: time went backwards");
  // Cross-class NMS within each family: highest score first, drop same-family boxes overlapping a kept one.
  std::vector<Detection> sorted = raw;
  std::stable_sort(sorted.begin(), sorted.end(), [](const Detection& a, const Detection& b) { return a.score > b.score; });
  std::vector<Detection> dets;
  for (const Detection& d : sorted) {
    bool dup = false;
    for (const Detection& k : dets)
      if (family(k.cls) == family(d.cls) &&
          winnow::iou(k, d) > (family(d.cls) == kPeopleFamily ? cfg_.people_nms_iou : cfg_.family_nms_iou)) {
        dup = true;
        break;
      }
    if (!dup) dets.push_back(d);
  }
  const double dt = tracks_.empty() || t_ < -1e299 ? 0.0 : t - t_;
  t_ = t;
  // A track unmatched for longer than max_coast_s is gone, even if something now appears where it
  // would be: after that long, the prediction is no longer evidence of identity.
  std::erase_if(tracks_, [&](const Track& tr) { return t - tr.s.last_match_t > cfg_.max_coast_s; });
  for (Track& tr : tracks_) {
    tr.kf.predict(dt);
    tr.s.matched_now = false;
  }

  // Cost 1 - IoU (at most 1 - iou_min) for overlapping pairs; otherwise, within the centre gate
  // (centre distance <= center_gate x the predicted box's longer side, similar scale), a
  // cost between 1 - iou_min and 1 that grows with distance. Other pairs, and pairs across class
  // families, can't match.
  const int nt = static_cast<int>(tracks_.size()), nd = static_cast<int>(dets.size());
  std::vector<double> cost(static_cast<size_t>(nt) * static_cast<size_t>(nd), 2.0);
  std::vector<std::array<double, 4>> pred(static_cast<size_t>(nt));
  for (int i = 0; i < nt; ++i) pred[static_cast<size_t>(i)] = tracks_[static_cast<size_t>(i)].kf.box();
  for (int i = 0; i < nt; ++i)
    for (int j = 0; j < nd; ++j) {
      const Track& tr = tracks_[static_cast<size_t>(i)];
      const Detection& d = dets[static_cast<size_t>(j)];
      if (family(tr.s.cls) != family(d.cls)) continue;
      const double v = box_iou(pred[static_cast<size_t>(i)], d);
      if (v >= cfg_.iou_min) {
        cost[static_cast<size_t>(i * nd + j)] = 1.0 - v;
        continue;
      }
      const float gate = family(d.cls) == kPeopleFamily ? cfg_.people_center_gate : cfg_.center_gate;
      if (gate <= 0) continue;
      const auto& p = pred[static_cast<size_t>(i)];
      const double s = std::sqrt(std::max((p[2] - p[0]) * (p[3] - p[1]), 1e-6));
      const double sd = std::sqrt(std::max(static_cast<double>((d.x1 - d.x0) * (d.y1 - d.y0)), 1e-6));
      const double ratio = std::max(s, sd) / std::min(s, sd);
      const double dx = (p[0] + p[2]) / 2 - (d.x0 + d.x1) / 2, dy = (p[1] + p[3]) / 2 - (d.y0 + d.y1) / 2;
      const double len = std::max(p[2] - p[0], p[3] - p[1]);
      const double dist = std::sqrt(dx * dx + dy * dy) / (len * static_cast<double>(gate));
      if (dist <= 1.0 && ratio <= static_cast<double>(cfg_.size_ratio_max))
        cost[static_cast<size_t>(i * nd + j)] = (1.0 - static_cast<double>(cfg_.iou_min)) + 1e-6 + dist * static_cast<double>(cfg_.iou_min);
    }
  const std::vector<int> match = assign_gated(cost, nt, nd, 1.0 + 1e-6);

  std::vector<char> det_used(static_cast<size_t>(nd), 0);
  for (int i = 0; i < nt; ++i) {
    Track& tr = tracks_[static_cast<size_t>(i)];
    const int j = match[static_cast<size_t>(i)];
    if (j < 0) {
      ++tr.s.misses;
      continue;
    }
    const Detection& d = dets[static_cast<size_t>(j)];
    det_used[static_cast<size_t>(j)] = 1;
    tr.kf.update(d.x0, d.y0, d.x1, d.y1);
    tr.det_box = {d.x0, d.y0, d.x1, d.y1};
    tr.s.meas_scale = std::sqrt(std::max(0.0, static_cast<double>(d.x1 - d.x0) * static_cast<double>(d.y1 - d.y0)));
    tr.votes[d.cls] += d.score;
    tr.s.cls = std::max_element(tr.votes.begin(), tr.votes.end(),
                                [](const auto& a, const auto& b) { return a.second < b.second; })->first;
    tr.s.score = d.score;
    ++tr.s.hits;
    tr.s.misses = 0;
    tr.s.last_match_t = t;
    tr.s.matched_now = true;
    if (tr.s.hits >= cfg_.min_hits) tr.s.confirmed = true;
  }

  // Remove dead tracks: tentative ones on their first miss, confirmed ones after too many misses or
  // too long without a match.
  std::erase_if(tracks_, [&](const Track& tr) {
    if (tr.s.matched_now) return false;
    if (!tr.s.confirmed) return true;
    return tr.s.misses > cfg_.max_misses;
  });

  // New tentative tracks from confident unmatched detections.
  for (int j = 0; j < nd; ++j) {
    const Detection& d = dets[static_cast<size_t>(j)];
    if (det_used[static_cast<size_t>(j)] || d.score < cfg_.birth_score) continue;
    Track tr{TrackState{}, BoxKalman(d.x0, d.y0, d.x1, d.y1, cfg_.noise), {}, {d.x0, d.y0, d.x1, d.y1}};
    tr.s.id = next_id_++;
    tr.s.cls = d.cls;
    tr.s.score = d.score;
    tr.s.hits = 1;
    tr.s.meas_scale = std::sqrt(std::max(0.0, static_cast<double>(d.x1 - d.x0) * static_cast<double>(d.y1 - d.y0)));
    tr.s.first_t = tr.s.last_match_t = t;
    tr.s.matched_now = true;
    tr.s.confirmed = cfg_.min_hits <= 1;
    tr.votes[d.cls] = d.score;
    tracks_.push_back(std::move(tr));
  }

  out_.clear();
  for (Track& tr : tracks_) {
    tr.s.box = cfg_.report_detection && tr.s.matched_now ? tr.det_box : tr.kf.box();
    if (cfg_.image_w > 0 && cfg_.image_h > 0) {
      const double w = cfg_.image_w, h = cfg_.image_h;
      tr.s.box = {std::clamp(tr.s.box[0], 0.0, w), std::clamp(tr.s.box[1], 0.0, h), std::clamp(tr.s.box[2], 0.0, w),
                  std::clamp(tr.s.box[3], 0.0, h)};
    }
    tr.s.scale = tr.kf.scale();
    tr.s.scale_rate = tr.kf.scale_rate();
    tr.s.vx = tr.kf.state()(4, 0);
    tr.s.vy = tr.kf.state()(5, 0);
    out_.push_back(tr.s);
  }
  return out_;
}

}  // namespace winnow
