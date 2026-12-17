#include "winnow/upload_sim.hpp"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace winnow {

SimTrace read_sim_trace(const std::string& path) {
  std::ifstream f(path);
  if (!f) throw std::runtime_error("cannot open " + path);
  SimTrace tr;
  std::string line;
  std::getline(f, line);  // header
  while (std::getline(f, line)) {
    if (line.empty()) continue;
    const auto comma = line.find(',');
    if (comma == std::string::npos) throw std::runtime_error(path + ": want t_s,kbps");
    const double t = std::stod(line.substr(0, comma)), k = std::stod(line.substr(comma + 1));
    if (k < 0 || (!tr.t.empty() && t <= tr.t.back())) throw std::runtime_error(path + ": bad row " + line);
    tr.t.push_back(t);
    tr.kbps.push_back(k);
  }
  if (tr.t.size() < 2 || tr.t[0] != 0) throw std::runtime_error(path + ": need >= 2 rows starting at 0");
  tr.end = tr.t.back() + (tr.t.back() - tr.t[tr.t.size() - 2]);
  return tr;
}

namespace {

// One day's link: the traces back to back, as breakpoints.
struct Link {
  std::vector<double> t, bps;  // bytes per second from t[i] to t[i+1]
  double end = 0;
  explicit Link(const std::vector<SimTrace>& traces) {
    for (const auto& tr : traces) {
      for (size_t i = 0; i < tr.t.size(); ++i) {
        t.push_back(end + tr.t[i]);
        bps.push_back(tr.kbps[i] * 1000 / 8);
      }
      end += tr.end;
    }
  }
  size_t seg(double x) const {
    const auto it = std::upper_bound(t.begin(), t.end(), x);
    return it == t.begin() ? 0 : static_cast<size_t>(it - t.begin()) - 1;
  }
  double seg_end(size_t i) const { return i + 1 < t.size() ? t[i + 1] : end; }

  struct Transfer {
    bool ok;
    double t;      // finished (ok) or cut
    double moved;  // body bytes that crossed before a cut
  };
  // Sends `bytes` starting at t0; cut if the rate stays 0 for cut_after; fails at the end of the day.
  Transfer send(double t0, double bytes, double cut_after) const {
    double x = t0, left = bytes, dead_since = -1;
    while (x < end) {
      const size_t i = seg(x);
      const double e = seg_end(i);
      const double r = bps[i];
      if (r <= 0) {
        if (dead_since < 0) dead_since = x;
        if (e - dead_since >= cut_after) return {false, dead_since + cut_after, bytes - left};
        x = e;
        continue;
      }
      dead_since = -1;
      if (left <= 0) return {true, x, bytes};
      const double can = r * (e - x);
      if (can >= left) return {true, x + left / r, bytes};
      left -= can;
      x = e;
    }
    return {false, end, bytes - left};
  }
  // First time >= x with a nonzero rate (end if none).
  double up_after(double x) const {
    for (size_t i = seg(x); i < t.size(); ++i)
      if (bps[i] > 0) return std::max(x, t[i]);
    return end;
  }
};

struct ClipState {
  ClipItem c;
  bool created = false, synced = true, severe = false;
  int64_t offset = 0;
  int day = 0;
  double t_arrive = 0;
};

std::string fmt(const char* f, auto... args) {
  // Never cut off: a line longer than the stack buffer is formatted again into one that fits.
  char buf[1024];
  const int n = std::snprintf(buf, sizeof buf, f, args...);
  if (n < 0) throw std::runtime_error("upload-sim: format error");
  if (static_cast<size_t>(n) < sizeof buf) return std::string(buf, static_cast<size_t>(n));
  std::vector<char> big(static_cast<size_t>(n) + 1);
  std::snprintf(big.data(), big.size(), f, args...);
  return std::string(big.data(), static_cast<size_t>(n));
}

}  // namespace

