#pragma once
// Upload simulation (S9 gate, docs/UPLOAD.md section 4): the real UploadScheduler, a link that follows
// network traces, and the client's request pattern (create, chunks, a status check after every cut),
// over several days. Deterministic: the same inputs give the same log.
//
// Link model: piecewise-constant uplink rate from the traces (one day = its traces back to back). A
// request takes half an RTT, then its body at the link rate. If the rate stays at 0 for cut_after_s,
// the request is cut: its booked bytes are spent, and the client waits until the link is back plus
// retry_s, then asks the server for its offset (a request) before continuing. Between days the link
// is down (parked). The ledger books every request's worst case before it starts, as the client does.

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "winnow/scheduler.hpp"

namespace winnow {

struct SimTrace {
  std::vector<double> t, kbps;  // piecewise constant, t[0] = 0
  double end = 0;               // length
};

SimTrace read_sim_trace(const std::string& path);

struct SimClip {
  int day = 0;
  double t = 0;  // arrival, seconds into the day's driving
  ClipItem clip;
};

struct SimOptions {
  SchedulerConfig sched;
  double rtt_s = 0.1;
  double cut_after_s = 5;
  double retry_s = 1;
};

// days[d] = the traces driven on day d, in order. Writes one JSON line per event to `log`.
void run_upload_sim(const std::vector<std::vector<SimTrace>>& days, std::vector<SimClip> clips, const SimOptions& o,
                    const std::function<void(const std::string&)>& log);

}  // namespace winnow
