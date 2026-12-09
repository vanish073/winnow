#pragma once
// Upload client (S9, docs/UPLOAD.md): a persistent queue and byte ledger in SQLite (PLAN D16), the
// tus-style protocol over libcurl (D11), and the loop that sends what the scheduler (D12) admits.
//
// Kill-safety: before each request, the worst-case wire bytes of that request are booked in the
// ledger and synced to disk, so a process killed in the middle of a send has already paid for it
// and the daily budget holds across restarts. The server's offset is the truth for what is uploaded;
// after any failure the client asks for it.

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "winnow/scheduler.hpp"

struct sqlite3;

namespace winnow {

struct QueuedClip {
  int64_t id = 0;
  std::string path, sha256;
  int64_t bytes = 0;
  double value = 0;
  bool button = false;
  double t_cut = 0;
  std::string state;  // pending, admitted, rejected, done
  bool severe = false;
  double density = 0;
  int64_t offset = 0;  // bytes the server held at the last answer (a hint)
  int64_t seq = -1;
  bool created = false;
  std::string meta;  // JSON sent with create (docs/INGEST.md section 2); empty = minimal meta
};

// The client's database: clips and the per-day ledger of booked wire bytes.
// The edge config the server publishes (docs/VERIFIER.md section 4).
struct EdgeConfig {
  int version = 0;
  double clip_threshold = 0;
  std::string body;  // the JSON as received
};
// Reads {"version": n, "clip_threshold": x, ...}; nullopt unless both are there, version > 0 and
// the threshold is in (0, 1).
std::optional<EdgeConfig> parse_config(const std::string& json);

// Meta sent with create for a clip queued without any (upload-add): version 1 with only the value
// and button, so the server records both (docs/INGEST.md section 2).
std::string default_meta(const QueuedClip& c);

class UploadDb {
 public:
  explicit UploadDb(const std::string& path);
  ~UploadDb();
  UploadDb(const UploadDb&) = delete;
  UploadDb& operator=(const UploadDb&) = delete;

  // Adds a clip file as pending, hashing it. The same file contents added twice is one clip:
  // returns the existing id. `meta` is the JSON sent to the server with the clip (may be empty).
  int64_t add(const std::string& path, double value, bool button, double t_cut, const std::string& meta = "");
  std::vector<QueuedClip> clips(const std::string& state) const;  // in t_cut / seq order
  std::optional<QueuedClip> clip(int64_t id) const;
  void set_admission(int64_t id, const Admission& a, int64_t seq);
  void set_offset(int64_t id, int64_t offset, bool created);
  void set_done(int64_t id, double t);

  // Ledger: booked wire bytes for a day key (e.g. 2026-12-07) and the day's start time.
  int64_t booked(const std::string& day) const;
  double day_start(const std::string& day, double now);  // creates the day's row at `now`
  void book(const std::string& day, int64_t bytes);

  // Edge configs fetched from the server; a version is stored once.
  void store_config(const EdgeConfig& c);
  std::optional<EdgeConfig> latest_config() const;

 private:
  void exec(const char* sql);
  sqlite3* db_ = nullptr;
};

// One HTTP answer from the server.
struct UploadReply {
  long status = 0;          // 0 = no answer (network error)
  std::string error;        // curl's error when status is 0
  int64_t offset = -1;      // Upload-Offset or the JSON offset, -1 if absent
  bool complete = false;
  int64_t body_sent = 0;    // request body bytes handed to the network
  std::string body;         // response body (first 64 KiB)
};


// The protocol over libcurl (one connection, reused).
class UploadClient {
 public:
  struct Options {
    std::string base_url;     // e.g. http://127.0.0.1:9090
    long connect_timeout_s = 10;
    long stall_timeout_s = 20;  // abort a request that moves no bytes for this long
  };
  explicit UploadClient(Options o);
  ~UploadClient();
  UploadClient(const UploadClient&) = delete;
  UploadClient& operator=(const UploadClient&) = delete;

  UploadReply create(const std::string& id, int64_t length, const std::string& meta_json);
  UploadReply head(const std::string& id);
  UploadReply patch(const std::string& id, int64_t offset, const std::vector<char>& chunk);
  UploadReply get_config();

 private:
  UploadReply perform();
  Options o_;
  void* curl_ = nullptr;
};

struct UploaderOptions {
  SchedulerConfig sched;
  UploadClient::Options client;
  bool until_empty = true;      // exit when nothing is pending or queued
  double retry_s = 1.0;         // wait after a failed request (doubles up to 30 s)
  // Clock and day key; tests and the simulation replace them.
  std::function<double()> now;               // seconds; default: system clock
  std::function<std::string(double)> day_of;  // default: local date YYYY-MM-DD
  std::function<void(double)> sleep;          // default: real sleep
};

enum class UploaderExit { empty = 0, budget = 4 };

// Offers pending clips to the scheduler and uploads admitted ones until the queue is empty (or the
// day's budget is spent: exit `budget`). Writes one JSON line per decision and request to `log`.
UploaderExit run_uploader(UploadDb& db, const UploaderOptions& opt, const std::function<void(const std::string&)>& log);

}  // namespace winnow