void run_upload_sim(const std::vector<std::vector<SimTrace>>& days, std::vector<SimClip> clips, const SimOptions& o,
                    const std::function<void(const std::string&)>& log) {
  std::stable_sort(clips.begin(), clips.end(), [](const SimClip& a, const SimClip& b) {
    return a.day != b.day ? a.day < b.day : a.t < b.t;
  });
  UploadScheduler s(o.sched);
  std::map<int64_t, ClipState> st;
  const int64_t ovh = o.sched.request_overhead;
  size_t next_arrival = 0;
  for (int d = 0; d < static_cast<int>(days.size()); ++d) {
    const Link link(days[static_cast<size_t>(d)]);
    s.new_day(0);  // each day's clock starts at 0
    log(fmt("{\"type\":\"day\",\"day\":%d,\"drive_s\":%.1f,\"queued\":%zu}", d, link.end, s.queued()));
    double t = 0;
    bool budget_out = false;
    auto offer_until = [&](double until) {
      while (next_arrival < clips.size() && clips[next_arrival].day == d && clips[next_arrival].t <= until) {
        const SimClip& sc = clips[next_arrival++];
        const int64_t committed = s.committed();
        const int64_t committed_severe = s.committed_severe();
        const Admission a = s.offer(sc.clip, sc.t);
        st[sc.clip.id] = {sc.clip, false, true, a.severe, 0, d, sc.t};
        log(fmt("{\"type\":\"offer\",\"day\":%d,\"t\":%.3f,\"id\":%lld,\"value\":%.5f,\"bytes\":%lld,\"severe\":%s,"
                "\"admitted\":%s,\"reason\":\"%s\",\"threshold\":%.6f,\"density\":%.6f,\"committed_before\":%lld,"
                "\"committed_severe_before\":%lld,\"reserve\":%lld,\"need\":%lld,\"queued\":%zu}",
                d, sc.t, static_cast<long long>(sc.clip.id), sc.clip.value, static_cast<long long>(sc.clip.bytes),
                a.severe ? "true" : "false", a.admitted ? "true" : "false", a.reason, a.threshold, a.density,
                static_cast<long long>(committed), static_cast<long long>(committed_severe),
                static_cast<long long>(s.reserve_bytes()), static_cast<long long>(s.wire_estimate(sc.clip.bytes)), s.queued()));
      }
    };
    while (t < link.end) {
      offer_until(t);
      const auto id = budget_out ? std::nullopt : s.next();
      if (!id) {
        // Idle until the next arrival today (or the end of the day).
        double nt = link.end;
        if (next_arrival < clips.size() && clips[next_arrival].day == d) nt = std::min(nt, clips[next_arrival].t);
        if (nt <= t) nt = t + 1e-6;
        t = nt;
        continue;
      }
      ClipState& c = st.at(*id);
      // The request the client would make next, and its body.
      const char* req;
      int64_t body;
      if (!c.created) {
        req = "create";
        body = 256;
      } else if (!c.synced) {
        req = "head";
        body = 0;
      } else {
        req = "patch";
        body = std::min(o.sched.chunk_bytes, c.c.bytes - c.offset);
      }
      const int64_t need = body + ovh;
      if (!s.may_send(need)) {
        log(fmt("{\"type\":\"budget_out\",\"day\":%d,\"t\":%.3f,\"sent_today\":%lld}", d, t,
                static_cast<long long>(s.sent_today())));
        budget_out = true;
        continue;
      }
      s.on_sent(c.c.id, need, c.offset);
      log(fmt("{\"type\":\"request\",\"day\":%d,\"t\":%.3f,\"id\":%lld,\"req\":\"%s\",\"severe\":%s,\"booked\":%lld,"
              "\"sent_today\":%lld,\"budget\":%lld}",
              d, t, static_cast<long long>(c.c.id), req, c.severe ? "true" : "false", static_cast<long long>(need),
              static_cast<long long>(s.sent_today()), static_cast<long long>(o.sched.budget_bytes)));
      const double start = t + o.rtt_s / 2;
      const auto tr = link.send(start, static_cast<double>(body), o.cut_after_s);
      if (!tr.ok) {
        log(fmt("{\"type\":\"cut\",\"day\":%d,\"t\":%.3f,\"id\":%lld,\"req\":\"%s\",\"moved\":%.0f}", d, tr.t,
                static_cast<long long>(c.c.id), req, tr.moved));
        c.synced = !c.created ? true : false;  // a cut create is simply retried; otherwise ask for the offset
        t = link.up_after(tr.t) + o.retry_s;
        continue;
      }
      t = tr.t + o.rtt_s / 2;
      if (!c.created) {
        c.created = true;
      } else if (!c.synced) {
        c.synced = true;
      } else {
        c.offset += body;
        s.on_sent(c.c.id, 0, c.offset);
        if (c.offset >= c.c.bytes) {
          s.on_done(c.c.id);
          log(fmt("{\"type\":\"done\",\"day\":%d,\"t\":%.3f,\"id\":%lld,\"arrival_day\":%d,\"arrival_t\":%.3f,"
                  "\"severe\":%s,\"value\":%.5f}",
                  d, t, static_cast<long long>(c.c.id), c.day, c.t_arrive, c.severe ? "true" : "false", c.c.value));
        }
      }
    }
    offer_until(link.end + 1e9);  // clips cut at the very end of the day
    log(fmt("{\"type\":\"day_end\",\"day\":%d,\"sent_today\":%lld,\"budget\":%lld,\"queued\":%zu}", d,
            static_cast<long long>(s.sent_today()), static_cast<long long>(o.sched.budget_bytes), s.queued()));
  }
}

}  // namespace winnow
