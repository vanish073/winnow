#include "winnow/av.hpp"

#include <array>

namespace winnow::av {

namespace {
std::string describe(int code) {
  std::array<char, AV_ERROR_MAX_STRING_SIZE> buf{};
  av_strerror(code, buf.data(), buf.size());
  return buf.data();
}
}  // namespace

AvError::AvError(const std::string& what, int c) : std::runtime_error(what + ": " + describe(c)), code(c) {}

int check(int ret, const char* what) {
  if (ret < 0) throw AvError(what, ret);
  return ret;
}

PacketPtr make_packet() {
  PacketPtr p{av_packet_alloc()};
  if (!p) throw std::bad_alloc();
  return p;
}

FramePtr make_frame() {
  FramePtr f{av_frame_alloc()};
  if (!f) throw std::bad_alloc();
  return f;
}

}  // namespace winnow::av
