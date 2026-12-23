// The free clip encoder (clip_codec.h), where the system has none of its own: libvpx's VP8 and libopus, written into a
// WebM file (the Matroska subset browsers play: https://www.webmproject.org/docs/container/) by the program itself, and
// the self-test's reader of such a file: its own walk through the file, and the same libraries' decoders.
//
// The file: EBML header, then one Segment holding a SeekHead, Info (with the duration), Tracks (VP8 picture, Opus
// sound with its pre-skip as CodecDelay), Cues (where each cluster starts, for seeking) and the Clusters, each starting
// at a key frame. Opus's last packet carries a DiscardPadding, so the sound ends where the pictures end.
#include <opus.h>
#include <vpx/vp8cx.h>
#include <vpx/vp8dx.h>
#include <vpx/vpx_decoder.h>
#include <vpx/vpx_encoder.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <deque>
#include <fstream>
#include <iterator>
#include <map>

#include "clip_codec.h"

namespace rg::clip {
namespace {

// Matroska's element IDs (their marker bits included).
enum : uint32_t {
  kEbml = 0x1A45DFA3, kEbmlVersion = 0x4286, kEbmlReadVersion = 0x42F7, kEbmlMaxIdLength = 0x42F2,
  kEbmlMaxSizeLength = 0x42F3, kDocType = 0x4282, kDocTypeVersion = 0x4287, kDocTypeReadVersion = 0x4285,
  kSegment = 0x18538067, kSeekHead = 0x114D9B74, kSeek = 0x4DBB, kSeekId = 0x53AB, kSeekPosition = 0x53AC,
  kInfo = 0x1549A966, kTimecodeScale = 0x2AD7B1, kDuration = 0x4489, kMuxingApp = 0x4D80, kWritingApp = 0x5741,
  kTracks = 0x1654AE6B, kTrackEntry = 0xAE, kTrackNumber = 0xD7, kTrackUid = 0x73C5, kTrackType = 0x83,
  kFlagLacing = 0x9C, kCodecId = 0x86, kCodecPrivate = 0x63A2, kDefaultDuration = 0x23E383, kCodecDelay = 0x56AA,
  kSeekPreRoll = 0x56BB, kLanguage = 0x22B59C, kVideo = 0xE0, kPixelWidth = 0xB0, kPixelHeight = 0xBA,
  kColour = 0x55B0, kMatrix = 0x55B1, kRange = 0x55B9, kTransfer = 0x55BA, kPrimaries = 0x55BB, kAudio = 0xE1,
  kSamplingFrequency = 0xB5, kChannels = 0x9F, kCues = 0x1C53BB6B, kCuePoint = 0xBB, kCueTime = 0xB3,
  kCueTrackPositions = 0xB7, kCueTrack = 0xF7, kCueClusterPosition = 0xF1, kCluster = 0x1F43B675, kTimecode = 0xE7,
  kSimpleBlock = 0xA3, kBlockGroup = 0xA0, kBlock = 0xA1, kDiscardPadding = 0x75A2,
};

constexpr int kOpusFrame = 960;  // 20 ms at 48 kHz

struct Ebml {
  std::vector<uint8_t> d;
  void id(uint32_t v) {
    int n = v > 0xFFFFFF ? 4 : v > 0xFFFF ? 3 : v > 0xFF ? 2 : 1;
    while (n--) d.push_back(static_cast<uint8_t>(v >> (8 * n)));
  }
  // A size; `width` 8 for one written in eight bytes whatever its value.
  void size(uint64_t v, int width = 0) {
    int n = width;
    if (!n)
      for (n = 1; n < 8 && v >= (1ull << (7 * n)) - 1; ++n) {
      }
    d.push_back(static_cast<uint8_t>((0x100 >> n) | (v >> (8 * (n - 1)))));
    for (int i = n - 2; i >= 0; --i) d.push_back(static_cast<uint8_t>(v >> (8 * i)));
  }
  void uint(uint32_t e, uint64_t v, int width = 0) {
    int n = width;
    if (!n)
      for (n = 1; n < 8 && (v >> (8 * n)); ++n) {
      }
    id(e);
    size(static_cast<uint64_t>(n));
    for (int i = n - 1; i >= 0; --i) d.push_back(static_cast<uint8_t>(v >> (8 * i)));
  }
  void sint(uint32_t e, int64_t v) {
    id(e);
    size(8);
    for (int i = 7; i >= 0; --i) d.push_back(static_cast<uint8_t>(static_cast<uint64_t>(v) >> (8 * i)));
  }
  void flt(uint32_t e, double v) {
    uint64_t b;
    std::memcpy(&b, &v, 8);
    id(e);
    size(8);
    for (int i = 7; i >= 0; --i) d.push_back(static_cast<uint8_t>(b >> (8 * i)));
  }
  void str(uint32_t e, const std::string &s) {
    id(e);
    size(s.size());
    d.insert(d.end(), s.begin(), s.end());
  }
  void bin(uint32_t e, const std::vector<uint8_t> &b) {
    id(e);
    size(b.size());
    d.insert(d.end(), b.begin(), b.end());
  }
  void child(uint32_t e, const Ebml &c) {
    id(e);
    size(c.d.size());
    d.insert(d.end(), c.d.begin(), c.d.end());
  }
};

int64_t video_ms(int64_t index) {
  return (index * 1000 * static_cast<int64_t>(kRateDen) + kRateNum / 2) / kRateNum;
}

class WebmEncoder final : public Encoder {
 public:
  ~WebmEncoder() override {
    if (vpx_open_) vpx_codec_destroy(&vpx_);
    if (opus_) opus_encoder_destroy(opus_);
  }
  const char *extension() const override { return ".webm"; }
  std::string describe() const override {
    return std::string("VP8 + Opus in WebM (") + vpx_codec_version_str() + ", " + opus_get_version_string() + ")";
  }

