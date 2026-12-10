#include "winnow/geo.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace winnow {

GpsLog::GpsLog(std::vector<Fix> fixes, bool illustrative, double max_gap_s)
    : fixes_(std::move(fixes)), illustrative_(illustrative), max_gap_s_(max_gap_s) {
  for (size_t i = 0; i < fixes_.size(); ++i) {
    const Fix& f = fixes_[i];
    if (!std::isfinite(f.t) || !std::isfinite(f.lat) || !std::isfinite(f.lon))
      throw std::invalid_argument("gps fix " + std::to_string(i) + " is not finite");
    if (f.lat < -90 || f.lat > 90 || f.lon < -180 || f.lon > 180)
      throw std::invalid_argument("gps fix " + std::to_string(i) + " is outside WGS 84 degrees");
    if (i > 0 && f.t <= fixes_[i - 1].t)
      throw std::invalid_argument("gps fixes must be strictly increasing in time (row " + std::to_string(i) + ")");
  }
}

GpsLog GpsLog::load(const std::string& path, bool illustrative, double max_gap_s) {
  std::ifstream f(path);
  if (!f) throw std::runtime_error("can't read " + path);
  std::vector<Fix> out;
  std::string line;
  int row = 0;
  while (std::getline(f, line)) {
    ++row;
    if (line.empty() || line[0] == '#') continue;
    if (row == 1 && line.rfind("t,lat,lon", 0) == 0) continue;
    std::istringstream ss(line);
    Fix x{};
    char c1 = 0, c2 = 0;
    if (!(ss >> x.t >> c1 >> x.lat >> c2 >> x.lon) || c1 != ',' || c2 != ',')
      throw std::invalid_argument(path + ":" + std::to_string(row) + ": expected t,lat,lon");
    out.push_back(x);
  }
  return GpsLog(std::move(out), illustrative, max_gap_s);
}

std::optional<LatLon> GpsLog::at(double t) const {
  if (fixes_.empty() || !std::isfinite(t) || t < fixes_.front().t || t > fixes_.back().t) return std::nullopt;
  // First fix with time >= t.
  const auto hi = std::lower_bound(fixes_.begin(), fixes_.end(), t, [](const Fix& f, double v) { return f.t < v; });
  if (hi->t == t) return LatLon{hi->lat, hi->lon};
  const auto lo = hi - 1;
  if (hi->t - lo->t > max_gap_s_) return std::nullopt;
  const double a = (t - lo->t) / (hi->t - lo->t);
  return LatLon{lo->lat + a * (hi->lat - lo->lat), lo->lon + a * (hi->lon - lo->lon)};
}

