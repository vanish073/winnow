#include "winnow/uploader.hpp"

#include <curl/curl.h>
#include <fcntl.h>
#include <sqlite3.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <mutex>
#include <set>
#include <stdexcept>
#include <thread>

#include "winnow/sha256.hpp"

namespace winnow {

// ---------- SQLite ----------

namespace {

class Stmt {
 public:
  Stmt(sqlite3* db, const char* sql) : db_(db) {
    if (sqlite3_prepare_v2(db, sql, -1, &s_, nullptr) != SQLITE_OK)
      throw std::runtime_error(std::string("sqlite prepare: ") + sqlite3_errmsg(db));
  }
  ~Stmt() { sqlite3_finalize(s_); }
  Stmt(const Stmt&) = delete;
  Stmt& operator=(const Stmt&) = delete;
  Stmt& bind(int i, int64_t v) { return check(sqlite3_bind_int64(s_, i, v)); }
  Stmt& bind(int i, double v) { return check(sqlite3_bind_double(s_, i, v)); }
  Stmt& bind(int i, const std::string& v) { return check(sqlite3_bind_text(s_, i, v.c_str(), -1, SQLITE_TRANSIENT)); }
  bool step() {
    const int rc = sqlite3_step(s_);
    if (rc == SQLITE_ROW) return true;
    if (rc == SQLITE_DONE) return false;
    throw std::runtime_error(std::string("sqlite step: ") + sqlite3_errmsg(db_));
  }
  int64_t i64(int c) const { return sqlite3_column_int64(s_, c); }
  double f64(int c) const { return sqlite3_column_double(s_, c); }
  std::string text(int c) const {
    const auto* t = sqlite3_column_text(s_, c);
    return t ? reinterpret_cast<const char*>(t) : "";
  }

