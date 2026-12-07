#pragma once
// Multi-object tracker: Kalman prediction per track (kalman.hpp) + IoU association solved with the
// hand-written Hungarian algorithm (hungarian.hpp). SORT-style lifecycle with timestamps:
//   - a detection that matches nothing starts a tentative track if its score >= birth_score
//   - a track is confirmed after min_hits matches; a tentative track dies on its first miss
//   - a confirmed track survives up to max_misses processed frames without a match, and never
//     longer than max_coast_s of media time (frames skipped by Stage 0 count as time, not misses)
//   - the detector's NMS is per class, so one vehicle can arrive as both "car" and "truck": overlapping
//     detections of the same family (IoU > family_nms_iou) are merged first, keeping the higher score
//   - association uses IoU, with a centre-distance fallback for boxes that moved too far to overlap
//   - association is only allowed within a class family (people, four-wheelers, two-wheelers,
//     animals), and a track's class is the score-weighted vote of the detections it matched.

#include <array>
#include <map>
#include <string>
#include <vector>

#include "winnow/detector.hpp"
#include "winnow/kalman.hpp"

namespace winnow {

// Defaults chosen by grid search (eval/winnow_eval/tune_tracker.py) on KITTI tracking tune
// sequences only: 0004 scored on Car and 0017 on Pedestrian (eval/splits/kitti_tracking*.csv),
// objective mean(MOTA, IDF1). See edge/results/README.md. Main gains: NMS at 0.5 before tracking
// (the detector often puts two same-class boxes, IoU 0.6-0.7, on one small car), the centre-distance
// fallback for fast lateral motion, and reporting the matched detection's box.
struct TrackerConfig {
  float iou_min = 0.3f;        // association gate
  // Fallback when boxes no longer overlap enough (fast lateral motion at 5-10 fps, or a new track
  // that hasn't learned its velocity yet): a pair may still match if the centres are within
  // center_gate * L (L = longer side of the predicted box) and the scales differ by at most
  // size_ratio_max.
  // Such matches always cost more than any IoU match. center_gate 0 disables the fallback.
  float center_gate = 0.75f;
  float people_center_gate = 0.0f;   // off for people: in crowds the nearest box is often someone else
  float size_ratio_max = 1.5f;
  float birth_score = 0.4f;    // detections below this can extend tracks but not start them
  float family_nms_iou = 0.5f; // cross-class NMS within a family before association (> 1 disables)
  // The same for the people family, kept separate because people in groups overlap far more than
  // vehicles; on the pedestrian tune sequence 0.5 still scored best (duplicate boxes cost more there).
  float people_nms_iou = 0.5f;
  int min_hits = 2;
  int max_misses = 10;
  double max_coast_s = 3.0;
  int image_w = 0, image_h = 0; // when set, reported boxes are clipped to the image (state is not)
  // Report the matched detection's box for tracks matched in this update (the Kalman box only while
  // coasting). A young track's Kalman box lags a fast mover; scale and scale_rate always come from
  // the filter.
  bool report_detection = true;
  KalmanNoise noise;
};

struct TrackState {
  int id = 0;
  int cls = 0;                 // voted class
  float score = 0;             // score of the last matched detection
  std::array<double, 4> box{}; // x0, y0, x1, y1 (see report_detection; clipped if image_w/h are set)
  double scale = 0, scale_rate = 0, vx = 0, vy = 0;  // from the Kalman filter
  double meas_scale = 0;       // sqrt(w*h) of the detection matched in the latest update (0 if none yet)
  int hits = 0, misses = 0;
  double first_t = 0, last_match_t = 0;
  bool confirmed = false;
  bool matched_now = false;    // matched a detection in the latest update
};

inline constexpr int kPeopleFamily = 0;

// Family per class index, from the model's class names. Unknown names get a family of their own.
std::vector<int> class_families(const std::vector<std::string>& names);

class Tracker {
 public:
  Tracker(TrackerConfig cfg, std::vector<int> families);

  // Advances every track to media time t, associates the detections (boxes in source pixels) and
  // returns all live tracks. Times must not go backwards.
  const std::vector<TrackState>& update(double t, const std::vector<Detection>& dets);

  const std::vector<TrackState>& tracks() const noexcept { return out_; }
  int tracks_started() const noexcept { return next_id_ - 1; }

 private:
  struct Track {
    TrackState s;
    BoxKalman kf;
    std::map<int, double> votes;
    std::array<double, 4> det_box{};  // the detection matched in the latest update
  };
  int family(int cls) const;

  TrackerConfig cfg_;
  std::vector<int> families_;
  std::vector<Track> tracks_;
  std::vector<TrackState> out_;
  double t_ = -1e300;
  int next_id_ = 1;
};

}  // namespace winnow
