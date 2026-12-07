#include "winnow/privacy.hpp"

#include <onnxruntime_cxx_api.h>

extern "C" {
#include <libavutil/opt.h>
#include <libavutil/pixdesc.h>
}

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <deque>
#include <filesystem>
#include <stdexcept>

#include "ort_env.hpp"
#include "winnow/demux.hpp"
#include "winnow/detector.hpp"
#include "winnow/remux.hpp"

namespace winnow {

namespace {

float box_iou(const PrivacyBox& a, const PrivacyBox& b) {
  const float ix = std::max(0.0f, std::min(a.x1, b.x1) - std::max(a.x0, b.x0));
  const float iy = std::max(0.0f, std::min(a.y1, b.y1) - std::max(a.y0, b.y0));
  const float inter = ix * iy;
  const float uni = (a.x1 - a.x0) * (a.y1 - a.y0) + (b.x1 - b.x0) * (b.y1 - b.y0) - inter;
  return uni > 0 ? inter / uni : 0.0f;
}

double ms_since(std::chrono::steady_clock::time_point t0) {
  return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

constexpr std::array<int, 3> kStrides{8, 16, 32};

}  // namespace

const char* kind_name(PrivacyKind k) {
  switch (k) {
    case PrivacyKind::face: return "face";
    case PrivacyKind::plate: return "plate";
    case PrivacyKind::plate_fallback: return "plate_fallback";
  }
  return "?";
}

std::vector<PrivacyBox> fallback_bands(const std::vector<Detection>& vehicles, const std::vector<std::string>& names,
                                       const std::vector<PrivacyBox>& plates, const PrivacyConfig& cfg) {
  std::vector<PrivacyBox> out;
  for (const Detection& v : vehicles) {
    if (v.cls < 0 || static_cast<size_t>(v.cls) >= names.size()) continue;
    const std::string& name = names[static_cast<size_t>(v.cls)];
    if (name == "autorickshaw") {
      // Painted registration numbers on the side and rear panels, plate found or not.
      const float w = v.x1 - v.x0, h = v.y1 - v.y0;
      if (v.score >= cfg.fallback_score && h >= cfg.auto_min_height)
        out.push_back({PrivacyKind::plate_fallback, v.x0 + cfg.auto_x0 * w, v.y0 + cfg.auto_y0 * h,
                       v.x0 + cfg.auto_x1 * w, v.y0 + cfg.auto_y1 * h, v.score});
      continue;
    }
    if (name != "two_wheeler") continue;
    if (v.score < cfg.fallback_score || v.y1 - v.y0 < cfg.fallback_min_height) continue;
    bool has_plate = false;
    for (const PrivacyBox& p : plates) {
      const float cx = (p.x0 + p.x1) / 2, cy = (p.y0 + p.y1) / 2;
      if (p.kind == PrivacyKind::plate && cx >= v.x0 && cx <= v.x1 && cy >= v.y0 && cy <= v.y1) has_plate = true;
    }
    if (has_plate) continue;
    const float w = v.x1 - v.x0, h = v.y1 - v.y0;
    out.push_back({PrivacyKind::plate_fallback, v.x0 + cfg.band_x0 * w, v.y0 + cfg.band_y0 * h, v.x0 + cfg.band_x1 * w,
                   v.y0 + cfg.band_y1 * h, v.score});
  }
  return out;
}

std::vector<PrivacyBox> yunet_decode(const YunetOutputs& out, int pad_w, int pad_h, float score) {
  std::vector<PrivacyBox> boxes;
  for (size_t i = 0; i < kStrides.size(); ++i) {
    const int s = kStrides[i], cols = pad_w / s, rows = pad_h / s;
    for (int r = 0; r < rows; ++r)
      for (int c = 0; c < cols; ++c) {
        const size_t idx = static_cast<size_t>(r) * static_cast<size_t>(cols) + static_cast<size_t>(c);
        const float cls = std::clamp(out.cls[i][idx], 0.0f, 1.0f);
        const float obj = std::clamp(out.obj[i][idx], 0.0f, 1.0f);
        const float sc = std::sqrt(cls * obj);
        if (sc < score) continue;
        const float* b = out.bbox[i] + idx * 4;
        const float cx = (static_cast<float>(c) + b[0]) * static_cast<float>(s);
        const float cy = (static_cast<float>(r) + b[1]) * static_cast<float>(s);
        const float w = std::exp(b[2]) * static_cast<float>(s), h = std::exp(b[3]) * static_cast<float>(s);
        boxes.push_back({PrivacyKind::face, cx - w / 2, cy - h / 2, cx + w / 2, cy + h / 2, sc});
      }
  }
  return boxes;
}

std::vector<PrivacyBox> nms(std::vector<PrivacyBox> boxes, float iou_threshold) {
  std::stable_sort(boxes.begin(), boxes.end(), [](const PrivacyBox& a, const PrivacyBox& b) { return a.score > b.score; });
  std::vector<PrivacyBox> keep;
  for (const PrivacyBox& b : boxes) {
    bool ok = true;
    for (const PrivacyBox& k : keep)
      if (box_iou(b, k) > iou_threshold) {
        ok = false;
        break;
      }
    if (ok) keep.push_back(b);
  }
  return keep;
}

std::vector<PrivacyBox> plate_decode(const float* rows, int n, const Letterbox& lb, int src_w, int src_h, float score) {
  std::vector<PrivacyBox> boxes;
  const auto cx = [&](double v) { return static_cast<float>(std::clamp(v, 0.0, static_cast<double>(src_w))); };
  const auto cy = [&](double v) { return static_cast<float>(std::clamp(v, 0.0, static_cast<double>(src_h))); };
  for (int i = 0; i < n; ++i) {
    const float* r = rows + static_cast<size_t>(i) * 7;
    if (r[6] < score) continue;
    PrivacyBox b{PrivacyKind::plate, cx(lb.to_src_x(r[1])), cy(lb.to_src_y(r[2])), cx(lb.to_src_x(r[3])),
                 cy(lb.to_src_y(r[4])), r[6]};
    if (b.x1 > b.x0 && b.y1 > b.y0) boxes.push_back(b);
  }
  return boxes;
}

std::vector<PrivacyBox> bridge(const std::vector<PrivacyBox>& a, const std::vector<PrivacyBox>& b, float max_jump) {
  std::vector<PrivacyBox> out;
  std::vector<bool> used(b.size(), false);
  const auto side = [](const PrivacyBox& x) { return std::max(x.x1 - x.x0, x.y1 - x.y0); };
  for (const PrivacyBox& p : a) {
    int best = -1;
    float best_d = 0;
    for (size_t j = 0; j < b.size(); ++j) {
      const PrivacyBox& q = b[j];
      if (used[j] || q.kind != p.kind) continue;
      const float sp = side(p), sq = side(q);
      if (sp <= 0 || sq <= 0 || sp > 2 * sq || sq > 2 * sp) continue;
      const float dx = (p.x0 + p.x1 - q.x0 - q.x1) / 2, dy = (p.y0 + p.y1 - q.y0 - q.y1) / 2;
      const float d = std::sqrt(dx * dx + dy * dy);
      if (d > max_jump * std::max(sp, sq)) continue;
      if (best < 0 || d < best_d) {
        best = static_cast<int>(j);
        best_d = d;
      }
    }
    if (best < 0) continue;
    used[static_cast<size_t>(best)] = true;
    const PrivacyBox& q = b[static_cast<size_t>(best)];
    out.push_back({p.kind, std::min(p.x0, q.x0), std::min(p.y0, q.y0), std::max(p.x1, q.x1), std::max(p.y1, q.y1),
                   std::min(p.score, q.score)});
  }
  return out;
}

std::vector<int> plate_tiles(int w, int h) {
  if (w <= h) return {0};
  const int n = (w + h - 1) / h;  // 2 for 16:9
  std::vector<int> xs;
  for (int i = 0; i < n; ++i) xs.push_back((static_cast<int>(std::lround(static_cast<double>(w - h) * i / (n - 1)))) & ~1);
  return xs;
}

PrivacyBox grown(const PrivacyBox& b, float grow, int w, int h) {
  const float gx = (b.x1 - b.x0) * grow, gy = (b.y1 - b.y0) * grow;
  PrivacyBox o = b;
  o.x0 = std::max(0.0f, b.x0 - gx);
  o.y0 = std::max(0.0f, b.y0 - gy);
  o.x1 = std::min(static_cast<float>(w), b.x1 + gx);
  o.y1 = std::min(static_cast<float>(h), b.y1 + gy);
  return o;
}

void mosaic(AVFrame& f, const PrivacyBox& box, int min_block) {
  if (f.format != AV_PIX_FMT_YUV420P && f.format != AV_PIX_FMT_YUVJ420P)
    throw std::invalid_argument("mosaic: expected a YUV 4:2:0 frame");
  // Outward to even pixels, clipped to the frame (whose size is even for 4:2:0 H.264).
  const auto even_down = [](float v) { return static_cast<int>(std::floor(v / 2)) * 2; };
  const auto even_up = [](float v) { return static_cast<int>(std::ceil(v / 2)) * 2; };
  const int x0 = std::clamp(even_down(box.x0), 0, f.width & ~1), x1 = std::clamp(even_up(box.x1), 0, f.width & ~1);
  const int y0 = std::clamp(even_down(box.y0), 0, f.height & ~1), y1 = std::clamp(even_up(box.y1), 0, f.height & ~1);
  if (x1 <= x0 || y1 <= y0) return;
  int block = std::max(min_block, std::max(x1 - x0, y1 - y0) / 6);
  block += block & 1;  // even
  const auto fill = [](uint8_t* data, int stride, int bx0, int by0, int bx1, int by1) {
    uint64_t sum = 0;
    for (int y = by0; y < by1; ++y)
      for (int x = bx0; x < bx1; ++x) sum += data[static_cast<ptrdiff_t>(y) * stride + x];
    const auto n = static_cast<uint64_t>((bx1 - bx0) * (by1 - by0));
    const auto v = static_cast<uint8_t>((sum + n / 2) / n);
    for (int y = by0; y < by1; ++y)
      for (int x = bx0; x < bx1; ++x) data[static_cast<ptrdiff_t>(y) * stride + x] = v;
  };
  for (int by = y0; by < y1; by += block)
    for (int bx = x0; bx < x1; bx += block) {
      const int ex = std::min(bx + block, x1), ey = std::min(by + block, y1);
      fill(f.data[0], f.linesize[0], bx, by, ex, ey);
      fill(f.data[1], f.linesize[1], bx / 2, by / 2, ex / 2, ey / 2);
      fill(f.data[2], f.linesize[2], bx / 2, by / 2, ex / 2, ey / 2);
    }
}

struct PrivacyDetector::Impl {
  PrivacyConfig cfg;
  Ort::Env env = make_ort_env();
  Ort::MemoryInfo mem = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
  Ort::Session face{nullptr}, plate{nullptr};
  std::string face_in, plate_in, plate_out;
  std::vector<std::string> face_outs;  // cls_8..32, obj_8..32, bbox_8..32
  int plate_size = 640;
  av::SwsPtr sws;
  int sws_w = 0, sws_h = 0, sws_fmt = -1;
  std::vector<uint8_t> bgr;
  std::vector<float> face_tensor, plate_tensor;
  Letterboxer letterbox{640};
  std::unique_ptr<Detector> vehicles;  // two-wheeler plate fallback (optional)
  std::unique_ptr<Letterboxer> vehicle_lbx;
  std::vector<float> vehicle_tensor;
};

PrivacyDetector::PrivacyDetector(const PrivacyConfig& cfg) : impl_(std::make_unique<Impl>()) {
  impl_->cfg = cfg;
  const Ort::SessionOptions so = edge_session_options(cfg.threads, false);
  impl_->face = Ort::Session(impl_->env, cfg.face_model.c_str(), so);
  impl_->plate = Ort::Session(impl_->env, cfg.plate_model.c_str(), so);
  Ort::AllocatorWithDefaultOptions alloc;
  impl_->face_in = impl_->face.GetInputNameAllocated(0, alloc).get();
  for (const char* kind : {"cls", "obj", "bbox"})
    for (int s : kStrides) impl_->face_outs.push_back(std::string(kind) + "_" + std::to_string(s));
  std::vector<std::string> have;
  for (size_t i = 0; i < impl_->face.GetOutputCount(); ++i) have.push_back(impl_->face.GetOutputNameAllocated(i, alloc).get());
  for (const std::string& n : impl_->face_outs)
    if (std::find(have.begin(), have.end(), n) == have.end()) throw std::runtime_error("face model has no output " + n);
  const auto fshape = impl_->face.GetInputTypeInfo(0).GetTensorTypeAndShapeInfo().GetShape();
  if (fshape.size() != 4 || fshape[2] > 0 || fshape[3] > 0)
    throw std::runtime_error("face model needs a dynamic input size (edge/models/README.md)");

  impl_->plate_in = impl_->plate.GetInputNameAllocated(0, alloc).get();
  impl_->plate_out = impl_->plate.GetOutputNameAllocated(0, alloc).get();
  const auto pshape = impl_->plate.GetInputTypeInfo(0).GetTensorTypeAndShapeInfo().GetShape();
  if (pshape.size() != 4 || pshape[2] != pshape[3] || pshape[2] <= 0) throw std::runtime_error("plate model needs a fixed square input");
  impl_->plate_size = static_cast<int>(pshape[2]);
  impl_->letterbox = Letterboxer(impl_->plate_size);
  const auto oshape = impl_->plate.GetOutputTypeInfo(0).GetTensorTypeAndShapeInfo().GetShape();
  if (oshape.size() != 2 || oshape[1] != 7) throw std::runtime_error("plate model output must be [n, 7]");
  if (!cfg.vehicle_model.empty()) {
    DetectorConfig dc;
    dc.threads = cfg.threads;
    dc.spin = false;
    impl_->vehicles = std::make_unique<Detector>(cfg.vehicle_model, dc);
    impl_->vehicle_lbx = std::make_unique<Letterboxer>(impl_->vehicles->input_size());
  }
}

PrivacyDetector::~PrivacyDetector() = default;

std::vector<PrivacyBox> PrivacyDetector::detect(const AVFrame& f) {
  Impl& m = *impl_;
  const int w = f.width, h = f.height;
  std::vector<PrivacyBox> out;

  // Faces: full-resolution BGR, 0-255 floats, zero padding at the right and bottom to multiples of 32.
  if (!m.sws || m.sws_w != w || m.sws_h != h || m.sws_fmt != f.format) {
    m.sws.reset(sws_getContext(w, h, static_cast<AVPixelFormat>(f.format), w, h, AV_PIX_FMT_BGR24, SWS_BILINEAR,
                               nullptr, nullptr, nullptr));
    if (!m.sws) throw std::runtime_error("sws_getContext failed");
    m.sws_w = w;
    m.sws_h = h;
    m.sws_fmt = f.format;
  }
  m.bgr.resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 3);
  uint8_t* dst[1] = {m.bgr.data()};
  const int dst_stride[1] = {w * 3};
  sws_scale(m.sws.get(), f.data, f.linesize, 0, h, dst, dst_stride);
  const int pw = (w + 31) / 32 * 32, ph = (h + 31) / 32 * 32;
  const size_t plane = static_cast<size_t>(pw) * static_cast<size_t>(ph);
  m.face_tensor.assign(plane * 3, 0.0f);
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      const uint8_t* p = &m.bgr[(static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)) * 3];
      const size_t o = static_cast<size_t>(y) * static_cast<size_t>(pw) + static_cast<size_t>(x);
      m.face_tensor[o] = p[0];
      m.face_tensor[plane + o] = p[1];
      m.face_tensor[2 * plane + o] = p[2];
    }
  {
    const std::array<int64_t, 4> shape{1, 3, ph, pw};
    Ort::Value in = Ort::Value::CreateTensor<float>(m.mem, m.face_tensor.data(), m.face_tensor.size(), shape.data(), shape.size());
    const char* in_names[] = {m.face_in.c_str()};
    std::array<const char*, 9> out_names{};
    for (size_t i = 0; i < 9; ++i) out_names[i] = m.face_outs[i].c_str();
    auto res = m.face.Run(Ort::RunOptions{nullptr}, in_names, &in, 1, out_names.data(), out_names.size());
    YunetOutputs yo{};
    for (size_t i = 0; i < 3; ++i) {
      yo.cls[i] = res[i].GetTensorData<float>();
      yo.obj[i] = res[3 + i].GetTensorData<float>();
      yo.bbox[i] = res[6 + i].GetTensorData<float>();
    }
    for (PrivacyBox b : nms(yunet_decode(yo, pw, ph, m.cfg.face_score), m.cfg.face_nms)) {
      b.x0 = std::clamp(b.x0, 0.0f, static_cast<float>(w));
      b.x1 = std::clamp(b.x1, 0.0f, static_cast<float>(w));
      b.y0 = std::clamp(b.y0, 0.0f, static_cast<float>(h));
      b.y1 = std::clamp(b.y1, 0.0f, static_cast<float>(h));
      if (b.x1 > b.x0 && b.y1 > b.y0) out.push_back(b);
    }
  }

  // Plates: square tiles of the frame's height (plate_tiles(w, h)), each letterboxed to the model's
  // input as RGB in [0, 1] on grey 114 (the model's own preprocessing). One resize of a 1920x1080
  // frame to 640 leaves a 40 px plate 13 px wide, too small to find; a 1080 px tile keeps 24 px.
  std::vector<PrivacyBox> plates;
  for (const int x : plate_tiles(w, h)) {
    av::FramePtr tile(av_frame_clone(&f));
    if (!tile) throw std::bad_alloc();
    const int tw = std::min(w, h);
    tile->width = tw;
    tile->data[0] += x;
    tile->data[1] += x / 2;
    tile->data[2] += x / 2;
    const Letterbox lb = m.letterbox.run(*tile, m.plate_tensor);
    const std::array<int64_t, 4> shape{1, 3, m.plate_size, m.plate_size};
    Ort::Value in = Ort::Value::CreateTensor<float>(m.mem, m.plate_tensor.data(), m.plate_tensor.size(), shape.data(), shape.size());
    const char* in_names[] = {m.plate_in.c_str()};
    const char* out_names[] = {m.plate_out.c_str()};
    auto res = m.plate.Run(Ort::RunOptions{nullptr}, in_names, &in, 1, out_names, 1);
    const auto oshape = res[0].GetTensorTypeAndShapeInfo().GetShape();
    if (oshape.size() != 2 || oshape[1] != 7) throw std::runtime_error("plate model output must be [n, 7]");
    for (PrivacyBox b : plate_decode(res[0].GetTensorData<float>(), static_cast<int>(oshape[0]), lb, tw, h, m.cfg.plate_score)) {
      b.x0 += static_cast<float>(x);
      b.x1 += static_cast<float>(x);
      plates.push_back(b);
    }
  }
  plates = nms(std::move(plates), 0.5f);
  if (m.vehicles) {
    const Letterbox vl = m.vehicle_lbx->run(f, m.vehicle_tensor);
    std::vector<Detection> v = m.vehicles->detect(m.vehicle_tensor);
    to_source(v, vl, w, h);
    const auto bands = fallback_bands(v, m.vehicles->names(), plates, m.cfg);
    out.insert(out.end(), bands.begin(), bands.end());
  }
  out.insert(out.end(), plates.begin(), plates.end());
  return out;
}

