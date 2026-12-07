#include "winnow/remux.hpp"

#include <filesystem>
#include <stdexcept>
#include <system_error>

namespace winnow {

namespace {
struct OutputCloser {
  void operator()(AVFormatContext* p) const noexcept {
    if (!p) return;
    if (p->pb) avio_closep(&p->pb);
    avformat_free_context(p);
  }
};
}  // namespace

struct Mp4Writer::Impl {
  std::string path, tmp;
  std::unique_ptr<AVFormatContext, OutputCloser> oc;
  AVStream* st = nullptr;
  bool done = false;
};

Mp4Writer::Mp4Writer(std::string path, const AVCodecParameters* par, AVRational time_base)
    : impl_(std::make_unique<Impl>()) {
  impl_->path = std::move(path);
  impl_->tmp = impl_->path + ".tmp";
  AVFormatContext* raw = nullptr;
  av::check(avformat_alloc_output_context2(&raw, nullptr, "mp4", impl_->tmp.c_str()), "avformat_alloc_output_context2");
  impl_->oc.reset(raw);
  impl_->st = avformat_new_stream(raw, nullptr);
  if (!impl_->st) throw std::runtime_error("avformat_new_stream failed");
  av::check(avcodec_parameters_copy(impl_->st->codecpar, par), "avcodec_parameters_copy");
  impl_->st->codecpar->codec_tag = 0;
  impl_->st->time_base = time_base;
  av::check(avio_open(&raw->pb, impl_->tmp.c_str(), AVIO_FLAG_WRITE), "avio_open");
  AVDictionary* opts = nullptr;
  av_dict_set(&opts, "movflags", "+faststart", 0);
  const int r = avformat_write_header(raw, &opts);
  av_dict_free(&opts);
  av::check(r, "avformat_write_header");
}

Mp4Writer::~Mp4Writer() {
  if (impl_ && !impl_->done) {
    impl_->oc.reset();
    std::error_code ec;
    std::filesystem::remove(impl_->tmp, ec);
  }
}

void Mp4Writer::write(AVPacket* pkt, AVRational src_tb) {
  pkt->stream_index = 0;
  pkt->pos = -1;
  av_packet_rescale_ts(pkt, src_tb, impl_->st->time_base);
  av::check(av_interleaved_write_frame(impl_->oc.get(), pkt), "av_interleaved_write_frame");
}

int64_t Mp4Writer::finish() {
  av::check(av_write_trailer(impl_->oc.get()), "av_write_trailer");
  impl_->oc.reset();
  std::filesystem::rename(impl_->tmp, impl_->path);
  impl_->done = true;
  return static_cast<int64_t>(std::filesystem::file_size(impl_->path));
}

int64_t write_mp4(const std::string& path, const AVCodecParameters* par, AVRational time_base,
                  const std::vector<std::shared_ptr<const Gop>>& gops) {
  if (gops.empty()) throw std::invalid_argument("write_mp4: no GOPs");
  for (size_t i = 1; i < gops.size(); ++i)
    if (gops[i]->index != gops[i - 1]->index + 1) throw std::invalid_argument("write_mp4: GOPs not contiguous");
  if (gops.front()->packets.empty() || !gops.front()->packets.front().data)
    throw std::invalid_argument("write_mp4: GOP without packet data");
  const AVPacket* first = gops.front()->packets.front().data.get();
  const int64_t zero = first->dts != AV_NOPTS_VALUE ? first->dts : first->pts;

  Mp4Writer w(path, par, time_base);
  av::PacketPtr pkt = av::make_packet();
  for (const auto& g : gops)
    for (const PacketInfo& p : g->packets) {
      if (!p.data) throw std::invalid_argument("write_mp4: packet without data");
      av::check(av_packet_ref(pkt.get(), p.data.get()), "av_packet_ref");
      if (pkt->pts != AV_NOPTS_VALUE) pkt->pts -= zero;
      if (pkt->dts != AV_NOPTS_VALUE) pkt->dts -= zero;
      w.write(pkt.get(), time_base);
    }
  return w.finish();
}

}  // namespace winnow