  Failure open(const std::filesystem::path &work) override {
    vpx_codec_enc_cfg_t cfg;
    if (vpx_codec_enc_config_default(vpx_codec_vp8_cx(), &cfg, 0) != VPX_CODEC_OK) return {"libvpx has no VP8 encoder"};
    cfg.g_w = kWidth;
    cfg.g_h = kHeight;
    cfg.g_timebase.num = static_cast<int>(kRateDen);
    cfg.g_timebase.den = static_cast<int>(kRateNum);
    cfg.rc_target_bitrate = static_cast<unsigned>(video_bitrate_ / 1000);
    cfg.rc_end_usage = VPX_VBR;
    cfg.g_threads = 1;
    cfg.g_lag_in_frames = 0;
    cfg.g_pass = VPX_RC_ONE_PASS;
    cfg.kf_mode = VPX_KF_AUTO;
    cfg.kf_max_dist = 120;
    cfg.rc_min_quantizer = 2;
    // At the full rate the quantizer stops at 50 (the picture kept, the file a little over its mean); a clip asked to
    // fit in a size may go to VP8's coarsest, so its rate holds.
    cfg.rc_max_quantizer = video_bitrate_ < kVideoBitrate ? 63 : 50;
    if (vpx_codec_enc_init(&vpx_, vpx_codec_vp8_cx(), &cfg, 0) != VPX_CODEC_OK)
      return {std::string("libvpx would not start: ") + vpx_codec_error(&vpx_)};
    vpx_open_ = true;
    vpx_codec_control(&vpx_, VP8E_SET_CPUUSED, 8);
    vpx_codec_control(&vpx_, VP8E_SET_STATIC_THRESHOLD, 1);
    int err = 0;
    opus_ = opus_encoder_create(kAudioRate, 1, OPUS_APPLICATION_AUDIO, &err);
    if (!opus_ || err != OPUS_OK) return {std::string("libopus would not start: ") + opus_strerror(err)};
    opus_encoder_ctl(opus_, OPUS_SET_BITRATE(kAudioBitrate));
    opus_encoder_ctl(opus_, OPUS_SET_COMPLEXITY(5));
    opus_int32 look = 0;
    opus_encoder_ctl(opus_, OPUS_GET_LOOKAHEAD(&look));
    preskip_ = look;
    work_path_ = work;
    if (!work_.open(work)) return {work_.error(), work_.disk_full()};
    return {};
  }