 private:
  Stmt& check(int rc) {
    if (rc != SQLITE_OK) throw std::runtime_error(std::string("sqlite bind: ") + sqlite3_errmsg(db_));
    return *this;
  }
  sqlite3* db_;
  sqlite3_stmt* s_ = nullptr;
};

constexpr const char* kClipCols =
    "id, path, sha256, bytes, value, button, t_cut, state, severe, density, offset, seq, created, meta";

QueuedClip read_clip(const Stmt& s) {
  QueuedClip c;
  c.id = s.i64(0);
  c.path = s.text(1);
  c.sha256 = s.text(2);
  c.bytes = s.i64(3);
  c.value = s.f64(4);
  c.button = s.i64(5) != 0;
  c.t_cut = s.f64(6);
  c.state = s.text(7);
  c.severe = s.i64(8) != 0;
  c.density = s.f64(9);
  c.offset = s.i64(10);
  c.seq = s.i64(11);
  c.created = s.i64(12) != 0;
  c.meta = s.text(13);
  return c;
}

}  // namespace

UploadDb::UploadDb(const std::string& path) {
  if (sqlite3_open_v2(path.c_str(), &db_, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX, nullptr) !=
      SQLITE_OK) {
    const std::string err = db_ ? sqlite3_errmsg(db_) : "out of memory";
    sqlite3_close(db_);
    throw std::runtime_error("open " + path + ": " + err);
  }
  sqlite3_busy_timeout(db_, 5000);
  exec("PRAGMA journal_mode=WAL");
  exec("PRAGMA synchronous=FULL");  // a booked byte is on disk before the request goes out
  exec(
      "CREATE TABLE IF NOT EXISTS clips ("
      " id INTEGER PRIMARY KEY, path TEXT NOT NULL, sha256 TEXT NOT NULL UNIQUE, bytes INTEGER NOT NULL,"
      " value REAL NOT NULL, button INTEGER NOT NULL, t_cut REAL NOT NULL, state TEXT NOT NULL,"
      " severe INTEGER NOT NULL DEFAULT 0, density REAL NOT NULL DEFAULT 0, reason TEXT, threshold REAL,"
      " offset INTEGER NOT NULL DEFAULT 0, seq INTEGER NOT NULL DEFAULT -1, created INTEGER NOT NULL DEFAULT 0,"
      " t_done REAL)");
  exec("CREATE TABLE IF NOT EXISTS ledger (day TEXT PRIMARY KEY, start_t REAL NOT NULL, booked INTEGER NOT NULL)");
  exec("CREATE TABLE IF NOT EXISTS config (version INTEGER PRIMARY KEY, clip_threshold REAL NOT NULL, body TEXT NOT NULL)");
  // S10 added the clip's meta JSON; databases from S9 get the column.
  bool has_meta = false;
  {
    Stmt cols(db_, "PRAGMA table_info(clips)");
    while (cols.step()) has_meta |= cols.text(1) == "meta";
  }
  if (!has_meta) exec("ALTER TABLE clips ADD COLUMN meta TEXT NOT NULL DEFAULT ''");
}

UploadDb::~UploadDb() { sqlite3_close(db_); }

void UploadDb::exec(const char* sql) {
  char* err = nullptr;
  if (sqlite3_exec(db_, sql, nullptr, nullptr, &err) != SQLITE_OK) {
    const std::string e = err ? err : "?";
    sqlite3_free(err);
    throw std::runtime_error(std::string("sqlite: ") + e);
  }
}

int64_t UploadDb::add(const std::string& path, double value, bool button, double t_cut, const std::string& meta) {
  const std::string sum = sha256_file_hex(path);
  const auto bytes = static_cast<int64_t>(std::filesystem::file_size(path));
  if (bytes <= 0) throw std::runtime_error(path + ": empty clip");
  Stmt ins(db_,
           "INSERT INTO clips (path, sha256, bytes, value, button, t_cut, state, meta)"
           " VALUES (?, ?, ?, ?, ?, ?, 'pending', ?) ON CONFLICT(sha256) DO NOTHING");
  ins.bind(1, path).bind(2, sum).bind(3, bytes).bind(4, value).bind(5, int64_t{button}).bind(6, t_cut).bind(7, meta);
  ins.step();
  Stmt q(db_, "SELECT id FROM clips WHERE sha256 = ?");
  q.bind(1, sum);
  if (!q.step()) throw std::runtime_error("clip vanished after insert");
  return q.i64(0);
}

std::vector<QueuedClip> UploadDb::clips(const std::string& state) const {
  Stmt s(db_, (std::string("SELECT ") + kClipCols + " FROM clips WHERE state = ? ORDER BY seq, t_cut, id").c_str());
  s.bind(1, state);
  std::vector<QueuedClip> out;
  while (s.step()) out.push_back(read_clip(s));
  return out;
}

std::optional<QueuedClip> UploadDb::clip(int64_t id) const {
  Stmt s(db_, (std::string("SELECT ") + kClipCols + " FROM clips WHERE id = ?").c_str());
  s.bind(1, id);
  if (!s.step()) return std::nullopt;
  return read_clip(s);
}

void UploadDb::set_admission(int64_t id, const Admission& a, int64_t seq) {
  Stmt s(db_,
         "UPDATE clips SET state = ?, severe = ?, density = ?, reason = ?, threshold = ?, seq = ? WHERE id = ?");
  s.bind(1, std::string(a.admitted ? "admitted" : "rejected"))
      .bind(2, int64_t{a.severe})
      .bind(3, a.density)
      .bind(4, std::string(a.reason))
      .bind(5, a.threshold)
      .bind(6, seq)
      .bind(7, id);
  s.step();
}

void UploadDb::set_offset(int64_t id, int64_t offset, bool created) {
  Stmt s(db_, "UPDATE clips SET offset = ?, created = ? WHERE id = ?");
  s.bind(1, offset).bind(2, int64_t{created}).bind(3, id);
  s.step();
}

void UploadDb::set_done(int64_t id, double t) {
  Stmt s(db_, "UPDATE clips SET state = 'done', offset = bytes, t_done = ? WHERE id = ?");
  s.bind(1, t).bind(2, id);
  s.step();
}

int64_t UploadDb::booked(const std::string& day) const {
  Stmt s(db_, "SELECT booked FROM ledger WHERE day = ?");
  s.bind(1, day);
  return s.step() ? s.i64(0) : 0;
}

double UploadDb::day_start(const std::string& day, double now) {
  Stmt ins(db_, "INSERT INTO ledger (day, start_t, booked) VALUES (?, ?, 0) ON CONFLICT(day) DO NOTHING");
  ins.bind(1, day).bind(2, now);
  ins.step();
  Stmt q(db_, "SELECT start_t FROM ledger WHERE day = ?");
  q.bind(1, day);
  q.step();
  return q.f64(0);
}

void UploadDb::store_config(const EdgeConfig& c) {
  Stmt s(db_, "INSERT INTO config (version, clip_threshold, body) VALUES (?, ?, ?) ON CONFLICT(version) DO NOTHING");
  s.bind(1, int64_t{c.version}).bind(2, c.clip_threshold).bind(3, c.body);
  s.step();
}

std::optional<EdgeConfig> UploadDb::latest_config() const {
  Stmt s(db_, "SELECT version, clip_threshold, body FROM config ORDER BY version DESC LIMIT 1");
  if (!s.step()) return std::nullopt;
  return EdgeConfig{static_cast<int>(s.i64(0)), s.f64(1), s.text(2)};
}

namespace {
// The number after "key": in a flat JSON object, or nullopt.
std::optional<double> json_number(const std::string& json, const std::string& key) {
  const std::string k = "\"" + key + "\"";
  size_t p = json.find(k);
  if (p == std::string::npos) return std::nullopt;
  p = json.find_first_not_of(" \t\r\n", p + k.size());
  if (p == std::string::npos || json[p] != ':') return std::nullopt;
  p = json.find_first_not_of(" \t\r\n", p + 1);
  if (p == std::string::npos) return std::nullopt;
  const char* start = json.c_str() + p;
  char* end = nullptr;
  const double v = std::strtod(start, &end);
  if (end == start) return std::nullopt;
  return v;
}
}  // namespace

std::optional<EdgeConfig> parse_config(const std::string& json) {
  const auto v = json_number(json, "version");
  const auto t = json_number(json, "clip_threshold");
  if (!v || !t || *v < 1 || *v != std::floor(*v) || *v > 1e9 || !(*t > 0 && *t < 1)) return std::nullopt;
  return EdgeConfig{static_cast<int>(*v), *t, json};
}

void UploadDb::book(const std::string& day, int64_t bytes) {
  Stmt s(db_, "UPDATE ledger SET booked = booked + ? WHERE day = ?");
  s.bind(1, bytes).bind(2, day);
  s.step();
  if (sqlite3_changes(db_) != 1) throw std::runtime_error("ledger has no row for " + day);
}

// ---------- HTTP ----------

namespace {

std::once_flag curl_once;


size_t on_header(char* buf, size_t size, size_t n, void* user) {
  auto* r = static_cast<UploadReply*>(user);
  std::string line(buf, size * n);
  const auto colon = line.find(':');
  if (colon != std::string::npos) {
    std::string name = line.substr(0, colon);
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char ch) { return std::tolower(ch); });
    std::string value = line.substr(colon + 1);
    value.erase(0, value.find_first_not_of(" \t"));
    value.erase(value.find_last_not_of(" \t\r\n") + 1);
    if (name == "upload-offset") r->offset = std::stoll(value);
    if (name == "upload-complete") r->complete = value == "1";
  }
  return size * n;
}

