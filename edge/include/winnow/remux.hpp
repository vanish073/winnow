#pragma once
// Writing MP4 files: stream copy of compressed GOPs (the clip cutter's output, no re-encoding) and a
// small writer shared with the blur re-encoder.

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "winnow/av.hpp"
#include "winnow/stage0.hpp"

namespace winnow {

// One video stream into an MP4 with the index at the front (faststart). Writes `path + ".tmp"` and
// renames it on finish(), so a crash or an error never leaves a half-written file under the final
// name; the temporary file is removed if finish() is never reached.
class Mp4Writer {
 public:
  Mp4Writer(std::string path, const AVCodecParameters* par, AVRational time_base);
  ~Mp4Writer();
  Mp4Writer(const Mp4Writer&) = delete;
  Mp4Writer& operator=(const Mp4Writer&) = delete;
  // Takes the packet's reference (pkt is unreferenced). Timestamps are in `src_tb`.
  void write(AVPacket* pkt, AVRational src_tb);
  // Writes the trailer and renames; returns the file size in bytes.
  int64_t finish();

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

// Writes the GOPs (contiguous, in order) as one MP4 whose timestamps start at 0. `par` and
// `time_base` describe the source video stream. Returns the file size in bytes.
int64_t write_mp4(const std::string& path, const AVCodecParameters* par, AVRational time_base,
                  const std::vector<std::shared_ptr<const Gop>>& gops);

}  // namespace winnow
