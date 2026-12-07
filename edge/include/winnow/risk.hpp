#pragma once
// Risk rules on the tracker's output (S7), written by hand.
//
// Every processed frame, each rule turns one confirmed track into a *danger* value in [0, 1]
// (0 = rule not met). A hysteresis state machine per (rule, track) turns that noisy per-frame value
// into events: an event starts when danger >= enter for enter_frames frames in a row and ends when
// danger < exit for exit_frames frames in a row, or when the track disappears. An event's score is
// the highest danger seen while it was active, so far (it only grows, and it is known causally).
// The frame's risk is the highest score among the events active at that frame; Winnow uploads a
// clip when the risk crosses its score threshold (the knob swept for the curve, SPEC section 5).
//
// Geometry without lane detection: the ego corridor is a trapezoid in normalised image coordinates,
// from the image bottom up to a horizon line. A track's ground point is the bottom centre of its box;
// its lateral position is 0 on the corridor's centre line and +-1 on its edges (+ is right).
//
// Rules (event types from eval/SPEC.md section 6):
//   closing_fast        object ahead (in the corridor) whose time-to-contact is short
//   cut_in              vehicle that was outside the corridor moments ago and is now inside, near
//   pedestrian_in_path  pedestrian inside the corridor, near
//   animal_on_road      animal inside the corridor, near
//   wrong_side          vehicle on the ego side of the road closing faster than the ego vehicle moves
//                       (needs ego speed and the camera's field of view; off otherwise)
//   two_wheeler_weave   two-wheeler or rider near the ego vehicle reversing its lateral motion
//                       repeatedly within a short window
//
// Time-to-contact from monocular scale: s = sqrt(w*h) is proportional to 1/distance, so
// TTC = s / (ds/dt). smooth_ttc takes s and ds/dt from the track's Kalman filter; otherwise ds/dt is
// the finite difference of the measured (detected) scales between consecutive matched frames, the
// unfiltered baseline the brief asks to compare against.

#include <array>
#include <deque>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "winnow/tracker.hpp"

namespace winnow {

enum class EventType { closing_fast, cut_in, pedestrian_in_path, animal_on_road, wrong_side, two_wheeler_weave };
inline constexpr int kEventTypes = 6;
const char* event_name(EventType t);

struct Corridor {
  double center_x = 0.5;           // centre line at the image bottom, as x / W
  double horizon_y = 0.5;          // the corridor ends here (y / H); ground points above it are outside
  double bottom_half_width = 0.20; // half width at the image bottom, / W (tuned)
  double top_half_width = 0.03;    // half width at the horizon, / W
  // Lateral position of a ground point given in normalised coordinates (x / W, y / H): 0 on the
  // centre line, +-1 on the edges. nullopt above the horizon.
  std::optional<double> lateral(double x, double y) const;
};

struct Hysteresis {
  double enter = 0.2, exit = 0.1;
  int enter_frames = 2, exit_frames = 3;
};

// Defaults: chosen on the Nexar tune split in two declared grid rounds (eval/winnow_eval/tune_risk.py,
// eval/results/nexar-tune-risk-grid-r{1,2}.json, NOTES.md), objective AUC@10%. Only closing_fast
// counts toward the upload score there: the other rules still run and log their events (for the
// event inbox and the India-specific reports) but have weight 0, because Nexar has no labels for
// them and they didn't help its curve. Box heights are fractions of the image height (a proxy for
// distance that needs no camera calibration).
struct RiskConfig {
  Corridor corridor;
  bool smooth_ttc = true;
  int min_hits = 3;               // tracks need this many matched detections before any rule looks at them
  bool enabled[kEventTypes] = {true, true, true, true, true, true};

  // closing_fast: danger = clamp((ttc_safe - ttc) / (ttc_safe - ttc_critical)), for objects ahead
  // (|lateral| <= ahead_lateral) at least ttc_min_height tall.
  double ttc_safe = 4.0, ttc_critical = 0.5;   // tuned
  double ttc_min_height = 0.08;                // tuned
  double ahead_lateral = 1.0;
  // When > 0, closing danger is also scaled by min(1, height / closing_full_height), so a short TTC
  // on a near object outranks the same TTC on a far one. 0 = TTC alone.
  double closing_full_height = 0.6;            // tuned
  Hysteresis closing{0.2, 0.1, 2, 3};

  // cut_in: a vehicle at least cut_in_min_height tall, inside (|lateral| <= cut_in_inside) and
  // moving inward now, that was outside (|lateral| >= cut_in_outside) within cut_in_window_s.
  // danger = proximity between cut_in_min_height (0) and cut_in_full_height (1), floored at
  // presence_floor so a met rule always counts.
  double cut_in_window_s = 2.0, cut_in_outside = 1.2, cut_in_inside = 0.8;
  double cut_in_min_height = 0.12, cut_in_full_height = 0.45;
  Hysteresis cut_in{0.2, 0.1, 2, 3};