size_t on_body(char* buf, size_t size, size_t n, void* user) {
  auto* r = static_cast<UploadReply*>(user);
  const size_t len = size * n;
  if (r->body.size() < (64u << 10)) r->body.append(buf, std::min(len, (64u << 10) - r->body.size()));
  return len;
}

// A small kernel send buffer: on a slow cellular uplink a large one only hides how far the upload
// really got, and strands more bytes when the process dies.
int small_send_buffer(void*, curl_socket_t fd, curlsocktype) {
  const int bytes = 64 << 10;
  setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &bytes, sizeof bytes);
  return CURL_SOCKOPT_OK;
}

}  // namespace

UploadClient::UploadClient(Options o) : o_(std::move(o)) {
  std::call_once(curl_once, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
  curl_ = curl_easy_init();
  if (!curl_) throw std::runtime_error("curl_easy_init failed");
}

UploadClient::~UploadClient() { curl_easy_cleanup(static_cast<CURL*>(curl_)); }

namespace {
struct Request {
  CURL* c;
  curl_slist* headers = nullptr;
  UploadReply reply;
  explicit Request(CURL* curl, const UploadClient::Options& o, const std::string& url) : c(curl) {
    curl_easy_reset(c);  // keeps the connection cache
    curl_easy_setopt(c, CURLOPT_URL, url.c_str());
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, o.connect_timeout_s);
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 1L);
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, o.stall_timeout_s);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_HEADERFUNCTION, on_header);
    curl_easy_setopt(c, CURLOPT_HEADERDATA, &reply);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, on_body);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &reply);
    curl_easy_setopt(c, CURLOPT_SOCKOPTFUNCTION, small_send_buffer);
    header("Expect:");  // no 100-continue round trip
  }
  ~Request() { curl_slist_free_all(headers); }
  void header(const std::string& h) { headers = curl_slist_append(headers, h.c_str()); }
  UploadReply run() {
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, headers);
    const CURLcode rc = curl_easy_perform(c);
    curl_off_t up = 0;
    curl_easy_getinfo(c, CURLINFO_SIZE_UPLOAD_T, &up);
    reply.body_sent = up;
    if (rc != CURLE_OK) {
      reply.status = 0;
      reply.error = curl_easy_strerror(rc);
    } else {
      curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &reply.status);
    }
    return reply;
  }
};
}  // namespace

