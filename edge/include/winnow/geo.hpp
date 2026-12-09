#pragma once
// Where and when a clip was recorded (docs/SEARCH.md section 1). A replay has neither a GPS nor a
// wall clock, so both are inputs: a position log over media time, and the wall time of media time 0.

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace winnow {

struct LatLon {
  double lat = 0, lon = 0;
};

// Positions over media time, from a CSV with the header "t,lat,lon" (WGS 84 degrees), sorted by t.
class GpsLog {
 public:
  struct Fix {
    double t, lat, lon;
  };
  GpsLog() = default;
  // Throws on non-finite values, latitudes outside [-90, 90], longitudes outside [-180, 180], and
  // times that are not strictly increasing.
  explicit GpsLog(std::vector<Fix> fixes, bool illustrative = false, double max_gap_s = 5.0);
  static GpsLog load(const std::string& path, bool illustrative = false, double max_gap_s = 5.0);

  // Linear interpolation between the two fixes around t. Nothing outside the log, and nothing
  // when those fixes are more than max_gap_s apart: positions are never extrapolated.
  std::optional<LatLon> at(double t) const;
  bool illustrative() const noexcept { return illustrative_; }
  bool empty() const noexcept { return fixes_.empty(); }

 private:
  std::vector<Fix> fixes_;
  bool illustrative_ = false;
  double max_gap_s_ = 5.0;
};

// A wall-clock instant with the UTC offset it was written in.
struct WallTime {
  int64_t unix_ms = 0;  // milliseconds since 1970-01-01T00:00:00Z
  int offset_min = 0;   // minutes east of UTC

  // RFC 3339 with an explicit offset ("Z" or +hh:mm / -hh:mm); fractional seconds allowed.
  // Throws std::invalid_argument for anything else, including impossible dates.
  static WallTime parse(const std::string& s);
  // RFC 3339 in this instant's own offset, with milliseconds: 2026-11-20T08:15:30.250+05:30.
  std::string format() const;
  WallTime plus_seconds(double s) const;
};

// The clip meta's place and time fields (docs/SEARCH.md section 1), as JSON members with a leading
// comma, or "" when neither input is given:
//   ,"recorded_at":"...","location":{"lat":..,"lon":..},"location_source":"gps"|"illustrative"
// The position is the one at the first trigger, or at the clip's midpoint without one.
std::string clip_place_json(double start, double end, const std::vector<double>& triggers, const GpsLog& gps,
                            const std::optional<WallTime>& t0);

}  // namespace winnow