  Failure video(const Frame420 &f) override {
    image_.resize(f.y.size() + f.u.size() + f.v.size());
    std::memcpy(image_.data(), f.y.data(), f.y.size());
    std::memcpy(image_.data() + f.y.size(), f.u.data(), f.u.size());
    std::memcpy(image_.data() + f.y.size() + f.u.size(), f.v.data(), f.v.size());
    vpx_image_t img;
    if (!vpx_img_wrap(&img, VPX_IMG_FMT_I420, kWidth, kHeight, 1, image_.data())) return {"libvpx refused the picture"};
    if (vpx_codec_encode(&vpx_, &img, given_, 1, given_ == 0 ? VPX_EFLAG_FORCE_KF : 0, VPX_DL_REALTIME) !=
        VPX_CODEC_OK)
      return {std::string("libvpx failed: ") + vpx_codec_error(&vpx_)};
    ++given_;
    return take_video();
  }

  Failure audio(const int16_t *samples, size_t n) override {
    pcm_.insert(pcm_.end(), samples, samples + n);
    audio_given_ += static_cast<int64_t>(n);
    return encode_audio(false);
  }

  Failure finish(const std::filesystem::path &out) override {
    if (vpx_codec_encode(&vpx_, nullptr, given_, 1, 0, VPX_DL_REALTIME) != VPX_CODEC_OK)
      return {std::string("libvpx failed at the end: ") + vpx_codec_error(&vpx_)};
    if (Failure e = take_video()) return e;
    if (video_out_ != given_)
      return {"libvpx gave " + std::to_string(video_out_) + " frames for " + std::to_string(given_)};
    if (Failure e = encode_audio(true)) return e;
    if (Failure e = write_blocks(true)) return e;
    if (Failure e = close_cluster()) return e;
    if (!work_.close()) return {work_.error(), work_.disk_full()};
    return assemble(out);
  }

 private:
  struct Block {
    int track;  // 1 the picture, 2 the sound
    int64_t ms;
    bool key;
    std::vector<uint8_t> data;
    int64_t discard_ns = 0;
  };

  Failure take_video() {
    vpx_codec_iter_t it = nullptr;
    while (const vpx_codec_cx_pkt_t *p = vpx_codec_get_cx_data(&vpx_, &it)) {
      if (p->kind != VPX_CODEC_CX_FRAME_PKT) continue;
      const auto *b = static_cast<const uint8_t *>(p->data.frame.buf);
      video_q_.push_back({1, video_ms(p->data.frame.pts), (p->data.frame.flags & VPX_FRAME_IS_KEY) != 0,
                          std::vector<uint8_t>(b, b + p->data.frame.sz)});
      ++video_out_;
    }
    return write_blocks(false);
  }

  Failure encode_audio(bool end) {
    if (end) {
      // Enough packets that the decoder's output, less the pre-skip, covers every sample given; the rest is cut off by
      // the last packet's DiscardPadding.
      const int64_t want = preskip_ + audio_given_;
      const int64_t have = coded_ + static_cast<int64_t>(pcm_.size());
      const int64_t frames = (want + kOpusFrame - 1) / kOpusFrame;
      if (frames * kOpusFrame > have) pcm_.insert(pcm_.end(), static_cast<size_t>(frames * kOpusFrame - have), 0);
    }
    unsigned char packet[4000];
    size_t at = 0;
    while (pcm_.size() - at >= kOpusFrame) {
      const opus_int32 n = opus_encode(opus_, &pcm_[at], kOpusFrame, packet, sizeof packet);
      if (n < 0) return {std::string("libopus failed: ") + opus_strerror(n)};
      audio_q_.push_back({2, coded_ * 1000 / kAudioRate, true, std::vector<uint8_t>(packet, packet + n)});
      coded_ += kOpusFrame;
      at += kOpusFrame;
    }
    pcm_.erase(pcm_.begin(), pcm_.begin() + static_cast<std::ptrdiff_t>(at));
    if (end && !audio_q_.empty()) {
      const int64_t extra = coded_ - preskip_ - audio_given_;
      audio_q_.back().discard_ns = extra * 1000000000 / kAudioRate;
    }
    return write_blocks(false);
  }