UploadReply UploadClient::create(const std::string& id, int64_t length, const std::string& meta_json) {
  Request r(static_cast<CURL*>(curl_), o_, o_.base_url + "/v1/uploads");
  const std::string body = "{\"id\":\"" + id + "\",\"length\":" + std::to_string(length) + ",\"meta\":" + meta_json + "}";
  r.header("Content-Type: application/json");
  curl_easy_setopt(r.c, CURLOPT_POSTFIELDS, body.c_str());
  curl_easy_setopt(r.c, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(body.size()));
  return r.run();
}

UploadReply UploadClient::get_config() {
  Request r(static_cast<CURL*>(curl_), o_, o_.base_url + "/v1/config");
  return r.run();
}

UploadReply UploadClient::head(const std::string& id) {
  Request r(static_cast<CURL*>(curl_), o_, o_.base_url + "/v1/uploads/" + id);
  curl_easy_setopt(r.c, CURLOPT_NOBODY, 1L);
  return r.run();
}

UploadReply UploadClient::patch(const std::string& id, int64_t offset, const std::vector<char>& chunk) {
  Request r(static_cast<CURL*>(curl_), o_, o_.base_url + "/v1/uploads/" + id);
  r.header("Content-Type: application/offset+octet-stream");
  r.header("Upload-Offset: " + std::to_string(offset));
  r.header("Upload-Checksum: sha256 " + Sha256::base64(Sha256::of(chunk.data(), chunk.size())));
  curl_easy_setopt(r.c, CURLOPT_CUSTOMREQUEST, "PATCH");
  curl_easy_setopt(r.c, CURLOPT_POSTFIELDS, chunk.data());
  curl_easy_setopt(r.c, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(chunk.size()));
  return r.run();
}

// ---------- loop ----------

namespace {

double system_now() {
  return std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count();
}

std::string local_day(double t) {
  const auto secs = static_cast<std::time_t>(t);
  std::tm tm{};
  localtime_r(&secs, &tm);
  char buf[16];
  std::strftime(buf, sizeof buf, "%Y-%m-%d", &tm);
  return buf;
}

std::string fmt(const char* f, auto... args) {
  char buf[512];
  std::snprintf(buf, sizeof buf, f, args...);
  return buf;
}

std::vector<char> read_chunk(const std::string& path, int64_t offset, int64_t n) {
  std::vector<char> buf(static_cast<size_t>(n));
  const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
  if (fd < 0) throw std::runtime_error("cannot open " + path);
  int64_t got = 0;
  while (got < n) {
    const ssize_t k = ::pread(fd, buf.data() + got, static_cast<size_t>(n - got), offset + got);
    if (k <= 0) {
      ::close(fd);
      throw std::runtime_error("short read on " + path);
    }
    got += k;
  }
  ::close(fd);
  return buf;
}

}  // namespace

