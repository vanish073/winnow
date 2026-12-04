#pragma once
// YOLO detector on ONNX Runtime (C++ API), plus the model-independent postprocessing.
// Model output: [1, 4 + classes, anchors]; rows 0-3 are cx, cy, w, h in letterbox pixels, the rest
// are per-class scores (already sigmoid). Defaults match Ultralytics predict (conf 0.25, IoU 0.7).

#include <memory>
#include <string>
#include <vector>

#include "winnow/decode.hpp"

namespace winnow {

struct Detection {
  int cls = 0;
  float score = 0;
  float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
};

struct PostprocessConfig {
  float conf = 0.25f;
  float iou = 0.7f;
  int max_det = 300;
};

float iou(const Detection& a, const Detection& b);

// Boxes in letterbox coordinates, per-class greedy NMS, highest scores first.
std::vector<Detection> postprocess(const float* out, int channels, int anchors, const PostprocessConfig& cfg);

// Map letterbox-space boxes to source pixels, clipped to the image.
void to_source(std::vector<Detection>& dets, const Letterbox& lb, int src_w, int src_h);

// Parses Ultralytics' "names" metadata: "{0: 'pedestrian', 1: 'rider'}".
std::vector<std::string> parse_names(const std::string& meta);

struct DetectorConfig {
  int threads = 1;
  bool spin = true;  // ORT intra-op spin-waiting
  PostprocessConfig post;
};

class Detector {
 public:
  Detector(const std::string& model_path, DetectorConfig cfg);
  ~Detector();
  Detector(const Detector&) = delete;
  Detector& operator=(const Detector&) = delete;

  int input_size() const noexcept { return size_; }
  const std::vector<std::string>& names() const noexcept { return names_; }
  // `chw`: 3 x size x size floats in [0, 1]. Returns boxes in letterbox coordinates.
  std::vector<Detection> detect(std::vector<float>& chw);
  // Copy of the raw model output of the last detect() call ([channels x anchors]), for tests.
  const std::vector<float>& last_raw_output() const noexcept { return raw_; }

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
  int size_ = 640;
  std::vector<std::string> names_;
  DetectorConfig cfg_;
  std::vector<float> raw_;
};

}  // namespace winnow