  // The blocks in time order, the picture's first at a tie, as far as both tracks have come (all at the end).
  Failure write_blocks(bool all) {
    for (;;) {
      Block *next = nullptr;
      std::deque<Block> *from = nullptr;
      if (!video_q_.empty() && (audio_q_.empty() || video_q_.front().ms <= audio_q_.front().ms)) {
        if (audio_q_.empty() && !all) break;
        next = &video_q_.front();
        from = &video_q_;
      } else if (!audio_q_.empty()) {
        if (video_q_.empty() && !all) break;
        next = &audio_q_.front();
        from = &audio_q_;
      } else {
        break;
      }
      if (Failure e = put(*next)) return e;
      from->pop_front();
    }
    return {};
  }

  Failure put(const Block &b) {
    const bool start = cluster_.d.empty() || (b.track == 1 && b.key) || b.ms - cluster_ms_ > 30000 ||
                       cluster_.d.size() > (8u << 20);
    if (start) {
      if (Failure e = close_cluster()) return e;
      cluster_ms_ = b.ms;
      cluster_key_ = b.track == 1 && b.key;
      cluster_.uint(kTimecode, static_cast<uint64_t>(cluster_ms_));
    }
    Ebml body;
    body.d.push_back(static_cast<uint8_t>(0x80 | b.track));
    const int16_t rel = static_cast<int16_t>(b.ms - cluster_ms_);
    body.d.push_back(static_cast<uint8_t>(static_cast<uint16_t>(rel) >> 8));
    body.d.push_back(static_cast<uint8_t>(rel & 0xff));
    if (b.discard_ns > 0) {
      body.d.push_back(0);
      body.d.insert(body.d.end(), b.data.begin(), b.data.end());
      Ebml group;
      group.bin(kBlock, body.d);
      group.sint(kDiscardPadding, b.discard_ns);
      cluster_.child(kBlockGroup, group);
    } else {
      body.d.push_back(b.key ? 0x80 : 0x00);
      body.d.insert(body.d.end(), b.data.begin(), b.data.end());
      cluster_.bin(kSimpleBlock, body.d);
    }
    return {};
  }

  Failure close_cluster() {
    if (cluster_.d.empty()) return {};
    if (cluster_key_) cues_.push_back({cluster_ms_, work_.size()});
    Ebml head;
    head.id(kCluster);
    head.size(cluster_.d.size());
    if (!work_.write(head.d) || !work_.write(cluster_.d)) return {work_.error(), work_.disk_full()};
    cluster_.d.clear();
    return {};
  }