namespace {
struct EncoderCloser {
  void operator()(AVCodecContext* p) const noexcept { avcodec_free_context(&p); }
};
}  // namespace

BlurStats blur_clip(const std::string& in, const std::string& out, BoxSource& det, const PrivacyConfig& cfg) {
  const auto t_start = std::chrono::steady_clock::now();
  BlurStats st;
  st.bytes_in = static_cast<int64_t>(std::filesystem::file_size(in));
  Demuxer dmx(in);
  Decoder dec(dmx.codecpar(), cfg.threads);
  const AVRational tb = dmx.time_base();
  const double fps = dmx.info().fps > 0 ? dmx.info().fps : 30.0;
  const int gop = std::max(1, static_cast<int>(std::lround(fps)));

  const AVCodec* codec = avcodec_find_encoder_by_name("libx264");
  if (!codec) throw std::runtime_error("libx264 encoder not available");
  std::unique_ptr<AVCodecContext, EncoderCloser> enc(avcodec_alloc_context3(codec));
  if (!enc) throw std::runtime_error("avcodec_alloc_context3 failed");
  const AVCodecParameters* par = dmx.codecpar();
  enc->width = par->width;
  enc->height = par->height;
  enc->pix_fmt = AV_PIX_FMT_YUV420P;
  enc->time_base = tb;
  enc->framerate = av_d2q(fps, 1000);
  enc->gop_size = gop;
  enc->keyint_min = gop;
  enc->max_b_frames = 0;
  enc->bit_rate = cfg.bitrate;
  enc->rc_max_rate = cfg.bitrate;
  enc->rc_buffer_size = static_cast<int>(2 * cfg.bitrate);
  enc->thread_count = cfg.threads;
  enc->color_range = par->color_range;
  enc->colorspace = par->color_space;
  enc->color_primaries = par->color_primaries;
  enc->color_trc = par->color_trc;
  enc->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;  // MP4 keeps SPS/PPS in the header
  AVDictionary* opts = nullptr;
  av_dict_set(&opts, "preset", "superfast", 0);
  av_dict_set(&opts, "profile", "high", 0);
  av_dict_set(&opts, "x264-params", "scenecut=0:open_gop=0", 0);
  const int r = avcodec_open2(enc.get(), codec, &opts);
  av_dict_free(&opts);
  av::check(r, "avcodec_open2(libx264)");

  AVCodecParameters* out_par = avcodec_parameters_alloc();
  if (!out_par) throw std::bad_alloc();
  struct ParFree {
    void operator()(AVCodecParameters* p) const noexcept { avcodec_parameters_free(&p); }
  };
  std::unique_ptr<AVCodecParameters, ParFree> par_guard(out_par);
  av::check(avcodec_parameters_from_context(out_par, enc.get()), "avcodec_parameters_from_context");
  Mp4Writer writer(out, out_par, enc->time_base);
  av::PacketPtr pkt = av::make_packet();
  const auto drain = [&] {
    while (true) {
      const int rr = avcodec_receive_packet(enc.get(), pkt.get());
      if (rr == AVERROR(EAGAIN) || rr == AVERROR_EOF) return;
      av::check(rr, "avcodec_receive_packet");
      writer.write(pkt.get(), enc->time_base);
    }
  };

  struct Held {
    double t;
    int64_t pts;
    av::FramePtr frame;
  };
  std::deque<Held> held;
  std::deque<std::pair<double, std::vector<PrivacyBox>>> recent;  // detections still in some frame's window
  const double step = cfg.detect_fps > 0 ? 1.0 / cfg.detect_fps : 0.0;
  // Detections land on frames, so they can be up to one frame further apart than `step`. A hold of
  // step + one frame reaches the neighbouring detection, so one missed detection is covered by the
  // detections on either side of it (docs/BUGS.md #47).
  const double hold = cfg.hold_s > 0 ? cfg.hold_s : step + 1.0 / fps;
  double next_detect = 0;
  int64_t zero = AV_NOPTS_VALUE;
  constexpr double eps = 1e-6;

  const auto emit = [&](Held& h) {
    std::vector<PrivacyBox> apply;
    for (size_t i = 0; i < recent.size(); ++i) {
      const auto& [td, boxes] = recent[i];
      if (std::abs(td - h.t) <= hold + eps) apply.insert(apply.end(), boxes.begin(), boxes.end());
      // Between this detection and the next: the hulls of the boxes that moved.
      if (i + 1 < recent.size() && td <= h.t + eps && h.t <= recent[i + 1].first + eps) {
        const auto hulls = bridge(boxes, recent[i + 1].second);
        apply.insert(apply.end(), hulls.begin(), hulls.end());
      }
    }
    for (const PrivacyBox& b : apply) {
      av::check(av_frame_make_writable(h.frame.get()), "av_frame_make_writable");
      // Fallback bands are already a generous guess of where the plate is: not grown further.
      const float g = b.kind == PrivacyKind::plate_fallback ? 0.0f : cfg.grow;
      mosaic(*h.frame, grown(b, g, h.frame->width, h.frame->height), cfg.min_block);
    }
    h.frame->pts = h.pts;
    h.frame->pict_type = AV_PICTURE_TYPE_NONE;
    av::check(avcodec_send_frame(enc.get(), h.frame.get()), "avcodec_send_frame");
    drain();
    ++st.frames;
    // Keep the last detection at or before this frame (the next frame may bridge from it).
    while (recent.size() >= 2 && recent[1].first <= h.t + eps && recent.front().first < h.t - hold - eps)
      recent.pop_front();
  };

  const auto on_frame = [&](const AVFrame& f) {
    const int64_t ts = f.best_effort_timestamp;
    if (zero == AV_NOPTS_VALUE) zero = ts;
    const double t = static_cast<double>(ts - zero) * av_q2d(tb);
    av::FramePtr copy(av_frame_clone(&f));
    if (!copy) throw std::bad_alloc();
    if (step <= 0 || t + eps >= next_detect) {
      const auto t0 = std::chrono::steady_clock::now();
      std::vector<PrivacyBox> boxes = det.detect(f);
      st.detect_ms += ms_since(t0);
      ++st.detected_frames;
      for (const PrivacyBox& b : boxes)
        ++(b.kind == PrivacyKind::face ? st.faces : b.kind == PrivacyKind::plate ? st.plates : st.plate_fallbacks);
      st.detections.emplace_back(t, boxes);
      recent.emplace_back(t, std::move(boxes));
      if (step > 0)
        while (next_detect <= t + eps) next_detect += step;
    }
    held.push_back({t, ts - zero, std::move(copy)});
    // A frame is final once every detection within `hold` after it, and the next detection, have run.
    while (!held.empty() && t >= held.front().t + std::max(hold, step) - eps) {
      emit(held.front());
      held.pop_front();
    }
  };

  while (auto p = dmx.next()) dec.decode(p->data.get(), on_frame);
  dec.decode(nullptr, on_frame);
  while (!held.empty()) {
    emit(held.front());
    held.pop_front();
  }
  av::check(avcodec_send_frame(enc.get(), nullptr), "avcodec_send_frame(flush)");
  drain();
  st.bytes_out = writer.finish();
  st.total_ms = ms_since(t_start);
  return st;
}

}  // namespace winnow
