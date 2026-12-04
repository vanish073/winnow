#include "winnow/demux.hpp"

namespace winnow {

Demuxer::Demuxer(const std::string& path) {
  AVFormatContext* raw = nullptr;
  av::check(avformat_open_input(&raw, path.c_str(), nullptr, nullptr), "avformat_open_input");
  fmt_.reset(raw);
  av::check(avformat_find_stream_info(fmt_.get(), nullptr), "avformat_find_stream_info");
  stream_ = av::check(av_find_best_stream(fmt_.get(), AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0), "no video stream");
  const AVStream* st = fmt_->streams[stream_];
  time_base_ = st->time_base;
  start_pts_ = st->start_time == AV_NOPTS_VALUE ? 0 : st->start_time;
  info_.width = st->codecpar->width;
  info_.height = st->codecpar->height;
  info_.fps = st->avg_frame_rate.den ? av_q2d(st->avg_frame_rate) : 0.0;
  info_.duration_s = fmt_->duration > 0 ? static_cast<double>(fmt_->duration) / AV_TIME_BASE : 0.0;
  info_.codec = avcodec_get_name(st->codecpar->codec_id);
}

const AVCodecParameters* Demuxer::codecpar() const noexcept { return fmt_->streams[stream_]->codecpar; }

double Demuxer::to_seconds(int64_t ts) const noexcept {
  return static_cast<double>(ts - start_pts_) * av_q2d(time_base_);
}

std::optional<PacketInfo> Demuxer::next() {
  auto pkt = av::make_packet();
  while (true) {
    const int ret = av_read_frame(fmt_.get(), pkt.get());
    if (ret == AVERROR_EOF) return std::nullopt;
    av::check(ret, "av_read_frame");
    if (pkt->stream_index == stream_) break;
    av_packet_unref(pkt.get());
  }
  PacketInfo info;
  const int64_t pts = pkt->pts != AV_NOPTS_VALUE ? pkt->pts : pkt->dts;
  info.pts_s = to_seconds(pts);
  info.size = pkt->size;
  info.keyframe = (pkt->flags & AV_PKT_FLAG_KEY) != 0;
  info.data = std::move(pkt);
  return info;
}

}  // namespace winnow