std::string default_meta(const QueuedClip& c) {
  return fmt("{\"v\":1,\"clip\":{\"value\":%.17g,\"button\":%s},\"queue_id\":%lld,\"t_cut\":%.3f}", c.value,
             c.button ? "true" : "false", static_cast<long long>(c.id), c.t_cut);
}

UploaderExit run_uploader(UploadDb& db, const UploaderOptions& opt, const std::function<void(const std::string&)>& log) {
  const auto now = opt.now ? opt.now : system_now;
  const auto day_of = opt.day_of ? opt.day_of : local_day;
  const auto sleep = opt.sleep ? opt.sleep : [](double s) { std::this_thread::sleep_for(std::chrono::duration<double>(s)); };
  UploadScheduler s(opt.sched);
  UploadClient client(opt.client);
  const int64_t overhead = opt.sched.request_overhead;

  std::string day;
  auto start_day = [&](double t) {
    day = day_of(t);
    s.new_day(db.day_start(day, t));
    s.set_sent_today(db.booked(day));
    log(fmt("{\"type\":\"day\",\"day\":\"%s\",\"booked\":%lld,\"budget\":%lld}", day.c_str(),
            static_cast<long long>(s.sent_today()), static_cast<long long>(opt.sched.budget_bytes)));
  };
  start_day(now());
  // Fetch the latest edge config first (one small GET, booked like any request).
  if (s.may_send(overhead)) {
    db.book(day, overhead);
    s.set_sent_today(db.booked(day));
    const UploadReply r = client.get_config();
    const auto cfg = r.status == 200 ? parse_config(r.body) : std::nullopt;
    if (cfg) {
      const auto had = db.latest_config();
      db.store_config(*cfg);
      log(fmt("{\"type\":\"config\",\"version\":%d,\"clip_threshold\":%.17g,\"new\":%s}", cfg->version,
              cfg->clip_threshold, !had || had->version < cfg->version ? "true" : "false"));
    } else {
      log(fmt("{\"type\":\"config_fail\",\"status\":%ld}", r.status));
    }
  }
  for (const auto& c : db.clips("admitted"))
    s.restore({c.id, c.value, c.bytes, c.button}, c.severe, c.density, c.offset, c.seq);

  std::set<int64_t> synced;  // clips whose offset was confirmed by the server in this process
  double retry = opt.retry_s;

  for (;;) {
    const double t = now();
    if (day_of(t) != day) start_day(t);
    for (const auto& c : db.clips("pending")) {
      const Admission a = s.offer({c.id, c.value, c.bytes, c.button}, t);
      db.set_admission(c.id, a, a.admitted ? s.next_seq() - 1 : -1);
      log(fmt("{\"type\":\"offer\",\"id\":%lld,\"value\":%.4f,\"bytes\":%lld,\"severe\":%s,\"admitted\":%s,"
              "\"reason\":\"%s\",\"threshold\":%.6f,\"density\":%.6f,\"committed\":%lld}",
              static_cast<long long>(c.id), c.value, static_cast<long long>(c.bytes), a.severe ? "true" : "false",
              a.admitted ? "true" : "false", a.reason, a.threshold, a.density, static_cast<long long>(s.committed())));
    }
    const auto next = s.next();
    if (!next) {
      if (opt.until_empty) return UploaderExit::empty;
      sleep(1.0);
      continue;
    }
    QueuedClip c = *db.clip(*next);

    // Books the worst case of one request before sending it; false if the budget doesn't allow it.
    auto book = [&](int64_t body) {
      const int64_t need = body + overhead;
      if (!s.may_send(need)) return false;
      db.book(day, need);
      s.on_sent(c.id, need, c.offset);
      return true;
    };
    auto budget_stop = [&]() {
      log(fmt("{\"type\":\"budget_wait\",\"day\":\"%s\",\"booked\":%lld,\"id\":%lld}", day.c_str(),
              static_cast<long long>(s.sent_today()), static_cast<long long>(c.id)));
      return opt.until_empty;
    };
    auto failed = [&](const char* what, const UploadReply& r) {
      log(fmt("{\"type\":\"fail\",\"id\":%lld,\"req\":\"%s\",\"status\":%ld,\"error\":\"%s\",\"sent\":%lld}",
              static_cast<long long>(c.id), what, r.status, r.error.c_str(), static_cast<long long>(r.body_sent)));
      synced.erase(c.id);
      sleep(retry);
      retry = std::min(retry * 2, 30.0);
    };
    auto finish = [&]() {
      db.set_done(c.id, now());
      s.on_done(c.id);
      synced.erase(c.id);
      log(fmt("{\"type\":\"done\",\"id\":%lld,\"bytes\":%lld,\"severe\":%s,\"t\":%.3f}", static_cast<long long>(c.id),
              static_cast<long long>(c.bytes), c.severe ? "true" : "false", now()));
    };

    if (!c.created) {
      const std::string meta = !c.meta.empty() ? c.meta : default_meta(c);
      if (!book(static_cast<int64_t>(meta.size()) + 128)) {
        if (budget_stop()) return UploaderExit::budget;
        sleep(60);
        continue;
      }
      const UploadReply r = client.create(c.sha256, c.bytes, meta);
      if (r.status != 200 && r.status != 201) {
        failed("create", r);
        continue;
      }
      c.offset = std::max<int64_t>(r.offset, 0);
      db.set_offset(c.id, c.offset, true);
      s.on_sent(c.id, 0, c.offset);
      synced.insert(c.id);
      retry = opt.retry_s;
      if (r.complete) finish();
      continue;
    }
    if (!synced.contains(c.id)) {
      if (!book(0)) {
        if (budget_stop()) return UploaderExit::budget;
        sleep(60);
        continue;
      }
      const UploadReply r = client.head(c.sha256);
      if (r.status == 404) {  // the server lost or discarded it: create again
        db.set_offset(c.id, 0, false);
        continue;
      }
      if (r.status != 200 || r.offset < 0) {
        failed("head", r);
        continue;
      }
      c.offset = r.offset;
      db.set_offset(c.id, c.offset, true);
      s.on_sent(c.id, 0, c.offset);
      synced.insert(c.id);
      retry = opt.retry_s;
      if (r.complete) finish();
      continue;
    }
    const int64_t n = std::min(opt.sched.chunk_bytes, c.bytes - c.offset);
    if (!book(n)) {
      if (budget_stop()) return UploaderExit::budget;
      sleep(60);
      continue;
    }
    const auto chunk = read_chunk(c.path, c.offset, n);
    const UploadReply r = client.patch(c.sha256, c.offset, chunk);
    if (r.status == 204 && r.offset >= 0) {
      c.offset = r.offset;
      db.set_offset(c.id, c.offset, true);
      s.on_sent(c.id, 0, c.offset);
      retry = opt.retry_s;
      log(fmt("{\"type\":\"chunk\",\"id\":%lld,\"offset\":%lld}", static_cast<long long>(c.id),
              static_cast<long long>(c.offset)));
      if (r.complete || c.offset >= c.bytes) finish();
    } else if (r.status == 409 && r.offset >= 0) {
      c.offset = r.offset;  // the server's offset is the truth
      db.set_offset(c.id, c.offset, true);
      s.on_sent(c.id, 0, c.offset);
      if (c.offset >= c.bytes) synced.erase(c.id);  // ask whether it is complete
    } else if (r.status == 404 || r.status == 422) {
      db.set_offset(c.id, 0, false);
      synced.erase(c.id);
      log(fmt("{\"type\":\"restart\",\"id\":%lld,\"status\":%ld}", static_cast<long long>(c.id), r.status));
    } else {
      failed("patch", r);
    }
  }
}

}  // namespace winnow
