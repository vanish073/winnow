#include "winnow/decode.hpp"

#include <algorithm>
#include <cmath>

namespace winnow {

Decoder::Decoder(const AVCodecParameters* par, int threads) {
  const AVCodec* codec = avcodec_find_decoder(par->codec_id);
  if (!codec) throw av::AvError("no decoder for stream", AVERROR_DECODER_NOT_FOUND);
  ctx_.reset(avcodec_alloc_context3(codec));
  if (!ctx_) throw std::bad_alloc();
  av::check(avcodec_parameters_to_context(ctx_.get(), par), "avcodec_parameters_to_context");
  ctx_->thread_count = threads;
  av::check(avcodec_open2(ctx_.get(), codec, nullptr), "avcodec_open2");
  frame_ = av::make_frame();
}

void Decoder::decode(const AVPacket* pkt, const std::function<void(const AVFrame&)>& on_frame) {
  int ret = avcodec_send_packet(ctx_.get(), pkt);
  if (ret == AVERROR_EOF) return;  // already flushed
  av::check(ret, "avcodec_send_packet");
  while (true) {
    ret = avcodec_receive_frame(ctx_.get(), frame_.get());
    if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) return;
    av::check(ret, "avcodec_receive_frame");
    on_frame(*frame_);
    av_frame_unref(frame_.get());
  }
}

void Decoder::reset() { avcodec_flush_buffers(ctx_.get()); }

Letterbox Letterbox::fit(int src_w, int src_h, int size) {
  Letterbox lb;
  lb.size = size;
  lb.scale = std::min(static_cast<double>(size) / src_w, static_cast<double>(size) / src_h);
  lb.new_w = static_cast<int>(std::lround(src_w * lb.scale));
  lb.new_h = static_cast<int>(std::lround(src_h * lb.scale));
  lb.pad_x = (size - lb.new_w) / 2;
  lb.pad_y = (size - lb.new_h) / 2;
  return lb;
}

Letterbox Letterboxer::run(const AVFrame& frame, std::vector<float>& out) {
  const Letterbox lb = Letterbox::fit(frame.width, frame.height, size_);
  if (!sws_ || frame.width != src_w_ || frame.height != src_h_ || frame.format != src_fmt_) {
    sws_.reset(sws_getContext(frame.width, frame.height, static_cast<AVPixelFormat>(frame.format), lb.new_w,
                              lb.new_h, AV_PIX_FMT_RGB24, SWS_BILINEAR, nullptr, nullptr, nullptr));
    if (!sws_) throw av::AvError("sws_getContext", AVERROR(EINVAL));
    src_w_ = frame.width;
    src_h_ = frame.height;
    src_fmt_ = frame.format;
  }
  const size_t row = static_cast<size_t>(lb.new_w) * 3;
  rgb_.resize(row * static_cast<size_t>(lb.new_h));
  uint8_t* dst[4] = {rgb_.data(), nullptr, nullptr, nullptr};
  int dst_stride[4] = {static_cast<int>(row), 0, 0, 0};
  sws_scale(sws_.get(), frame.data, frame.linesize, 0, frame.height, dst, dst_stride);

  const size_t plane = static_cast<size_t>(size_) * static_cast<size_t>(size_);
  out.assign(3 * plane, 114.0f / 255.0f);
  for (int y = 0; y < lb.new_h; ++y) {
    const uint8_t* src = rgb_.data() + static_cast<size_t>(y) * row;
    const size_t base = static_cast<size_t>(y + lb.pad_y) * static_cast<size_t>(size_) + static_cast<size_t>(lb.pad_x);
    for (int x = 0; x < lb.new_w; ++x) {
      const size_t i = base + static_cast<size_t>(x);
      out[i] = static_cast<float>(src[3 * x]) / 255.0f;
      out[plane + i] = static_cast<float>(src[3 * x + 1]) / 255.0f;
      out[2 * plane + i] = static_cast<float>(src[3 * x + 2]) / 255.0f;
    }
  }
  return lb;
}

}  // namespace winnow