  Failure assemble(const std::filesystem::path &out) {
    Ebml info;
    info.uint(kTimecodeScale, 1000000);
    info.flt(kDuration, static_cast<double>(given_) * 1000.0 * kRateDen / kRateNum);
    info.str(kMuxingApp, "Rose Garden");
    info.str(kWritingApp, "Rose Garden");

    Ebml tracks;
    {
      Ebml v;
      v.uint(kTrackNumber, 1);
      v.uint(kTrackUid, 1);
      v.uint(kTrackType, 1);
      v.uint(kFlagLacing, 0);
      v.str(kCodecId, "V_VP8");
      v.uint(kDefaultDuration, static_cast<uint64_t>(std::llround(1e9 * kRateDen / kRateNum)));
      v.str(kLanguage, "und");
      Ebml video, colour;
      video.uint(kPixelWidth, kWidth);
      video.uint(kPixelHeight, kHeight);
      colour.uint(kMatrix, 1);     // BT.709
      colour.uint(kRange, 1);      // limited ("broadcast")
      colour.uint(kTransfer, 1);
      colour.uint(kPrimaries, 1);
      video.child(kColour, colour);
      v.child(kVideo, video);
      tracks.child(kTrackEntry, v);
    }
    {
      Ebml a;
      a.uint(kTrackNumber, 2);
      a.uint(kTrackUid, 2);
      a.uint(kTrackType, 2);
      a.uint(kFlagLacing, 0);
      a.str(kCodecId, "A_OPUS");
      // OpusHead (RFC 7845): version 1, one channel, the pre-skip, the input's rate, no gain, mapping family 0.
      std::vector<uint8_t> head = {'O', 'p', 'u', 's', 'H', 'e', 'a', 'd', 1, 1};
      head.push_back(static_cast<uint8_t>(preskip_ & 0xff));
      head.push_back(static_cast<uint8_t>(preskip_ >> 8));
      for (int i = 0; i < 4; ++i) head.push_back(static_cast<uint8_t>(kAudioRate >> (8 * i)));
      head.insert(head.end(), {0, 0, 0});
      a.bin(kCodecPrivate, head);
      a.uint(kCodecDelay, static_cast<uint64_t>(preskip_) * 1000000000 / kAudioRate);
      a.uint(kSeekPreRoll, 80000000);
      a.str(kLanguage, "und");
      Ebml audio;
      audio.flt(kSamplingFrequency, kAudioRate);
      audio.uint(kChannels, 1);
      a.child(kAudio, audio);
      tracks.child(kTrackEntry, a);
    }
    // Every number that depends on where things are is written in eight bytes, so the sizes are known first.
    auto cues_with = [&](uint64_t clusters_at) {
      Ebml cues;
      for (const auto &[ms, at] : cues_) {
        Ebml point, pos;
        point.uint(kCueTime, static_cast<uint64_t>(ms));
        pos.uint(kCueTrack, 1);
        pos.uint(kCueClusterPosition, clusters_at + at, 8);
        point.child(kCueTrackPositions, pos);
        cues.child(kCuePoint, point);
      }
      return cues;
    };
    auto seek_with = [&](uint64_t info_at, uint64_t tracks_at, uint64_t cues_at) {
      Ebml seek;
      for (const auto &[id, at] : {std::pair<uint32_t, uint64_t>{kInfo, info_at}, {kTracks, tracks_at},
                                   {kCues, cues_at}}) {
        Ebml s, idb;
        idb.id(id);
        s.bin(kSeekId, idb.d);
        s.uint(kSeekPosition, at, 8);
        seek.child(kSeek, s);
      }
      return seek;
    };
    auto element = [](uint32_t id, const Ebml &body) {
      Ebml e;
      e.child(id, body);
      return e;
    };
    const uint64_t seek_size = element(kSeekHead, seek_with(0, 0, 0)).d.size();
    const uint64_t info_at = seek_size;
    const Ebml info_e = element(kInfo, info);
    const uint64_t tracks_at = info_at + info_e.d.size();
    const Ebml tracks_e = element(kTracks, tracks);
    const uint64_t cues_at = tracks_at + tracks_e.d.size();
    const uint64_t cues_size = element(kCues, cues_with(0)).d.size();
    const uint64_t clusters_at = cues_at + cues_size;
    const Ebml seek_e = element(kSeekHead, seek_with(info_at, tracks_at, cues_at));
    const Ebml cues_e = element(kCues, cues_with(clusters_at));

    Ebml header, h;
    h.uint(kEbmlVersion, 1);
    h.uint(kEbmlReadVersion, 1);
    h.uint(kEbmlMaxIdLength, 4);
    h.uint(kEbmlMaxSizeLength, 8);
    h.str(kDocType, "webm");
    h.uint(kDocTypeVersion, 4);
    h.uint(kDocTypeReadVersion, 2);
    header.child(kEbml, h);
    header.id(kSegment);
    header.size(clusters_at + work_.size(), 8);

    OutFile o;
    o.open(out);
    o.write(header.d);
    o.write(seek_e.d);
    o.write(info_e.d);
    o.write(tracks_e.d);
    o.write(cues_e.d);
    o.append_file(work_path_, work_.size());
    if (!o.close()) return {o.error(), o.disk_full()};
    return {};
  }