  // pedestrian_in_path / animal_on_road: inside |lateral| <= 1, danger = proximity from height.
  double ped_min_height = 0.10, ped_full_height = 0.40;
  Hysteresis pedestrian{0.2, 0.1, 2, 3};
  double animal_min_height = 0.06, animal_full_height = 0.30;
  Hysteresis animal{0.2, 0.1, 2, 3};

  // wrong_side: distance Z = focal * width_m / box width; closing speed = Z / TTC. Oncoming when
  // closing speed > ego speed + oncoming_margin_mps, on the ego side of the road: lateral <=
  // wrong_side_lateral in left-hand traffic (India), >= -wrong_side_lateral in right-hand traffic.
  // danger as for closing_fast. hfov_deg = 0 turns the rule off.
  double hfov_deg = 0;
  bool left_hand_traffic = true;
  double oncoming_margin_mps = 3.0;
  double wrong_side_lateral = 0.5;
  double wrong_side_min_height = 0.03;
  Hysteresis wrong_side{0.2, 0.1, 2, 3};

  // two_wheeler_weave: lateral speed |vx| / box width >= weave_min_speed counts as a direction; a
  // direction change is a reversal. At least weave_reversals reversals within weave_window_s while
  // at least weave_min_height tall. danger = proximity, floored at presence_floor.
  double weave_window_s = 3.0, weave_min_speed = 0.5;
  int weave_reversals = 2;
  double weave_min_height = 0.10, weave_full_height = 0.40;
  Hysteresis weave{0.2, 0.1, 2, 3};

  double presence_floor = 0.25;   // danger of a met presence rule at its minimum size
  // Per-type weight on the score (1 = as computed), so the single knob can rank types against each other.
  // 0 = the rule runs and logs events but never raises the frame risk.
  double weight[kEventTypes] = {1, 0, 0, 0, 0, 0};
};

struct RiskEvent {
  EventType type = EventType::closing_fast;
  int track = 0;
  int cls = 0;
  double t_start = 0, t_end = 0, t_peak = 0;
  double score = 0;
};

class RiskEngine {
 public:
  RiskEngine(RiskConfig cfg, std::vector<std::string> class_names, int image_w, int image_h);

  // One processed frame: the tracker's output at media time t (non-decreasing). Only confirmed
  // tracks matched in this frame are evaluated; a track's state machines keep their state while it
  // coasts and close when it disappears. Returns the frame's risk.
  double update(double t, const std::vector<TrackState>& tracks, std::optional<double> ego_speed_mps = std::nullopt);
  // Events that ended since the last call, in the order they ended.
  std::vector<RiskEvent> take_finished();
  // Ends every open event at the last frame's time (end of the stream) and returns all unreported events.
  std::vector<RiskEvent> finish();

  // Danger of each rule for one track at this frame, without changing any state (for tests and logs).
  std::array<double, kEventTypes> danger(const TrackState& s, std::optional<double> ego_speed_mps) const;
  // TTC the rules use for a track (seconds; nullopt when not closing or unknown). In raw mode it
  // needs the track's previous measurement, so it is meaningful during or after update().
  std::optional<double> ttc(const TrackState& s) const;

 private:
  struct Machine {
    bool active = false;
    int above = 0, below = 0;
    RiskEvent ev;
  };
  struct TrackMemory {
    std::array<Machine, kEventTypes> m;
    std::optional<std::pair<double, double>> last_meas;  // (t, measured scale) at the previous match
    std::optional<double> raw_rate;                      // finite-difference ds/dt at the latest match
    std::deque<std::pair<double, double>> lateral;       // (t, lateral) history for cut_in
    std::deque<double> reversals;                        // times of lateral direction reversals
    int direction = 0;                                   // last significant lateral direction (-1, 0, +1)
    double last_t = 0;
  };
  enum class Kind { pedestrian, rider, vehicle, two_wheeler, animal, other };
  Kind kind(int cls) const;
  double height(const TrackState& s) const;
  std::optional<double> lateral(const TrackState& s) const;
  void step(TrackMemory& mem, const TrackState& s, int type, double danger, double t);
  void close(Machine& m, double t_end);

  RiskConfig cfg_;
  std::vector<std::string> names_;
  double w_, h_;
  std::map<int, TrackMemory> mem_;
  std::vector<RiskEvent> finished_;
  double t_ = 0;
};

// Parses one --risk-* option into cfg (returns false if `name` is not a risk option). Shared by the
// replay and risk subcommands. Values are numbers, or for --risk-off a comma list of event names.
bool risk_option(const std::string& name, const std::string& value, RiskConfig& cfg);

}  // namespace winnow
