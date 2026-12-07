#pragma once
// Reads compressed video packets from a file without decoding them.

#include <cstdint>
#include <optional>
#include <string>

#include "winnow/av.hpp"

namespace winnow {

struct VideoInfo {
  int width = 0;
  int height = 0;
  double fps = 0;          // average frame rate
  double duration_s = 0;   // container duration (0 if unknown)
  std::string codec;
};

// One compressed packet of the video stream. `data` keeps the packet alive for decoding.
struct PacketInfo {
  double pts_s = 0;      // presentation time in seconds from the stream start
  int size = 0;          // compressed bytes
  bool keyframe = false;
  av::PacketPtr data;
};

class Demuxer {
 public:
  explicit Demuxer(const std::string& path);
  const VideoInfo& info() const noexcept { return info_; }
  const AVCodecParameters* codecpar() const noexcept;
  AVRational time_base() const noexcept { return time_base_; }
  // Next packet of the video stream, or nullopt at the end of the file.
  std::optional<PacketInfo> next();
  // A stream timestamp (e.g. a decoded frame's best_effort_timestamp) in seconds from the start.
  double to_seconds(int64_t ts) const noexcept;

 private:
  av::FormatPtr fmt_;
  int stream_ = -1;
  AVRational time_base_{0, 1};
  int64_t start_pts_ = 0;
  VideoInfo info_;
};

}  // namespace winnow
