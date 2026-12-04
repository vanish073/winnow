#include "winnow/detector.hpp"

#include <onnxruntime_cxx_api.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <regex>
#include <stdexcept>

namespace winnow {

float iou(const Detection& a, const Detection& b) {
  const float ix = std::max(0.0f, std::min(a.x1, b.x1) - std::max(a.x0, b.x0));
  const float iy = std::max(0.0f, std::min(a.y1, b.y1) - std::max(a.y0, b.y0));
  const float inter = ix * iy;
  const float uni = (a.x1 - a.x0) * (a.y1 - a.y0) + (b.x1 - b.x0) * (b.y1 - b.y0) - inter;
  return uni > 0 ? inter / uni : 0.0f;
}

std::vector<Detection> postprocess(const float* out, int channels, int anchors, const PostprocessConfig& cfg) {
  const int classes = channels - 4;
  if (classes <= 0) throw std::invalid_argument("model output has no class rows");
  const auto at = [&](int row, int a) { return out[static_cast<size_t>(row) * static_cast<size_t>(anchors) + static_cast<size_t>(a)]; };
  std::vector<Detection> cand;
  for (int a = 0; a < anchors; ++a) {
    int best = 0;
    float s = at(4, a);
    for (int c = 1; c < classes; ++c) {
      const float v = at(4 + c, a);
      if (v > s) { s = v; best = c; }
    }
    if (!(s > cfg.conf)) continue;  // strict, as Ultralytics: score > conf
    const float cx = at(0, a), cy = at(1, a), w = at(2, a), h = at(3, a);
    cand.push_back({best, s, cx - w / 2, cy - h / 2, cx + w / 2, cy + h / 2});
  }
  std::stable_sort(cand.begin(), cand.end(), [](const Detection& x, const Detection& y) { return x.score > y.score; });
  std::vector<Detection> keep;
  for (const Detection& d : cand) {
    if (static_cast<int>(keep.size()) >= cfg.max_det) break;
    const bool suppressed = std::any_of(keep.begin(), keep.end(),
                                        [&](const Detection& k) { return k.cls == d.cls && iou(k, d) > cfg.iou; });
    if (!suppressed) keep.push_back(d);
  }
  return keep;
}

void to_source(std::vector<Detection>& dets, const Letterbox& lb, int src_w, int src_h) {
  const auto clamp = [](double v, int hi) { return static_cast<float>(std::clamp(v, 0.0, static_cast<double>(hi))); };
  for (Detection& d : dets) {
    d.x0 = clamp(lb.to_src_x(d.x0), src_w);
    d.x1 = clamp(lb.to_src_x(d.x1), src_w);
    d.y0 = clamp(lb.to_src_y(d.y0), src_h);
    d.y1 = clamp(lb.to_src_y(d.y1), src_h);
  }
}

std::vector<std::string> parse_names(const std::string& meta) {
  static const std::regex item(R"((\d+)\s*:\s*'([^']*)')");
  std::vector<std::pair<int, std::string>> found;
  for (auto it = std::sregex_iterator(meta.begin(), meta.end(), item); it != std::sregex_iterator(); ++it)
    found.emplace_back(std::stoi((*it)[1]), (*it)[2]);
  std::vector<std::string> names(found.size());
  for (auto& [i, n] : found) {
    if (i < 0 || static_cast<size_t>(i) >= names.size() || !names[static_cast<size_t>(i)].empty())
      throw std::invalid_argument("names metadata is not a dense 0..n-1 map: " + meta);
    names[static_cast<size_t>(i)] = n;
  }
  return names;
}

namespace {
// ONNX Runtime's Linux packages ship Microsoft telemetry, on by default: it queues events (including
// local file paths) in ~/.cache/Microsoft/DeveloperTools/.onnxruntime/ for upload. ORT reads
// ORT_DISABLE_TELEMETRY when its environment is created, so set it first; then disable events too.
Ort::Env make_env() {
  ::setenv("ORT_DISABLE_TELEMETRY", "1", 1);
  Ort::Env env{ORT_LOGGING_LEVEL_WARNING, "winnow"};
  env.DisableTelemetryEvents();
  return env;
}
}  // namespace

struct Detector::Impl {
  Ort::Env env = make_env();
  Ort::Session session{nullptr};
  Ort::MemoryInfo mem = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
  std::string in_name, out_name;
};

Detector::Detector(const std::string& model_path, DetectorConfig cfg) : impl_(std::make_unique<Impl>()), cfg_(cfg) {
  Ort::SessionOptions so;
  so.SetIntraOpNumThreads(cfg.threads);
  so.SetInterOpNumThreads(1);
  so.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
  so.AddConfigEntry("session.intra_op.allow_spinning", cfg.spin ? "1" : "0");
  impl_->session = Ort::Session(impl_->env, model_path.c_str(), so);

  Ort::AllocatorWithDefaultOptions alloc;
  impl_->in_name = impl_->session.GetInputNameAllocated(0, alloc).get();
  impl_->out_name = impl_->session.GetOutputNameAllocated(0, alloc).get();
  const auto in_shape = impl_->session.GetInputTypeInfo(0).GetTensorTypeAndShapeInfo().GetShape();
  if (in_shape.size() != 4 || in_shape[1] != 3 || in_shape[2] != in_shape[3] || in_shape[2] <= 0)
    throw std::runtime_error("expected a fixed [1,3,S,S] input");
  size_ = static_cast<int>(in_shape[2]);

  Ort::ModelMetadata meta = impl_->session.GetModelMetadata();
  Ort::AllocatedStringPtr names = meta.LookupCustomMetadataMapAllocated("names", alloc);
  if (!names) throw std::runtime_error("model has no 'names' metadata");
  names_ = parse_names(names.get());
  const auto out_shape = impl_->session.GetOutputTypeInfo(0).GetTensorTypeAndShapeInfo().GetShape();
  if (out_shape.size() != 3 || out_shape[1] != static_cast<int64_t>(4 + names_.size()))
    throw std::runtime_error("output channels don't match the class names");
}

Detector::~Detector() = default;

std::vector<Detection> Detector::detect(std::vector<float>& chw) {
  const size_t need = 3 * static_cast<size_t>(size_) * static_cast<size_t>(size_);
  if (chw.size() != need) throw std::invalid_argument("input tensor has the wrong size");
  const std::array<int64_t, 4> shape{1, 3, size_, size_};
  Ort::Value input = Ort::Value::CreateTensor<float>(impl_->mem, chw.data(), chw.size(), shape.data(), shape.size());
  const char* in_names[] = {impl_->in_name.c_str()};
  const char* out_names[] = {impl_->out_name.c_str()};
  auto outputs = impl_->session.Run(Ort::RunOptions{nullptr}, in_names, &input, 1, out_names, 1);
  const auto shape_out = outputs[0].GetTensorTypeAndShapeInfo().GetShape();
  const float* data = outputs[0].GetTensorData<float>();
  raw_.assign(data, data + static_cast<size_t>(shape_out[1] * shape_out[2]));
  return postprocess(data, static_cast<int>(shape_out[1]), static_cast<int>(shape_out[2]), cfg_.post);
}

}  // namespace winnow
