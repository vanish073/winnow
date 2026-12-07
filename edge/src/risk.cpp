#include "winnow/risk.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <numbers>
#include <set>
#include <sstream>
#include <stdexcept>

namespace winnow {

const char* event_name(EventType t) {
  switch (t) {
    case EventType::closing_fast: return "closing_fast";
    case EventType::cut_in: return "cut_in";
    case EventType::pedestrian_in_path: return "pedestrian_in_path";
    case EventType::animal_on_road: return "animal_on_road";
    case EventType::wrong_side: return "wrong_side";
    case EventType::two_wheeler_weave: return "two_wheeler_weave";
  }
  return "unknown";
}

std::optional<double> Corridor::lateral(double x, double y) const {
  if (y < horizon_y || horizon_y >= 1.0) return std::nullopt;
  const double frac = std::min(1.0, (y - horizon_y) / (1.0 - horizon_y));  // 0 at the horizon, 1 at the bottom
  const double half = top_half_width + (bottom_half_width - top_half_width) * frac;
  if (!(half > 0)) return std::nullopt;
  return (x - center_x) / half;
}

namespace {
double clamp01(double v) { return std::clamp(v, 0.0, 1.0); }

// Typical real width in metres per class, for the distance estimate of the wrong_side rule.
double width_m(const std::string& name) {
  if (name == "bus" || name == "truck") return 2.5;
  if (name == "autorickshaw") return 1.4;
  if (name == "two_wheeler" || name == "bicycle") return 0.7;
  return 1.8;  // car and anything else four-wheeled
}
}  // namespace

RiskEngine::RiskEngine(RiskConfig cfg, std::vector<std::string> class_names, int image_w, int image_h)
    : cfg_(cfg), names_(std::move(class_names)), w_(image_w), h_(image_h) {
  if (image_w <= 0 || image_h <= 0) throw std::invalid_argument("RiskEngine: image size must be positive");
  if (!(cfg_.ttc_safe > cfg_.ttc_critical)) throw std::invalid_argument("RiskEngine: ttc_safe must exceed ttc_critical");
}

RiskEngine::Kind RiskEngine::kind(int cls) const {
  if (cls < 0 || static_cast<size_t>(cls) >= names_.size()) return Kind::other;
  const std::string& n = names_[static_cast<size_t>(cls)];
  if (n == "pedestrian") return Kind::pedestrian;
  if (n == "rider") return Kind::rider;
  if (n == "car" || n == "bus" || n == "truck" || n == "autorickshaw") return Kind::vehicle;
  if (n == "two_wheeler" || n == "bicycle") return Kind::two_wheeler;
  if (n == "animal") return Kind::animal;
  return Kind::other;
}

double RiskEngine::height(const TrackState& s) const { return (s.box[3] - s.box[1]) / h_; }

std::optional<double> RiskEngine::lateral(const TrackState& s) const {
  return cfg_.corridor.lateral((s.box[0] + s.box[2]) / 2 / w_, s.box[3] / h_);
}

std::optional<double> RiskEngine::ttc(const TrackState& s) const {
  double scale = s.scale, rate = s.scale_rate;
  if (!cfg_.smooth_ttc) {
    const auto it = mem_.find(s.id);
    if (it == mem_.end() || !it->second.raw_rate) return std::nullopt;
    scale = s.meas_scale;
    rate = *it->second.raw_rate;
  }
  if (!(rate > 0) || !(scale > 0)) return std::nullopt;
  return scale / rate;
}

std::array<double, kEventTypes> RiskEngine::danger(const TrackState& s, std::optional<double> ego_mps) const {
  std::array<double, kEventTypes> d{};
  const Kind k = kind(s.cls);
  const double h = height(s);
  const auto lat = lateral(s);
  const auto t2c = ttc(s);
  const auto ttc_danger = [&](double t) { return clamp01((cfg_.ttc_safe - t) / (cfg_.ttc_safe - cfg_.ttc_critical)); };
  const auto proximity = [&](double lo, double hi) {
    if (h < lo) return 0.0;
    return cfg_.presence_floor + (1.0 - cfg_.presence_floor) * clamp01((h - lo) / std::max(hi - lo, 1e-9));
  };
  const auto at = [&](EventType t) -> double& { return d[static_cast<size_t>(t)]; };

  if (k != Kind::other && lat && std::abs(*lat) <= cfg_.ahead_lateral && h >= cfg_.ttc_min_height && t2c)
    at(EventType::closing_fast) =
        ttc_danger(*t2c) * (cfg_.closing_full_height > 0 ? std::min(1.0, h / cfg_.closing_full_height) : 1.0);

  if ((k == Kind::vehicle || k == Kind::two_wheeler) && lat && std::abs(*lat) <= cfg_.cut_in_inside &&
      h >= cfg_.cut_in_min_height && s.vx * *lat <= 0) {
    const auto it = mem_.find(s.id);
    bool was_outside = false;
    if (it != mem_.end())
      for (const auto& [t, l] : it->second.lateral)
        if (t >= t_ - cfg_.cut_in_window_s - 1e-9 && std::abs(l) >= cfg_.cut_in_outside) was_outside = true;
    if (was_outside) at(EventType::cut_in) = proximity(cfg_.cut_in_min_height, cfg_.cut_in_full_height);
  }

  if (k == Kind::pedestrian && lat && std::abs(*lat) <= 1.0)
    at(EventType::pedestrian_in_path) = proximity(cfg_.ped_min_height, cfg_.ped_full_height);

  if (k == Kind::animal && lat && std::abs(*lat) <= 1.0)
    at(EventType::animal_on_road) = proximity(cfg_.animal_min_height, cfg_.animal_full_height);

  if (cfg_.hfov_deg > 0 && ego_mps && (k == Kind::vehicle || k == Kind::two_wheeler) && lat && t2c &&
      h >= cfg_.wrong_side_min_height &&
      (cfg_.left_hand_traffic ? *lat <= cfg_.wrong_side_lateral : *lat >= -cfg_.wrong_side_lateral)) {
    const double focal_px = (w_ / 2) / std::tan(cfg_.hfov_deg * std::numbers::pi / 360.0);
    const double box_w = s.box[2] - s.box[0];
    if (box_w > 1) {
      const double z = focal_px * width_m(names_[static_cast<size_t>(s.cls)]) / box_w;
      const double closing = z / *t2c;
      if (closing > *ego_mps + cfg_.oncoming_margin_mps) at(EventType::wrong_side) = ttc_danger(*t2c);
    }
  }

  if (k == Kind::two_wheeler || k == Kind::rider) {
    const auto it = mem_.find(s.id);
    if (it != mem_.end() && static_cast<int>(it->second.reversals.size()) >= cfg_.weave_reversals)
      at(EventType::two_wheeler_weave) = proximity(cfg_.weave_min_height, cfg_.weave_full_height);
  }
  return d;
}

void RiskEngine::close(Machine& m, double t_end) {
  m.ev.t_end = t_end;
  finished_.push_back(m.ev);
  m = Machine{};
}

void RiskEngine::step(TrackMemory& mem, const TrackState& s, int type, double danger, double t) {
  const Hysteresis* hys[kEventTypes] = {&cfg_.closing, &cfg_.cut_in, &cfg_.pedestrian, &cfg_.animal,
                                        &cfg_.wrong_side, &cfg_.weave};
  const Hysteresis& hy = *hys[type];
  const double score = danger * cfg_.weight[type];
  Machine& m = mem.m[static_cast<size_t>(type)];
  if (!m.active) {
    if (danger >= hy.enter) {
      if (m.above == 0) m.ev = RiskEvent{static_cast<EventType>(type), s.id, s.cls, t, t, t, score};
      ++m.above;
      if (score > m.ev.score) {
        m.ev.score = score;
        m.ev.t_peak = t;
      }
      m.ev.t_end = t;
      m.ev.cls = s.cls;
      if (m.above >= hy.enter_frames) {
        m.active = true;
        m.below = 0;
      }
    } else {
      m.above = 0;
    }
    return;
  }
  m.ev.cls = s.cls;
  if (score > m.ev.score) {
    m.ev.score = score;
    m.ev.t_peak = t;
  }
  if (danger < hy.exit) {
    if (++m.below >= hy.exit_frames) close(m, m.ev.t_end);
  } else {
    m.below = 0;
    m.ev.t_end = t;
  }
}

double RiskEngine::update(double t, const std::vector<TrackState>& tracks, std::optional<double> ego_mps) {
  if (t < t_) throw std::invalid_argument("RiskEngine::update: time went backwards");
  t_ = t;
  std::set<int> live;
  for (const TrackState& s : tracks) {
    live.insert(s.id);
    if (!s.confirmed || !s.matched_now) continue;
    TrackMemory& mem = mem_[s.id];
    // Unfiltered scale rate: finite difference with the previous matched detection.
    mem.raw_rate.reset();
    if (mem.last_meas && t > mem.last_meas->first && mem.last_meas->second > 0)
      mem.raw_rate = (s.meas_scale - mem.last_meas->second) / (t - mem.last_meas->first);
    mem.last_meas = std::make_pair(t, s.meas_scale);
    if (const auto lat = lateral(s)) mem.lateral.emplace_back(t, *lat);
    while (!mem.lateral.empty() && mem.lateral.front().first < t - cfg_.cut_in_window_s - 1e-9) mem.lateral.pop_front();
    const double box_w = s.box[2] - s.box[0];
    const double v = box_w > 1 ? s.vx / box_w : 0.0;
    const int dir = v >= cfg_.weave_min_speed ? 1 : (v <= -cfg_.weave_min_speed ? -1 : 0);
    if (dir != 0) {
      if (mem.direction != 0 && dir != mem.direction) mem.reversals.push_back(t);
      mem.direction = dir;
    }
    while (!mem.reversals.empty() && mem.reversals.front() < t - cfg_.weave_window_s - 1e-9) mem.reversals.pop_front();
    mem.last_t = t;
    if (s.hits < cfg_.min_hits) continue;
    const auto d = danger(s, ego_mps);
    for (int type = 0; type < kEventTypes; ++type)
      if (cfg_.enabled[type]) step(mem, s, type, d[static_cast<size_t>(type)], t);
  }
  // Tracks the tracker dropped: their open events end at their last evaluated frame.
  for (auto it = mem_.begin(); it != mem_.end();) {
    if (live.count(it->first)) {
      ++it;
      continue;
    }
    for (Machine& m : it->second.m)
      if (m.active) close(m, m.ev.t_end);
    it = mem_.erase(it);
  }
  double risk = 0;
  for (const auto& [id, mem] : mem_)
    for (const Machine& m : mem.m)
      if (m.active) risk = std::max(risk, m.ev.score);
  return risk;
}

std::vector<RiskEvent> RiskEngine::take_finished() {
  std::vector<RiskEvent> out;
  out.swap(finished_);
  return out;
}

std::vector<RiskEvent> RiskEngine::finish() {
  for (auto& [id, mem] : mem_)
    for (Machine& m : mem.m)
      if (m.active) close(m, m.ev.t_end);
  mem_.clear();
  return take_finished();
}

bool risk_option(const std::string& name, const std::string& value, RiskConfig& c) {
  if (name.rfind("--risk-", 0) != 0) return false;
  const std::string key = name.substr(7);
  const auto num = [&] {
    size_t used = 0;
    const double v = std::stod(value, &used);
    if (used != value.size()) throw std::invalid_argument(name);
    return v;
  };
  const auto all_hys = [&](const std::function<void(Hysteresis&)>& f) {
    for (Hysteresis* h : {&c.closing, &c.cut_in, &c.pedestrian, &c.animal, &c.wrong_side, &c.weave}) f(*h);
  };
  const std::map<std::string, double*> doubles = {
      {"horizon", &c.corridor.horizon_y}, {"center-x", &c.corridor.center_x},
      {"bottom-half-width", &c.corridor.bottom_half_width}, {"top-half-width", &c.corridor.top_half_width},
      {"ttc-safe", &c.ttc_safe}, {"ttc-critical", &c.ttc_critical}, {"ttc-min-height", &c.ttc_min_height},
      {"ahead-lateral", &c.ahead_lateral}, {"closing-full-height", &c.closing_full_height}, {"cut-in-window", &c.cut_in_window_s},
      {"cut-in-outside", &c.cut_in_outside}, {"cut-in-inside", &c.cut_in_inside},
      {"cut-in-min-height", &c.cut_in_min_height}, {"cut-in-full-height", &c.cut_in_full_height},
      {"ped-min-height", &c.ped_min_height}, {"ped-full-height", &c.ped_full_height},
      {"animal-min-height", &c.animal_min_height}, {"animal-full-height", &c.animal_full_height},
      {"hfov", &c.hfov_deg}, {"oncoming-margin", &c.oncoming_margin_mps},
      {"wrong-side-lateral", &c.wrong_side_lateral}, {"wrong-side-min-height", &c.wrong_side_min_height},
      {"weave-window", &c.weave_window_s}, {"weave-min-speed", &c.weave_min_speed},
      {"weave-min-height", &c.weave_min_height}, {"weave-full-height", &c.weave_full_height},
      {"presence-floor", &c.presence_floor}};
  if (const auto it = doubles.find(key); it != doubles.end()) {
    *it->second = num();
  } else if (key == "smooth-ttc") {
    c.smooth_ttc = num() != 0;
  } else if (key == "min-hits") {
    c.min_hits = static_cast<int>(num());
  } else if (key == "weave-reversals") {
    c.weave_reversals = static_cast<int>(num());
  } else if (key == "traffic") {
    if (value != "left" && value != "right") throw std::invalid_argument(name);
    c.left_hand_traffic = value == "left";
  } else if (key == "enter") {
    const double v = num();
    all_hys([&](Hysteresis& h) { h.enter = v; });
  } else if (key == "exit") {
    const double v = num();
    all_hys([&](Hysteresis& h) { h.exit = v; });
  } else if (key == "enter-frames") {
    const int v = static_cast<int>(num());
    all_hys([&](Hysteresis& h) { h.enter_frames = v; });
  } else if (key == "exit-frames") {
    const int v = static_cast<int>(num());
    all_hys([&](Hysteresis& h) { h.exit_frames = v; });
  } else if (key == "off" || key == "only") {
    std::set<std::string> listed;
    std::stringstream ss(value);
    for (std::string item; std::getline(ss, item, ',');) listed.insert(item);
    for (int t = 0; t < kEventTypes; ++t) {
      const bool in = listed.erase(event_name(static_cast<EventType>(t))) > 0;
      c.enabled[t] = key == "off" ? (c.enabled[t] && !in) : in;
    }
    if (!listed.empty()) throw std::invalid_argument(name + ": unknown event " + *listed.begin());
  } else if (key.rfind("weight-", 0) == 0) {
    const std::string ev = key.substr(7);
    for (int t = 0; t < kEventTypes; ++t)
      if (ev == event_name(static_cast<EventType>(t))) {
        c.weight[t] = num();
        return true;
      }
    throw std::invalid_argument(name);
  } else {
    throw std::invalid_argument("unknown option " + name);
  }
  return true;
}

}  // namespace winnow
