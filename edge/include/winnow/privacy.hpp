#pragma once
// On-device privacy (S8): faces and licence plates are found and pixelated in every frame of a
// selected clip, which is then re-encoded (PLAN D6: cutting never re-encodes, blurring has to).
// Only selected clips are processed, at low priority, so the real-time path never waits for it.
//
// Models (edge/models/README.md):
// - faces: YuNet 2023mar (OpenCV Zoo, MIT), with its input size made dynamic so it runs on the full
//   frame instead of a 640x640 resize (small faces would vanish);
// - plates: open-image-models YOLOv9-t 640 "end2end" (NMS inside the graph). Downloaded at build time,
//   never committed or redistributed: its weights' licence and training data are not stated.
// Plates are located only to blur them, never read (docs/DATA_LICENCES.md).

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "winnow/av.hpp"
#include "winnow/decode.hpp"
#include "winnow/detector.hpp"

namespace winnow {

// plate_fallback: the plate band of a two-wheeler in which the plate model found no plate.
enum class PrivacyKind { face = 0, plate = 1, plate_fallback = 2 };
const char* kind_name(PrivacyKind k);

struct PrivacyBox {
  PrivacyKind kind = PrivacyKind::face;
  float x0 = 0, y0 = 0, x1 = 0, y1 = 0;  // source pixels
  float score = 0;
};

struct PrivacyConfig {
  std::string face_model, plate_model;
  // The vehicle detector (models/winnow_yolo11n_int8.onnx), for the two-wheeler plate fallback.
  // Empty: no fallback. The plate model doesn't find the sloped front plates of scooters and
  // motorcycles (seen on IDD d0, blur_spot_check.md), the commonest vehicles on Indian roads.
  std::string vehicle_model;
  float fallback_score = 0.3f;       // two-wheeler detections at least this confident
  float fallback_min_height = 80.0f; // and at least this tall (px); smaller plates aren't legible
  // The band blurred, as fractions of the two-wheeler box: where its front or rear plate sits.
  float band_x0 = 0.15f, band_x1 = 0.85f, band_y0 = 0.15f, band_y1 = 0.60f;
  // Auto-rickshaws carry their registration painted on the side and rear panels (IDD d1: at 65-73%
  // of the box height). Smaller autos' painted numbers aren't legible.
  float auto_min_height = 200.0f;
  float auto_x0 = 0.05f, auto_x1 = 0.95f, auto_y0 = 0.55f, auto_y1 = 0.85f;
  // YuNet's own demo uses 0.9. A shaded face on IDD d1 scored 0.352 (blur_spot_check.md); 0.3 leaves
  // a margin below it and adds about half a small false box per detected frame on IDD d0 + d1.
  float face_score = 0.3f;
  float face_nms = 0.3f;
  float plate_score = 0.25f;   // the plate model's published default
  double detect_fps = 5.0;     // detections per second of clip
  // A detection is applied to every frame within this many seconds of it. 0 = automatic: one
  // detection step plus one frame, so it reaches the neighbouring detections and a single missed
  // detection is covered by them (a hold of exactly one step fell short by rounding: BUGS #47).
  double hold_s = 0.0;
  float grow = 0.25f;          // face and plate boxes grow by this fraction of their size on every side
  int min_block = 8;           // smallest mosaic cell, pixels
  int64_t bitrate = 4'000'000; // re-encode at the reference rate (PLAN D5)
  int threads = 1;
};

// YuNet output decoding (as OpenCV's FaceDetectorYN): per stride s in {8, 16, 32} and grid cell
// (r, c) of a (pad_w / s) x (pad_h / s) grid, score = sqrt(clamp(cls) * clamp(obj)); box centre
// ((c + dx) s, (r + dy) s), size (exp(dw) s, exp(dh) s). Arrays are in the model's output order:
// cls_8, cls_16, cls_32, obj_8, ..., bbox_8 (4 per cell), ... Boxes are in input pixels.
struct YunetOutputs {
  const float* cls[3];
  const float* obj[3];
  const float* bbox[3];
};
std::vector<PrivacyBox> yunet_decode(const YunetOutputs& out, int pad_w, int pad_h, float score);

// Greedy NMS, highest scores first.
std::vector<PrivacyBox> nms(std::vector<PrivacyBox> boxes, float iou_threshold);

// Rows of the plate model's output: [batch, x0, y0, x1, y1, class, score] in letterbox pixels.
// Maps the boxes above `score` back to source pixels (clipped to the image).
std::vector<PrivacyBox> plate_decode(const float* rows, int n, const Letterbox& lb, int src_w, int src_h, float score);

// Boxes between two detections: each box of `a` is paired with the nearest box of the same kind in
// `b` (centres within `max_jump` times the larger box's longest side, sizes within a factor of 2,
// each box used once), and the pair's hull (the rectangle holding both) is returned. Applied to every
// frame between the two detections, the hull covers the object's path, so a fast mover (a rider's
// face can cross several of its own widths between detections) never slips out between them.
std::vector<PrivacyBox> bridge(const std::vector<PrivacyBox>& a, const std::vector<PrivacyBox>& b, float max_jump = 6.0f);

// Fallback bands, in source pixels: the plate band of each two-wheeler ("two_wheeler") that is
// confident and tall enough and holds no detected plate's centre, and the painted-number band of each
// confident autorickshaw at least auto_min_height tall (painted numbers are there plate or not).
std::vector<PrivacyBox> fallback_bands(const std::vector<Detection>& vehicles, const std::vector<std::string>& names,
                                       const std::vector<PrivacyBox>& plates, const PrivacyConfig& cfg);

// Left edges of the square tiles (side = frame height) the plate model runs on: one for a frame
// that isn't wider than tall, else ceil(w / h) tiles spread evenly from 0 to w - h (even pixels, so
// the chroma planes line up). 1920x1080 -> {0, 840}: they overlap by 240 px.
std::vector<int> plate_tiles(int w, int h);

// Grow a box by `grow` of its size on every side, clipped to the image.
PrivacyBox grown(const PrivacyBox& b, float grow, int w, int h);

// Pixelate a box of a YUV 4:2:0 frame in place: cells of max(min_block, longest side / 6) pixels,
// each filled with its mean. Edges are aligned to even pixels so chroma cells match luma cells.
void mosaic(AVFrame& frame, const PrivacyBox& box, int min_block);

// Anything that finds boxes to blur in a frame (the models, or a fixed source in tests).
class BoxSource {
 public:
  virtual ~BoxSource() = default;
  // Faces and plates in a decoded frame, in source pixels (not grown).
  virtual std::vector<PrivacyBox> detect(const AVFrame& frame) = 0;
};

class PrivacyDetector : public BoxSource {
 public:
  explicit PrivacyDetector(const PrivacyConfig& cfg);
  ~PrivacyDetector() override;
  PrivacyDetector(const PrivacyDetector&) = delete;
  PrivacyDetector& operator=(const PrivacyDetector&) = delete;
  std::vector<PrivacyBox> detect(const AVFrame& frame) override;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

struct BlurStats {
  int64_t frames = 0, detected_frames = 0, faces = 0, plates = 0, plate_fallbacks = 0;
  double detect_ms = 0, total_ms = 0;
  int64_t bytes_in = 0, bytes_out = 0;
  // Every detection (time in seconds from the clip start, boxes), for spot checks.
  std::vector<std::pair<double, std::vector<PrivacyBox>>> detections;
};

// Decode `in`, pixelate faces and plates in every frame, re-encode (H.264 High, libx264, 1 s GOPs,
// no B-frames, `bitrate`; the reference encoding's settings) and write `out` (MP4, faststart).
BlurStats blur_clip(const std::string& in, const std::string& out, BoxSource& det, const PrivacyConfig& cfg);

}  // namespace winnow
