#pragma once
// RAII ownership for the FFmpeg C objects used by the edge pipeline. Every allocation is held by a
// unique_ptr with the matching FFmpeg free function, so early returns and exceptions can't leak.

#include <memory>
#include <stdexcept>
#include <string>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/frame.h>
#include <libswscale/swscale.h>
}

namespace winnow::av {

struct AvError : std::runtime_error {
  AvError(const std::string& what, int code);
  int code;
};

// Throws AvError when an FFmpeg call returned a negative code.
int check(int ret, const char* what);

struct FormatCloser {
  void operator()(AVFormatContext* p) const noexcept { avformat_close_input(&p); }
};
struct CodecCloser {
  void operator()(AVCodecContext* p) const noexcept { avcodec_free_context(&p); }
};
struct PacketCloser {
  void operator()(AVPacket* p) const noexcept { av_packet_free(&p); }
};
struct FrameCloser {
  void operator()(AVFrame* p) const noexcept { av_frame_free(&p); }
};
struct SwsCloser {
  void operator()(SwsContext* p) const noexcept { sws_freeContext(p); }
};

using FormatPtr = std::unique_ptr<AVFormatContext, FormatCloser>;
using CodecPtr = std::unique_ptr<AVCodecContext, CodecCloser>;
using PacketPtr = std::unique_ptr<AVPacket, PacketCloser>;
using FramePtr = std::unique_ptr<AVFrame, FrameCloser>;
using SwsPtr = std::unique_ptr<SwsContext, SwsCloser>;

PacketPtr make_packet();
FramePtr make_frame();

}  // namespace winnow::av