  vpx_codec_ctx_t vpx_{};
  bool vpx_open_ = false;
  OpusEncoder *opus_ = nullptr;
  int preskip_ = 0;
  std::vector<uint8_t> image_;
  int64_t given_ = 0, video_out_ = 0;
  std::vector<int16_t> pcm_;
  int64_t coded_ = 0, audio_given_ = 0;
  std::deque<Block> video_q_, audio_q_;
  Ebml cluster_;
  int64_t cluster_ms_ = 0;
  bool cluster_key_ = false;
  std::vector<std::pair<int64_t, uint64_t>> cues_;  // a cluster's time and its place in the work file
  OutFile work_;
  std::filesystem::path work_path_;
};

// ---- Reading -----------------------------------------------------------------------------------------------------

struct Reader {
  const uint8_t *p;
  size_t n, i = 0;
  bool ok = true;
  // An element's ID (marker bits kept) or size (marker taken off; all ones: unknown, given as UINT64_MAX).
  uint64_t vint(bool keep_marker) {
    if (i >= n) {
      ok = false;
      return 0;
    }
    const uint8_t first = p[i];
    int len = 1;
    while (len <= 8 && !(first & (0x80 >> (len - 1)))) ++len;
    if (len > 8 || i + static_cast<size_t>(len) > n) {
      ok = false;
      return 0;
    }
    uint64_t v = keep_marker ? first : (first & (0xFF >> len));
    bool all_ones = (first & (0xFF >> len)) == (0xFF >> len);
    for (int k = 1; k < len; ++k) {
      v = v << 8 | p[i + static_cast<size_t>(k)];
      all_ones = all_ones && p[i + static_cast<size_t>(k)] == 0xFF;
    }
    i += static_cast<size_t>(len);
    return !keep_marker && all_ones ? UINT64_MAX : v;
  }
};

uint64_t be_uint(const uint8_t *p, size_t n) {
  uint64_t v = 0;
  for (size_t k = 0; k < n; ++k) v = v << 8 | p[k];
  return v;
}

double be_float(const uint8_t *p, size_t n) {
  if (n == 4) {
    const uint32_t b = static_cast<uint32_t>(be_uint(p, 4));
    float f;
    std::memcpy(&f, &b, 4);
    return f;
  }
  const uint64_t b = be_uint(p, 8);
  double d;
  std::memcpy(&d, &b, 8);
  return d;
}

struct Packet {
  int track;
  int64_t ms;
  std::vector<uint8_t> data;
  int64_t discard_ns = 0;
};

struct Parsed {
  double duration = 0, scale = 1000000;
  std::map<int, std::string> codec;
  std::map<int, uint64_t> codec_delay, default_duration;
  int width = 0, height = 0;
  std::vector<Packet> packets;
};

// The elements in [r.i, end): containers walked into, values kept. A cluster's timecode (a copy for each level) holds
// for the blocks after it in that cluster.
void walk(Reader &r, size_t end, Parsed &out, int64_t cluster_ms, int depth, int track = 0) {
  while (r.ok && r.i < end) {
    const uint64_t id = r.vint(true);
    uint64_t size = r.vint(false);
    if (!r.ok) return;
    const size_t body = r.i;
    if (size == UINT64_MAX || body + size > end) size = end - body;
    const size_t stop = body + static_cast<size_t>(size);
    const uint8_t *b = r.p + body;
    switch (id) {
      case kSegment: case kTracks: case kVideo: case kCluster:
        walk(r, stop, out, cluster_ms, depth + 1, track);
        break;
      case kInfo:
        walk(r, stop, out, cluster_ms, depth + 1, track);
        break;
      case kTrackEntry: {
        // The track's number comes first in our files, but is looked for wherever it is.
        Reader t{r.p, stop, body};
        int number = 0;
        while (t.ok && t.i < stop) {
          const uint64_t cid = t.vint(true);
          const uint64_t cs = t.vint(false);
          if (!t.ok) break;
          if (cid == kTrackNumber) number = static_cast<int>(be_uint(t.p + t.i, cs));
          t.i += static_cast<size_t>(cs);
        }
        walk(r, stop, out, cluster_ms, depth + 1, number);
        break;
      }
      case kTimecodeScale: out.scale = static_cast<double>(be_uint(b, size)); break;
      case kDuration: out.duration = be_float(b, size); break;
      case kCodecId: out.codec[track] = std::string(reinterpret_cast<const char *>(b), size); break;
      case kCodecDelay: out.codec_delay[track] = be_uint(b, size); break;
      case kDefaultDuration: out.default_duration[track] = be_uint(b, size); break;
      case kPixelWidth: out.width = static_cast<int>(be_uint(b, size)); break;
      case kPixelHeight: out.height = static_cast<int>(be_uint(b, size)); break;
      case kTimecode: cluster_ms = static_cast<int64_t>(be_uint(b, size)); break;
      case kSimpleBlock: case kBlock: {
        Reader blk{b, static_cast<size_t>(size)};
        const int t = static_cast<int>(blk.vint(false));
        if (blk.ok && blk.i + 3 <= size) {
          const int16_t rel = static_cast<int16_t>(b[blk.i] << 8 | b[blk.i + 1]);
          out.packets.push_back({t, cluster_ms + rel, std::vector<uint8_t>(b + blk.i + 3, b + size)});
        }
        break;
      }
      case kBlockGroup: {
        const size_t before = out.packets.size();
        int64_t discard = 0;
        Reader g{r.p, stop, body};
        while (g.ok && g.i < stop) {
          const uint64_t cid = g.vint(true);
          const uint64_t cs = g.vint(false);
          if (!g.ok) break;
          if (cid == kDiscardPadding) discard = static_cast<int64_t>(be_uint(g.p + g.i, cs));
          if (cid == kBlock) {
            Reader blk{g.p + g.i, static_cast<size_t>(cs)};
            const int t = static_cast<int>(blk.vint(false));
            if (blk.ok && blk.i + 3 <= cs) {
              const uint8_t *q = g.p + g.i;
              const int16_t rel = static_cast<int16_t>(q[blk.i] << 8 | q[blk.i + 1]);
              out.packets.push_back({t, cluster_ms + rel, std::vector<uint8_t>(q + blk.i + 3, q + cs)});
            }
          }
          g.i += static_cast<size_t>(cs);
        }
        if (out.packets.size() > before) out.packets.back().discard_ns = discard;
        break;
      }
      default: break;
    }
    r.i = stop;
  }
}

}  // namespace

bool free_encoder_built() { return true; }

std::unique_ptr<Encoder> make_free_encoder(std::string &why) {
  why.clear();
  return std::make_unique<WebmEncoder>();
}

Readback read_webm(const std::filesystem::path &file, const std::set<int64_t> &want) {
  Readback out;
  out.reader = std::string("the self-test's WebM reader, ") + vpx_codec_version_str() + ", " + opus_get_version_string();
  std::ifstream in(file, std::ios::binary);
  const std::vector<uint8_t> all{std::istreambuf_iterator<char>(in), {}};
  if (all.size() < 64) {
    out.problem = "the file is empty or cannot be read";
    return out;
  }
  Parsed p;
  Reader r{all.data(), all.size()};
  walk(r, all.size(), p, 0, 0);
  if (!r.ok) {
    out.problem = "the file's structure is broken";
    return out;
  }
  out.codecs = p.codec[1] + " + " + p.codec[2];
  out.width = p.width;
  out.height = p.height;
  out.duration = p.duration * p.scale / 1e9;
  if (p.default_duration[1]) out.nominal_fps = 1e9 / static_cast<double>(p.default_duration[1]);
  if (p.codec[1] != "V_VP8" || p.codec[2] != "A_OPUS") {
    out.problem = "unexpected codecs: " + out.codecs;
    return out;
  }

  vpx_codec_ctx_t dec;
  if (vpx_codec_dec_init(&dec, vpx_codec_vp8_dx(), nullptr, 0) != VPX_CODEC_OK) {
    out.problem = "libvpx's VP8 decoder would not start";
    return out;
  }
  int err = 0;
  OpusDecoder *od = opus_decoder_create(kAudioRate, 1, &err);
  if (!od) {
    vpx_codec_destroy(&dec);
    out.problem = "libopus's decoder would not start";
    return out;
  }
  double sum = 0, prev = -1;
  std::vector<int16_t> pcm(5760);
  int64_t discard = 0;
  for (const Packet &k : p.packets) {
    const double t = static_cast<double>(k.ms) * p.scale / 1e9;
    if (k.track == 1) {
      if (vpx_codec_decode(&dec, k.data.data(), static_cast<unsigned>(k.data.size()), nullptr, 0) != VPX_CODEC_OK) {
        out.problem = std::string("VP8 decoding failed: ") + vpx_codec_error(&dec);
        break;
      }
      vpx_codec_iter_t it = nullptr;
      while (vpx_image_t *img = vpx_codec_get_frame(&dec, &it)) {
        if (out.frames == 0) out.first_pts = t;
        if (prev >= 0) sum += t - prev;
        prev = t;
        out.last_pts = t;
        if (want.count(out.frames)) {
          std::vector<uint32_t> px(static_cast<size_t>(img->d_w) * img->d_h);
          for (unsigned y = 0; y < img->d_h; ++y)
            for (unsigned x = 0; x < img->d_w; ++x)
              px[static_cast<size_t>(y) * img->d_w + x] =
                  yuv_to_rgb(img->planes[0][y * img->stride[0] + x], img->planes[1][(y / 2) * img->stride[1] + x / 2],
                             img->planes[2][(y / 2) * img->stride[2] + x / 2]);
          out.pictures.emplace_back(out.frames, std::move(px));
        }
        ++out.frames;
      }
    } else if (k.track == 2) {
      const int n = opus_decode(od, k.data.data(), static_cast<opus_int32>(k.data.size()), pcm.data(), 5760, 0);
      if (n < 0) {
        out.problem = std::string("Opus decoding failed: ") + opus_strerror(n);
        break;
      }
      for (int s = 0; s < n; ++s) out.audio.push_back(pcm[static_cast<size_t>(s)] / 32768.0f);
      if (k.discard_ns > 0) discard = k.discard_ns * kAudioRate / 1000000000;
    }
  }
  out.mean_frame = out.frames > 1 ? sum / static_cast<double>(out.frames - 1) : 0;
  vpx_codec_destroy(&dec);
  opus_decoder_destroy(od);
  // As a player does: the pre-skip (CodecDelay) off the start, the last packet's padding off the end.
  const int64_t skip = static_cast<int64_t>(p.codec_delay[2] * kAudioRate / 1000000000);
  out.declared_skip = skip;
  out.reader_skipped = true;
  if (static_cast<int64_t>(out.audio.size()) > skip + discard) {
    out.audio.erase(out.audio.end() - discard, out.audio.end());
    out.audio.erase(out.audio.begin(), out.audio.begin() + skip);
  } else {
    out.audio.clear();
  }
  out.audio_rate = kAudioRate;
  out.audio_channels = 1;
  out.audio_start = 0;
  return out;
}

}  // namespace rg::clip
