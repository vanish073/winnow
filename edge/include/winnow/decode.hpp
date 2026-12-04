#pragma once
// H.264 (or any FFmpeg-supported) decoding, and letterboxing a decoded frame into the detector's
// input tensor.

#include <cstdint>
#include <functional>
#include <vector>

#include "winnow/av.hpp"

namespace winnow {

class Decoder {
 public:
  // threads: FFmpeg decoder threads (1 on a CPU-limited edge box).
  Decoder(const AVCodecParameters* par, int threads);
  // Decode one packet (nullptr flushes). Calls on_frame for every frame that becomes available,
  // in presentation order.
  void decode(const AVPacket* pkt, const std::function<void(const AVFrame&)>& on_frame);
  // Drop all buffered state, e.g. before restarting at a keyframe after skipped packets.
  void reset();

 private:
  av::CodecPtr ctx_;
  av::FramePtr frame_;
};

// Geometry of a letterbox: the image is scaled by `scale` and placed at (pad_x, pad_y).
struct Letterbox {
  int size = 640;
  double scale = 1;
  int new_w = 0, new_h = 0, pad_x = 0, pad_y = 0;
  static Letterbox fit(int src_w, int src_h, int size);
  // Map a point from letterbox coordinates back to the source image.
  double to_src_x(double x) const { return (x - pad_x) / scale; }
  double to_src_y(double y) const { return (y - pad_y) / scale; }
};

// Converts frames to a float CHW tensor in [0, 1], RGB, letterboxed on grey 114 padding: the same
// preprocessing as ml/winnow_ml/quantize.py `letterbox` (bilinear scaling, centred, rounded size).
class Letterboxer {
 public:
  explicit Letterboxer(int size = 640) : size_(size) {}
  // Fills `out` (resized to 3*size*size) and returns the geometry used.
  Letterbox run(const AVFrame& frame, std::vector<float>& out);

 private:
  int size_;
  av::SwsPtr sws_;
  int src_w_ = 0, src_h_ = 0, src_fmt_ = -1;
  std::vector<uint8_t> rgb_;
};

}  // namespace winnow