namespace {

// Days since 1970-01-01 of a proleptic Gregorian date (H. Hinnant's days_from_civil).
int64_t days_from_civil(int64_t y, unsigned m, unsigned d) {
  y -= m <= 2;
  const int64_t era = (y >= 0 ? y : y - 399) / 400;
  const auto yoe = static_cast<unsigned>(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + static_cast<int64_t>(doe) - 719468;
}

void civil_from_days(int64_t z, int64_t& y, unsigned& m, unsigned& d) {
  z += 719468;
  const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
  const auto doe = static_cast<unsigned>(z - era * 146097);
  const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  y = static_cast<int64_t>(yoe) + era * 400;
  const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const unsigned mp = (5 * doy + 2) / 153;
  d = doy - (153 * mp + 2) / 5 + 1;
  m = mp < 10 ? mp + 3 : mp - 9;
  y += m <= 2;
}

bool leap(int64_t y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }

unsigned days_in_month(int64_t y, unsigned m) {
  static const unsigned k[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  return m == 2 && leap(y) ? 29 : k[m - 1];
}

int digits(const std::string& s, size_t pos, size_t n) {
  if (pos + n > s.size()) throw std::invalid_argument("bad RFC 3339 time: " + s);
  int v = 0;
  for (size_t i = pos; i < pos + n; ++i) {
    if (s[i] < '0' || s[i] > '9') throw std::invalid_argument("bad RFC 3339 time: " + s);
    v = v * 10 + (s[i] - '0');
  }
  return v;
}

}  // namespace

WallTime WallTime::parse(const std::string& s) {
  const auto bad = [&] { return std::invalid_argument("bad RFC 3339 time: " + s); };
  // YYYY-MM-DDTHH:MM:SS
  if (s.size() < 20 || s[4] != '-' || s[7] != '-' || (s[10] != 'T' && s[10] != 't') || s[13] != ':' || s[16] != ':')
    throw bad();
  const int y = digits(s, 0, 4), mo = digits(s, 5, 2), d = digits(s, 8, 2);
  const int h = digits(s, 11, 2), mi = digits(s, 14, 2), se = digits(s, 17, 2);
  if (mo < 1 || mo > 12 || d < 1 || d > static_cast<int>(days_in_month(y, static_cast<unsigned>(mo))) || h > 23 ||
      mi > 59 || se > 59)
    throw bad();
  size_t p = 19;
  int64_t ms = 0;
  if (p < s.size() && s[p] == '.') {
    ++p;
    const size_t start = p;
    int64_t scale = 100;
    while (p < s.size() && s[p] >= '0' && s[p] <= '9') {
      ms += (s[p] - '0') * scale;
      scale /= 10;
      ++p;
    }
    if (p == start) throw bad();
  }
  int off = 0;
  if (p < s.size() && (s[p] == 'Z' || s[p] == 'z')) {
    ++p;
  } else if (p < s.size() && (s[p] == '+' || s[p] == '-')) {
    const int sign = s[p] == '-' ? -1 : 1;
    if (p + 6 != s.size() || s[p + 3] != ':') throw bad();
    const int oh = digits(s, p + 1, 2), om = digits(s, p + 4, 2);
    if (oh > 23 || om > 59) throw bad();
    off = sign * (oh * 60 + om);
    p += 6;
  } else {
    throw bad();  // an offset is required: a local time alone names no instant
  }
  if (p != s.size()) throw bad();
  const int64_t local_s =
      days_from_civil(y, static_cast<unsigned>(mo), static_cast<unsigned>(d)) * 86400 + h * 3600 + mi * 60 + se;
  return WallTime{(local_s - static_cast<int64_t>(off) * 60) * 1000 + ms, off};
}

std::string WallTime::format() const {
  const int64_t local_ms = unix_ms + static_cast<int64_t>(offset_min) * 60000;
  int64_t days = local_ms >= 0 ? local_ms / 86400000 : -((-local_ms + 86399999) / 86400000);
  const int64_t rem = local_ms - days * 86400000;
  int64_t y = 0;
  unsigned m = 0, d = 0;
  civil_from_days(days, y, m, d);
  const int64_t h = rem / 3600000, mi = rem / 60000 % 60, se = rem / 1000 % 60, ms = rem % 1000;
  char buf[96];
  const int oa = offset_min < 0 ? -offset_min : offset_min;
  std::snprintf(buf, sizeof buf, "%04lld-%02u-%02uT%02lld:%02lld:%02lld.%03lld%c%02d:%02d", static_cast<long long>(y), m, d,
                static_cast<long long>(h), static_cast<long long>(mi), static_cast<long long>(se),
                static_cast<long long>(ms), offset_min < 0 ? '-' : '+', oa / 60, oa % 60);
  return buf;
}

WallTime WallTime::plus_seconds(double s) const {
  return WallTime{unix_ms + static_cast<int64_t>(std::llround(s * 1000.0)), offset_min};
}

std::string clip_place_json(double start, double end, const std::vector<double>& triggers, const GpsLog& gps,
                            const std::optional<WallTime>& t0) {
  std::string out;
  if (t0) out += ",\"recorded_at\":\"" + t0->plus_seconds(start).format() + "\"";
  const double at = triggers.empty() ? (start + end) / 2 : triggers.front();
  if (const auto p = gps.at(at)) {
    char buf[96];
    std::snprintf(buf, sizeof buf, ",\"location\":{\"lat\":%.7f,\"lon\":%.7f}", p->lat, p->lon);
    out += buf;
    out += std::string(",\"location_source\":\"") + (gps.illustrative() ? "illustrative" : "gps") + "\"";
  }
  return out;
}

}  // namespace winnow
