#include "winnow/scheduler.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace winnow {

UploadScheduler::UploadScheduler(SchedulerConfig cfg) : cfg_(cfg) {
  if (cfg_.budget_bytes <= 0 || cfg_.day_s <= 0 || cfg_.chunk_bytes <= 0 || cfg_.request_overhead < 0)
    throw std::invalid_argument("scheduler: budget, day, chunk must be > 0");
  if (!(cfg_.reserve >= 0 && cfg_.reserve < 1)) throw std::invalid_argument("scheduler: reserve in [0, 1)");
  if (cfg_.reserve_min_bytes < 0) throw std::invalid_argument("scheduler: reserve_min_bytes must be >= 0");
  if (!(cfg_.density_lo > 0 && cfg_.density_hi > cfg_.density_lo))
    throw std::invalid_argument("scheduler: need 0 < density_lo < density_hi");
}

void UploadScheduler::new_day(double t) {
  day_start_ = t;
  sent_today_ = 0;
  sent_severe_today_ = 0;
}

int64_t UploadScheduler::wire_estimate(int64_t remaining) const {
  if (remaining <= 0) return 0;
  const int64_t chunks = (remaining + cfg_.chunk_bytes - 1) / cfg_.chunk_bytes;
  return remaining + (chunks + 2) * cfg_.request_overhead;  // + create and one status check
}

int64_t UploadScheduler::committed() const {
  int64_t c = sent_today_;
  for (const auto& e : queue_) c += wire_estimate(e.bytes - e.offset);
  return c;
}

int64_t UploadScheduler::committed_severe() const {
  int64_t c = sent_severe_today_;
  for (const auto& e : queue_)
    if (e.severe) c += wire_estimate(e.bytes - e.offset);
  return c;
}

int64_t UploadScheduler::reserve_bytes() const {
  const auto frac = static_cast<int64_t>(cfg_.reserve * static_cast<double>(cfg_.budget_bytes));
  return std::min(cfg_.budget_bytes, std::max(frac, cfg_.reserve_min_bytes));
}

double UploadScheduler::psi(double z) const {
  const double L = cfg_.density_lo, U = cfg_.density_hi;
  const double z0 = 1.0 / (1.0 + std::log(U / L));
  if (z <= z0) return L;
  return std::pow(U * M_E / L, std::min(z, 1.0)) * (L / M_E);
}

Admission UploadScheduler::offer(const ClipItem& c, double t) {
  if (c.bytes <= 0) throw std::invalid_argument("scheduler: clip bytes must be > 0");
  Admission a;
  a.severe = c.button || c.value >= cfg_.severity_risk;
  a.density = c.value / (static_cast<double>(c.bytes) / (1 << 20));
  const int64_t need = wire_estimate(c.bytes);
  const int64_t used = committed();
  if (a.severe) {
    a.admitted = used + need <= cfg_.budget_bytes;
    a.reason = a.admitted ? "severe" : "no_room";
  } else {
    const auto normal = static_cast<double>(cfg_.budget_bytes - reserve_bytes());
    const double z = normal > 0 ? static_cast<double>(used) / normal : 1.0;
    const double elapsed = std::clamp((t - day_start_) / cfg_.day_s, 0.0, 1.0);
    const double z_eff = std::max(0.0, z - std::max(0.0, elapsed - z));
    a.threshold = psi(z_eff);
    const double d = std::clamp(a.density, cfg_.density_lo, cfg_.density_hi);
    if (normal <= 0 || static_cast<double>(used + need) > normal) {
      a.reason = "no_room";
    } else if (d < a.threshold) {
      a.reason = "below_threshold";
    } else {
      a.admitted = true;
      a.reason = "threshold";
    }
  }
  if (a.admitted) queue_.push_back({c.id, c.bytes, 0, a.density, a.severe, seq_++});
  return a;
}

std::optional<int64_t> UploadScheduler::next() const {
  const Entry* best = nullptr;
  for (const auto& e : queue_) {
    if (!best) {
      best = &e;
      continue;
    }
    if (e.severe != best->severe) {
      if (e.severe) best = &e;
      continue;
    }
    if (e.severe ? e.seq < best->seq : (e.density > best->density || (e.density == best->density && e.seq < best->seq)))
      best = &e;
  }
  if (!best) return std::nullopt;
  return best->id;
}

void UploadScheduler::on_sent(int64_t id, int64_t wire_bytes, int64_t server_offset) {
  if (wire_bytes < 0) throw std::invalid_argument("scheduler: negative wire bytes");
  sent_today_ += wire_bytes;
  for (auto& e : queue_)
    if (e.id == id) {
      e.offset = std::clamp<int64_t>(server_offset, 0, e.bytes);
      if (e.severe) sent_severe_today_ += wire_bytes;
    }
}

void UploadScheduler::restore(const ClipItem& c, bool severe, double density, int64_t offset, int64_t seq) {
  queue_.push_back({c.id, c.bytes, std::clamp<int64_t>(offset, 0, c.bytes), density, severe, seq});
  seq_ = std::max(seq_, seq + 1);
}

void UploadScheduler::on_done(int64_t id) {
  std::erase_if(queue_, [id](const Entry& e) { return e.id == id; });
}

}  // namespace winnow
