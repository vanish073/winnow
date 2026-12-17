#include <gtest/gtest.h>
#include <sqlite3.h>
#include <unistd.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

#include "winnow/sha256.hpp"
#include "winnow/uploader.hpp"

using namespace winnow;

namespace {
std::string hex_of(const std::string& s) { return Sha256::hex(Sha256::of(s.data(), s.size())); }

struct TempDir {
  std::filesystem::path p;
  TempDir() {
    char tmpl[] = "/tmp/winnow_upload_XXXXXX";
    p = mkdtemp(tmpl);
  }
  ~TempDir() { std::filesystem::remove_all(p); }
  std::string file(const std::string& name, const std::string& content) const {
    const auto f = p / name;
    std::ofstream(f, std::ios::binary) << content;
    return f.string();
  }
};
}  // namespace

TEST(Sha256, MatchesFips180Vectors) {
  EXPECT_EQ(hex_of(""), "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
  EXPECT_EQ(hex_of("abc"), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  EXPECT_EQ(hex_of("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"),
            "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
  Sha256 s;  // one million 'a', fed in uneven pieces
  const std::string piece(997, 'a');
  size_t left = 1'000'000;
  while (left) {
    const size_t k = std::min(left, piece.size());
    s.update(piece.data(), k);
    left -= k;
  }
  EXPECT_EQ(Sha256::hex(s.finish()), "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}

TEST(Sha256, Base64OfDigest) {
  // echo -n abc | openssl dgst -sha256 -binary | base64
  EXPECT_EQ(Sha256::base64(Sha256::of("abc", 3)), "ungWv48Bz+pBQUDeXa4iI7ADYaOWF3qctBD/YfIAFa0=");
}

TEST(Sha256, FileHashEqualsBufferHash) {
  TempDir d;
  const std::string content(300'000, 'x');
  EXPECT_EQ(sha256_file_hex(d.file("c.bin", content)), hex_of(content));
}

TEST(UploadDb, SameContentIsOneClipAndStateSurvivesReopen) {
  TempDir d;
  const auto db_path = (d.p / "q.sqlite").string();
  const auto a = d.file("a.mp4", "clip-a-bytes");
  const auto a2 = d.file("a_copy.mp4", "clip-a-bytes");
  const auto b = d.file("b.mp4", "clip-b-bytes!");
  int64_t ida, idb;
  {
    UploadDb q(db_path);
    ida = q.add(a, 0.5, false, 10);
    EXPECT_EQ(q.add(a2, 0.9, true, 20), ida);  // same contents, same clip
    idb = q.add(b, 0.7, true, 30);
    EXPECT_EQ(q.clips("pending").size(), 2u);
    Admission adm;
    adm.admitted = true;
    adm.severe = true;
    adm.density = 3.5;
    adm.reason = "severe";
    q.set_admission(idb, adm, 0);
    q.set_offset(idb, 4, true);
    EXPECT_DOUBLE_EQ(q.day_start("2026-12-07", 100), 100);
    q.book("2026-12-07", 1234);
  }
  UploadDb q(db_path);
  const auto c = q.clip(idb);
  ASSERT_TRUE(c);
  EXPECT_EQ(c->state, "admitted");
  EXPECT_TRUE(c->severe && c->created && c->button);
  EXPECT_EQ(c->offset, 4);
  EXPECT_EQ(c->bytes, 13);
  EXPECT_EQ(c->sha256, hex_of("clip-b-bytes!"));
  EXPECT_DOUBLE_EQ(q.day_start("2026-12-07", 999), 100);  // the existing day keeps its start
  EXPECT_EQ(q.booked("2026-12-07"), 1234);
  EXPECT_EQ(q.booked("2026-12-08"), 0);
  EXPECT_THROW(q.book("2026-12-08", 1), std::runtime_error);  // no row: a programming error
  q.set_done(idb, 50);
  EXPECT_EQ(q.clip(idb)->offset, 13);
  EXPECT_EQ(q.clips("pending").size(), 1u);
  EXPECT_EQ(q.clips("pending")[0].id, ida);
}

TEST(UploadDb, MetaIsKeptAndAnS9QueueGainsTheColumn) {
  TempDir d;
  const auto db_path = (d.p / "old.sqlite").string();
  {
    // The clips table exactly as S9 created it, with one pending clip.
    sqlite3* raw = nullptr;
    ASSERT_EQ(sqlite3_open(db_path.c_str(), &raw), SQLITE_OK);
    const char* sql =
        "CREATE TABLE clips (id INTEGER PRIMARY KEY, path TEXT NOT NULL, sha256 TEXT NOT NULL UNIQUE,"
        " bytes INTEGER NOT NULL, value REAL NOT NULL, button INTEGER NOT NULL, t_cut REAL NOT NULL,"
        " state TEXT NOT NULL, severe INTEGER NOT NULL DEFAULT 0, density REAL NOT NULL DEFAULT 0, reason TEXT,"
        " threshold REAL, offset INTEGER NOT NULL DEFAULT 0, seq INTEGER NOT NULL DEFAULT -1,"
        " created INTEGER NOT NULL DEFAULT 0, t_done REAL);"
        "INSERT INTO clips (path, sha256, bytes, value, button, t_cut, state) VALUES ('x.mp4', 'abc', 3, 0.5, 0, 1, 'pending');";
    ASSERT_EQ(sqlite3_exec(raw, sql, nullptr, nullptr, nullptr), SQLITE_OK);
    sqlite3_close(raw);
  }
  const auto f = d.file("n.mp4", "new-clip");
  {
    UploadDb q(db_path);
    const auto old = q.clips("pending");
    ASSERT_EQ(old.size(), 1u);
    EXPECT_EQ(old[0].meta, "");  // sent with the minimal meta, as in S9
    const int64_t id = q.add(f, 0.4, false, 2, "{\"v\":1}");
    EXPECT_EQ(q.clip(id)->meta, "{\"v\":1}");
  }
  UploadDb again(db_path);  // reopening doesn't add the column twice
  EXPECT_EQ(again.clips("pending").size(), 2u);
}

TEST(UploadDb, DefaultMetaIsVersion1WithValueAndButton) {
  QueuedClip c;
  c.id = 7;
  c.value = 0.8125;
  c.button = true;
  c.t_cut = 12.5;
  EXPECT_EQ(default_meta(c), "{\"v\":1,\"clip\":{\"value\":0.8125,\"button\":true},\"queue_id\":7,\"t_cut\":12.500}");
}

TEST(EdgeConfig, ParsesVersionAndThresholdAndRefusesTheRest) {
  const auto c = parse_config("{\"clip_threshold\": 0.45, \"version\": 2, \"other\": [1]}");
  ASSERT_TRUE(c);
  EXPECT_EQ(c->version, 2);
  EXPECT_DOUBLE_EQ(c->clip_threshold, 0.45);
  for (const char* bad : {"{}", "{\"version\":2}", "{\"clip_threshold\":0.4}", "{\"version\":0,\"clip_threshold\":0.4}",
                          "{\"version\":1.5,\"clip_threshold\":0.4}", "{\"version\":2,\"clip_threshold\":1.2}",
                          "{\"version\":2,\"clip_threshold\":\"x\"}", "not json"})
    EXPECT_FALSE(parse_config(bad)) << bad;
}

TEST(EdgeConfig, TheQueueKeepsEachVersionOnceAndReturnsTheNewest) {
  TempDir d;
  UploadDb q((d.p / "q.sqlite").string());
  EXPECT_FALSE(q.latest_config());
  q.store_config(*parse_config("{\"version\":2,\"clip_threshold\":0.5}"));
  q.store_config(*parse_config("{\"version\":1,\"clip_threshold\":0.39}"));
  q.store_config(*parse_config("{\"version\":2,\"clip_threshold\":0.9}"));  // same version again: ignored
  const auto c = q.latest_config();
  ASSERT_TRUE(c);
  EXPECT_EQ(c->version, 2);
  EXPECT_DOUBLE_EQ(c->clip_threshold, 0.5);
}

TEST(Uploader, NoServerMeansRetriesWithoutBookingPastTheBudget) {
  // Port 9 (discard) on localhost: connection refused at once. With a budget for 3 requests, the
  // loop must stop at the budget, having booked no more than it.
  TempDir d;
  UploadDb q((d.p / "q.sqlite").string());
  q.add(d.file("c.mp4", std::string(5000, 'c')), 0.9, true, 0);
  UploaderOptions o;
  o.sched.budget_bytes = 3 * 2048 + 1000;
  o.sched.request_overhead = 2048;
  o.client.base_url = "http://127.0.0.1:9";
  o.client.connect_timeout_s = 2;
  o.sleep = [](double) {};
  o.day_of = [](double) { return std::string("D"); };
  int fails = 0;
  // Severe 5000-byte clip needs more than the budget: refused at admission.
  EXPECT_EQ(run_uploader(q, o, [&](const std::string& l) { fails += l.find("\"fail\"") != std::string::npos; }),
            UploaderExit::empty);
  EXPECT_EQ(q.clips("rejected").size(), 1u);
  EXPECT_EQ(fails, 0);

  UploadDb q2((d.p / "q2.sqlite").string());
  q2.add(d.file("small.mp4", std::string(10, 's')), 0.9, true, 0);
  o.sched.budget_bytes = 10 * 2048;
  const auto r = run_uploader(q2, o, [&](const std::string& l) { fails += l.find("\"fail\"") != std::string::npos; });
  EXPECT_EQ(r, UploaderExit::budget);
  EXPECT_GE(fails, 3);
  // Every request was booked before it was tried, and no booking went past the cap.
  EXPECT_LE(q2.booked("D"), o.sched.budget_bytes);
  EXPECT_GT(q2.booked("D"), o.sched.budget_bytes - (2048 + 200));
  EXPECT_EQ(q2.clips("admitted").size(), 1u);  // still queued for tomorrow
}

#include <regex>

#include "winnow/upload_sim.hpp"

namespace {
SimTrace trace(std::vector<double> t, std::vector<double> kbps, double end) {
  SimTrace tr;
  tr.t = std::move(t);
  tr.kbps = std::move(kbps);
  tr.end = end;
  return tr;
}

SimOptions sim_opts(int64_t budget) {
  SimOptions o;
  o.sched.budget_bytes = budget;
  o.sched.request_overhead = 100;
  o.sched.chunk_bytes = 1000;
  o.sched.day_s = 100;
  o.sched.density_lo = 1e-3;
  o.sched.density_hi = 1e6;
  // These tests time the link with byte-sized budgets and clips; a minimum reserve of one real clip
  // (12 MiB) would make each whole budget reserve. The reserve's own tests are in test_scheduler.cpp.
  o.sched.reserve_min_bytes = 0;
  o.rtt_s = 0;
  o.cut_after_s = 2;
  o.retry_s = 1;
  return o;
}

std::vector<std::string> run_sim(const std::vector<SimTrace>& day, std::vector<SimClip> clips, const SimOptions& o) {
  std::vector<std::string> lines;
  run_upload_sim({day}, std::move(clips), o, [&](const std::string& l) { lines.push_back(l); });
  return lines;
}

double field(const std::string& line, const std::string& key) {
  std::smatch m;
  if (!std::regex_search(line, m, std::regex("\"" + key + "\":(-?[0-9.]+)"))) return -1;
  return std::stod(m[1]);
}
}  // namespace

TEST(UploadSim, ConstantLinkTimesRequestsExactly) {
  // 8 kbps = 1000 B/s. create (256 B), then two 1000 B chunks: done at 0.256 + 1 + 1.
  const auto lines = run_sim({trace({0, 50}, {8, 8}, 100)}, {{0, 0, {1, 0.5, 2000, false}}}, sim_opts(1 << 20));
  const auto done = std::find_if(lines.begin(), lines.end(), [](auto& l) { return l.find("\"done\"") != l.npos; });
  ASSERT_NE(done, lines.end());
  EXPECT_NEAR(field(*done, "t"), 2.256, 1e-6);
}

TEST(UploadSim, DeadZoneCutsThenChecksTheOffsetAndResends) {
  // Up 0-1 s, dead 1-10 s, up again. The first chunk starts at 0.256 and is cut 2 s into the dead zone.
  const auto lines = run_sim({trace({0, 1, 10}, {8, 0, 8}, 100)}, {{0, 0, {1, 0.5, 2000, false}}}, sim_opts(1 << 20));
  std::string all;
  for (const auto& l : lines) all += l + "\n";
  EXPECT_NE(all.find("\"type\":\"cut\",\"day\":0,\"t\":3.000"), std::string::npos) << all;
  EXPECT_NE(all.find("\"req\":\"head\""), std::string::npos);
  const auto done = all.find("\"type\":\"done\"");
  ASSERT_NE(done, std::string::npos);
  // Back at 10 s + 1 s retry: head (no body), then 2 chunks.
  EXPECT_NEAR(field(all.substr(done), "t"), 13.0, 1e-6);
}

TEST(UploadSim, NeverBooksPastTheBudget) {
  std::vector<SimClip> clips;
  for (int i = 0; i < 10; ++i) clips.push_back({0, 0.1 * i, {i, 0.5, 3000, true}});  // severe: no threshold
  const int64_t budget = 9000;
  const auto lines = run_sim({trace({0, 50}, {80, 80}, 100)}, clips, sim_opts(budget));
  int requests = 0, admitted = 0, no_room = 0;
  for (const auto& l : lines) {
    if (l.find("\"request\"") != l.npos) {
      ++requests;
      EXPECT_LE(field(l, "sent_today"), budget) << l;
    }
    admitted += l.find("\"admitted\":true") != l.npos;
    no_room += l.find("\"no_room\"") != l.npos;
  }
  // Each 3000 B clip needs at most 3000 + 5 x 100 wire bytes: two fit in 9000, the rest are refused.
  EXPECT_EQ(admitted, 2);
  EXPECT_EQ(no_room, 8);
  EXPECT_EQ(requests, 2 * 4);  // create + 3 chunks each
}

TEST(UploadSim, SevereClipJumpsTheQueue) {
  // A long normal clip is uploading when a severe clip arrives at 0.5 s: the next request is the severe one's.
  auto o = sim_opts(1 << 30);
  const auto lines = run_sim({trace({0, 50}, {8, 8}, 1000)},
                             {{0, 0, {1, 0.5, 20000, false}}, {0, 0.5, {2, 0.9, 2000, false}}}, o);
  bool seen_offer = false;
  for (const auto& l : lines) {
    if (l.find("\"offer\"") != l.npos && field(l, "id") == 2) seen_offer = true;
    else if (seen_offer && l.find("\"request\"") != l.npos) {
      EXPECT_EQ(field(l, "id"), 2) << l;
      EXPECT_NE(l.find("\"severe\":true"), l.npos);
      break;
    }
  }
  EXPECT_TRUE(seen_offer);
}
