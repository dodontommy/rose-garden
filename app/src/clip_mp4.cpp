// What every clip encoder shares (clip_codec.h): the picture turned into YUV, the files written with their errors, and
// the MP4 file the system encoders' samples go into (ISO/IEC 14496-12 and 14496-15, as browsers and phones read them).
#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>

#include "clip_codec.h"
#include "utf8.h"

namespace rg::clip {

// ---- The picture ------------------------------------------------------------------------------------------------

void to_frame420(const std::vector<uint32_t> &upright, Frame420 &out) {
  constexpr int W = 240, H = 320;
  out.y.resize(static_cast<size_t>(kWidth) * kHeight);
  out.u.resize(static_cast<size_t>(kWidth / 2) * (kHeight / 2));
  out.v.resize(out.u.size());
  // Each board pixel's Y, Cb and Cr (BT.709, limited range), in 1/64ths for the chroma's average.
  static thread_local std::vector<uint8_t> ys;
  static thread_local std::vector<int> cbs, crs;
  ys.resize(static_cast<size_t>(W) * H);
  cbs.resize(ys.size());
  crs.resize(ys.size());
  for (size_t i = 0; i < ys.size(); ++i) {
    const uint32_t p = i < upright.size() ? upright[i] : 0;
    const double r = ((p >> 16) & 0xff) / 255.0, g = ((p >> 8) & 0xff) / 255.0, b = (p & 0xff) / 255.0;
    const double y = 0.2126 * r + 0.7152 * g + 0.0722 * b;
    ys[i] = static_cast<uint8_t>(std::lround(16 + 219 * y));
    cbs[i] = static_cast<int>(std::lround(64 * (128 + 224 * (b - y) / 1.8556)));
    crs[i] = static_cast<int>(std::lround(64 * (128 + 224 * (r - y) / 1.5748)));
  }
  for (int oy = 0; oy < kHeight; ++oy) {
    const uint8_t *row = &ys[static_cast<size_t>(oy / kScale) * W];
    uint8_t *dst = &out.y[static_cast<size_t>(oy) * kWidth];
    for (int ox = 0; ox < kWidth; ++ox) dst[ox] = row[ox / kScale];
  }
  // A chroma sample covers 2 x 2 pixels of the picture, which may fall on up to four board pixels: their mean.
  for (int cy = 0; cy < kHeight / 2; ++cy) {
    const int by0 = (2 * cy) / kScale, by1 = (2 * cy + 1) / kScale;
    for (int cx = 0; cx < kWidth / 2; ++cx) {
      const int bx0 = (2 * cx) / kScale, bx1 = (2 * cx + 1) / kScale;
      const size_t a = static_cast<size_t>(by0) * W + bx0, b = static_cast<size_t>(by0) * W + bx1,
                   c = static_cast<size_t>(by1) * W + bx0, d = static_cast<size_t>(by1) * W + bx1;
      const size_t o = static_cast<size_t>(cy) * (kWidth / 2) + cx;
      out.u[o] = static_cast<uint8_t>(std::clamp((cbs[a] + cbs[b] + cbs[c] + cbs[d] + 128) / 256, 0, 255));
      out.v[o] = static_cast<uint8_t>(std::clamp((crs[a] + crs[b] + crs[c] + crs[d] + 128) / 256, 0, 255));
    }
  }
}

uint32_t yuv_to_rgb(int y, int u, int v) {
  const double l = 1.164383 * (y - 16);
  const double r = l + 1.792741 * (v - 128);
  const double g = l - 0.213249 * (u - 128) - 0.532909 * (v - 128);
  const double b = l + 2.112402 * (u - 128);
  auto c = [](double x) { return static_cast<uint32_t>(std::clamp(std::lround(x), 0L, 255L)); };
  return c(r) << 16 | c(g) << 8 | c(b);
}

// ---- Files ------------------------------------------------------------------------------------------------------

bool errno_disk_full(int err) {
#ifdef EDQUOT
  if (err == EDQUOT) return true;
#endif
  return err == ENOSPC || err == EFBIG;
}

bool OutFile::open(const std::filesystem::path &p) {
  close();
  error_.clear();
  disk_full_ = false;
  size_ = 0;
  path_ = p;
#ifdef _WIN32
  f_ = _wfopen(p.c_str(), L"wb");
#else
  f_ = std::fopen(p.c_str(), "wb");
#endif
  if (!f_) {
    fail(errno);
    return false;
  }
  return true;
}

void OutFile::fail(int err) {
  if (!error_.empty()) return;
  disk_full_ = errno_disk_full(err);
  error_ = "cannot write " + path_to_utf8(path_.filename()) + ": " + std::strerror(err);
}

bool OutFile::write(const void *data, size_t n) {
  if (!f_ || failed()) return false;
  errno = 0;
  if (n && std::fwrite(data, 1, n, f_) != n) {
    fail(errno ? errno : EIO);
    return false;
  }
  size_ += n;
  return true;
}

bool OutFile::close() {
  if (!f_) return !failed();
  errno = 0;
  if (std::fflush(f_) != 0) fail(errno ? errno : EIO);
  if (std::fclose(f_) != 0) fail(errno ? errno : EIO);
  f_ = nullptr;
  return !failed();
}

bool OutFile::append_file(const std::filesystem::path &from, uint64_t n) {
  std::ifstream in(from, std::ios::binary);
  if (!in) {
    error_ = "cannot read back " + path_to_utf8(from.filename());
    return false;
  }
  std::vector<char> buf(1 << 20);
  while (n > 0) {
    const size_t want = static_cast<size_t>(std::min<uint64_t>(n, buf.size()));
    in.read(buf.data(), static_cast<std::streamsize>(want));
    if (static_cast<size_t>(in.gcount()) != want) {
      error_ = "cannot read back " + path_to_utf8(from.filename());
      return false;
    }
    if (!write(buf.data(), want)) return false;
    n -= want;
  }
  return true;
}

// ---- MP4 --------------------------------------------------------------------------------------------------------

namespace {

// A box (or a buffer of them) being built, big-endian.
struct Bytes {
  std::vector<uint8_t> d;
  void u8(uint32_t v) { d.push_back(static_cast<uint8_t>(v)); }
  void u16(uint32_t v) {
    u8(v >> 8);
    u8(v);
  }
  void u24(uint32_t v) {
    u8(v >> 16);
    u16(v & 0xffff);
  }
  void u32(uint32_t v) {
    u16(v >> 16);
    u16(v & 0xffff);
  }
  void tag(const char *t) { d.insert(d.end(), t, t + 4); }
  void bytes(const std::vector<uint8_t> &b) { d.insert(d.end(), b.begin(), b.end()); }
  void zeros(size_t n) { d.insert(d.end(), n, 0); }
  size_t begin(const char *type) {
    const size_t at = d.size();
    u32(0);
    tag(type);
    return at;
  }
  size_t full(const char *type, uint8_t version, uint32_t flags) {
    const size_t at = begin(type);
    u8(version);
    u24(flags);
    return at;
  }
  void end(size_t at) {
    const uint32_t n = static_cast<uint32_t>(d.size() - at);
    d[at] = static_cast<uint8_t>(n >> 24);
    d[at + 1] = static_cast<uint8_t>(n >> 16);
    d[at + 2] = static_cast<uint8_t>(n >> 8);
    d[at + 3] = static_cast<uint8_t>(n);
  }
  void matrix() {
    for (uint32_t v : {0x00010000u, 0u, 0u, 0u, 0x00010000u, 0u, 0u, 0u, 0x40000000u}) u32(v);
  }
  // An MPEG-4 descriptor's tag and length (every length here is under 128).
  void descriptor(uint8_t t, size_t len) {
    u8(t);
    u8(static_cast<uint32_t>(len));
  }
};

constexpr uint32_t kMovieScale = kRateNum;  // the movie's clock: a frame is kRateDen ticks exactly

void sample_tables(Bytes &b, const std::vector<uint32_t> &sizes, const std::vector<uint32_t> &offsets,
                   uint32_t delta, const std::vector<uint32_t> *sync) {
  size_t at = b.full("stts", 0, 0);
  b.u32(sizes.empty() ? 0 : 1);
  if (!sizes.empty()) {
    b.u32(static_cast<uint32_t>(sizes.size()));
    b.u32(delta);
  }
  b.end(at);
  if (sync) {
    at = b.full("stss", 0, 0);
    b.u32(static_cast<uint32_t>(sync->size()));
    for (uint32_t s : *sync) b.u32(s);
    b.end(at);
  }
  at = b.full("stsc", 0, 0);  // every sample a chunk of its own: they are written as they come, interleaved
  b.u32(1);
  b.u32(1);
  b.u32(1);
  b.u32(1);
  b.end(at);
  at = b.full("stsz", 0, 0);
  b.u32(0);
  b.u32(static_cast<uint32_t>(sizes.size()));
  for (uint32_t s : sizes) b.u32(s);
  b.end(at);
  at = b.full("stco", 0, 0);
  b.u32(static_cast<uint32_t>(offsets.size()));
  for (uint32_t o : offsets) b.u32(o);
  b.end(at);
}

void track_head(Bytes &b, uint32_t id, uint32_t duration, bool audio) {
  const size_t at = b.full("tkhd", 0, 3);  // enabled, in the movie
  b.u32(0);
  b.u32(0);
  b.u32(id);
  b.u32(0);
  b.u32(duration);
  b.u32(0);
  b.u32(0);
  b.u16(0);
  b.u16(audio ? 1 : 0);
  b.u16(audio ? 0x0100 : 0);
  b.u16(0);
  b.matrix();
  b.u32(audio ? 0 : static_cast<uint32_t>(kWidth) << 16);
  b.u32(audio ? 0 : static_cast<uint32_t>(kHeight) << 16);
  b.end(at);
}

void edit_list(Bytes &b, uint32_t duration, int32_t media_time) {
  const size_t edts = b.begin("edts");
  const size_t at = b.full("elst", 0, 0);
  b.u32(1);
  b.u32(duration);
  b.u32(static_cast<uint32_t>(media_time));
  b.u16(1);
  b.u16(0);
  b.end(at);
  b.end(edts);
}

void media_head(Bytes &b, uint32_t scale, uint32_t duration, const char *handler, const char *name) {
  size_t at = b.full("mdhd", 0, 0);
  b.u32(0);
  b.u32(0);
  b.u32(scale);
  b.u32(duration);
  b.u16(0x55c4);  // "und"
  b.u16(0);
  b.end(at);
  at = b.full("hdlr", 0, 0);
  b.u32(0);
  b.tag(handler);
  b.zeros(12);
  b.d.insert(b.d.end(), name, name + std::strlen(name) + 1);
  b.end(at);
}

void data_info(Bytes &b) {
  const size_t dinf = b.begin("dinf");
  const size_t dref = b.full("dref", 0, 0);
  b.u32(1);
  const size_t url = b.full("url ", 0, 1);  // the data is in this file
  b.end(url);
  b.end(dref);
  b.end(dinf);
}

}  // namespace

bool Mp4Writer::open(const std::filesystem::path &work) {
  work_path_ = work;
  video_.clear();
  audio_.clear();
  return work_.open(work);
}

void Mp4Writer::set_avc(std::vector<uint8_t> sps, std::vector<uint8_t> pps) {
  if (sps_.empty() && sps.size() >= 4) sps_ = std::move(sps);
  if (pps_.empty() && !pps.empty()) pps_ = std::move(pps);
}

bool Mp4Writer::video(const uint8_t *data, size_t n, bool sync) {
  const uint64_t at = work_.size();
  if (!work_.write(data, n)) return false;
  video_.push_back({at, static_cast<uint32_t>(n), sync});
  return true;
}

bool Mp4Writer::video_annexb(const uint8_t *data, size_t n) {
  scratch_.clear();
  bool sync = false;
  // The NAL units between start codes (00 00 01, or 00 00 00 01).
  size_t i = 0;
  auto next_start = [&](size_t from, size_t &code) {
    for (size_t k = from; k + 2 < n; ++k)
      if (data[k] == 0 && data[k + 1] == 0 && data[k + 2] == 1) {
        code = (k > from && data[k - 1] == 0) ? 4 : 3;
        return code == 4 ? k - 1 : k;
      }
    code = 0;
    return n;
  };
  size_t code = 0;
  i = next_start(0, code);
  while (i < n) {
    const size_t begin = i + code;
    size_t next_code = 0;
    size_t end = next_start(begin, next_code);
    size_t nal_end = end;
    while (nal_end > begin && data[nal_end - 1] == 0) --nal_end;  // trailing zeros belong to no unit
    if (nal_end > begin) {
      const uint8_t type = data[begin] & 0x1f;
      std::vector<uint8_t> unit(data + begin, data + nal_end);
      if (type == 7) {
        if (sps_.empty()) sps_ = unit;
      } else if (type == 8) {
        if (pps_.empty()) pps_ = unit;
      } else if (type != 9) {  // an access unit delimiter is not kept in MP4
        if (type == 5) sync = true;
        const uint32_t len = static_cast<uint32_t>(unit.size());
        scratch_.push_back(static_cast<uint8_t>(len >> 24));
        scratch_.push_back(static_cast<uint8_t>(len >> 16));
        scratch_.push_back(static_cast<uint8_t>(len >> 8));
        scratch_.push_back(static_cast<uint8_t>(len));
        scratch_.insert(scratch_.end(), unit.begin(), unit.end());
      }
    }
    i = end;
    code = next_code;
  }
  if (scratch_.empty()) return true;  // parameter sets alone
  return video(scratch_.data(), scratch_.size(), sync);
}

bool Mp4Writer::audio(const uint8_t *data, size_t n) {
  const uint64_t at = work_.size();
  if (!work_.write(data, n)) return false;
  audio_.push_back({at, static_cast<uint32_t>(n), true});
  return true;
}

bool Mp4Writer::finish(const std::filesystem::path &out, int64_t audio_samples) {
  if (!work_.close()) return false;
  if (!has_avc() || video_.empty()) {
    problem_ = video_.empty() ? "the encoder gave no pictures" : "the encoder gave no H.264 parameter sets";
    return false;
  }
  const uint64_t payload = work_.size();
  if (payload > 0xffff0000ull) {
    problem_ = "the clip is too large for this file's tables";
    return false;
  }
  const uint32_t frames = static_cast<uint32_t>(video_.size());
  const uint32_t video_duration = frames * kRateDen;
  // The sound: AAC frames of 1024 samples; its edit list starts after the priming and shows the samples given.
  const int64_t coded = static_cast<int64_t>(audio_.size()) * 1024;
  const int64_t shown = std::max<int64_t>(0, std::min<int64_t>(audio_samples, coded - priming_));
  const uint32_t audio_edit =
      static_cast<uint32_t>((shown * kMovieScale + kAudioRate / 2) / kAudioRate);
  const uint32_t movie_duration = std::max(video_duration, audio_edit);

  Bytes ftyp;
  size_t at = ftyp.begin("ftyp");
  ftyp.tag("isom");
  ftyp.u32(0x200);
  for (const char *t : {"isom", "iso2", "avc1", "mp41"}) ftyp.tag(t);
  ftyp.end(at);

  auto build_moov = [&](uint32_t base) {
    Bytes b;
    const size_t moov = b.begin("moov");
    size_t a = b.full("mvhd", 0, 0);
    b.u32(0);
    b.u32(0);
    b.u32(kMovieScale);
    b.u32(movie_duration);
    b.u32(0x00010000);
    b.u16(0x0100);
    b.zeros(10);
    b.matrix();
    b.zeros(24);
    b.u32(audio_.empty() ? 2 : 3);
    b.end(a);

    // The picture.
    {
      const size_t trak = b.begin("trak");
      track_head(b, 1, video_duration, false);
      edit_list(b, video_duration, 0);
      const size_t mdia = b.begin("mdia");
      media_head(b, kRateNum, video_duration, "vide", "VideoHandler");
      const size_t minf = b.begin("minf");
      a = b.full("vmhd", 0, 1);
      b.zeros(8);
      b.end(a);
      data_info(b);
      const size_t stbl = b.begin("stbl");
      const size_t stsd = b.full("stsd", 0, 0);
      b.u32(1);
      const size_t avc1 = b.begin("avc1");
      b.zeros(6);
      b.u16(1);
      b.zeros(16);
      b.u16(kWidth);
      b.u16(kHeight);
      b.u32(0x00480000);
      b.u32(0x00480000);
      b.u32(0);
      b.u16(1);
      static const char kName[] = "Rose Garden H.264";
      b.u8(sizeof kName - 1);
      b.d.insert(b.d.end(), kName, kName + sizeof kName - 1);
      b.zeros(31 - (sizeof kName - 1));
      b.u16(0x18);
      b.u16(0xffff);
      const size_t avcc = b.begin("avcC");
      b.u8(1);
      b.u8(sps_[1]);
      b.u8(sps_[2]);
      b.u8(sps_[3]);
      b.u8(0xff);  // 4-byte lengths
      b.u8(0xe1);
      b.u16(static_cast<uint32_t>(sps_.size()));
      b.bytes(sps_);
      b.u8(1);
      b.u16(static_cast<uint32_t>(pps_.size()));
      b.bytes(pps_);
      if (sps_[1] == 100 || sps_[1] == 110 || sps_[1] == 122 || sps_[1] == 144) {
        b.u8(0xfc | 1);  // 4:2:0
        b.u8(0xf8);      // 8 bits
        b.u8(0xf8);
        b.u8(0);
      }
      b.end(avcc);
      const size_t colr = b.begin("colr");  // BT.709, limited range
      b.tag("nclx");
      b.u16(1);
      b.u16(1);
      b.u16(1);
      b.u8(0);
      b.end(colr);
      const size_t pasp = b.begin("pasp");
      b.u32(1);
      b.u32(1);
      b.end(pasp);
      b.end(avc1);
      b.end(stsd);
      std::vector<uint32_t> sizes, offsets, sync;
      for (size_t i = 0; i < video_.size(); ++i) {
        sizes.push_back(video_[i].size);
        offsets.push_back(static_cast<uint32_t>(base + video_[i].offset));
        if (video_[i].sync) sync.push_back(static_cast<uint32_t>(i + 1));
      }
      sample_tables(b, sizes, offsets, kRateDen, &sync);
      b.end(stbl);
      b.end(minf);
      b.end(mdia);
      b.end(trak);
    }
    // The sound.
    if (!audio_.empty()) {
      const size_t trak = b.begin("trak");
      track_head(b, 2, audio_edit, true);
      edit_list(b, audio_edit, priming_);
      const size_t mdia = b.begin("mdia");
      media_head(b, kAudioRate, static_cast<uint32_t>(coded), "soun", "SoundHandler");
      const size_t minf = b.begin("minf");
      a = b.full("smhd", 0, 0);
      b.u32(0);
      b.end(a);
      data_info(b);
      const size_t stbl = b.begin("stbl");
      const size_t stsd = b.full("stsd", 0, 0);
      b.u32(1);
      const size_t mp4a = b.begin("mp4a");
      b.zeros(6);
      b.u16(1);
      b.zeros(8);
      b.u16(1);   // mono
      b.u16(16);
      b.u32(0);
      b.u32(static_cast<uint32_t>(kAudioRate) << 16);
      const size_t esds = b.full("esds", 0, 0);
      // AAC-LC, 48 kHz, one channel (ISO/IEC 14496-3 AudioSpecificConfig).
      const std::vector<uint8_t> asc = {0x11, 0x88};
      const size_t dsi = 2 + asc.size();
      const size_t dcd = 13 + dsi;
      b.descriptor(0x03, 3 + 2 + dcd + 3);
      b.u16(0);
      b.u8(0);
      b.descriptor(0x04, dcd);
      b.u8(0x40);         // MPEG-4 audio
      b.u8(0x15);         // an audio stream
      b.u24(6144);
      b.u32(kAudioBitrate);
      b.u32(kAudioBitrate);
      b.descriptor(0x05, asc.size());
      b.bytes(asc);
      b.descriptor(0x06, 1);
      b.u8(0x02);
      b.end(esds);
      b.end(mp4a);
      b.end(stsd);
      // Every AAC frame needs the one before it to decode whole (a roll distance of -1), as Apple's own MP4 says: with
      // it, AVFoundation takes the edit list's media time as all the priming there is; without it, it takes off its
      // own 2112 samples as well (measured: docs/notes/findings.md, "Clips").
      a = b.full("sgpd", 1, 0);
      b.tag("roll");
      b.u32(2);
      b.u32(1);
      b.u16(0xffff);
      b.end(a);
      a = b.full("sbgp", 0, 0);
      b.tag("roll");
      b.u32(1);
      b.u32(static_cast<uint32_t>(audio_.size()));
      b.u32(1);
      b.end(a);
      std::vector<uint32_t> sizes, offsets;
      for (const Sample &s : audio_) {
        sizes.push_back(s.size);
        offsets.push_back(static_cast<uint32_t>(base + s.offset));
      }
      sample_tables(b, sizes, offsets, 1024, nullptr);
      b.end(stbl);
      b.end(minf);
      b.end(mdia);
      b.end(trak);
    }
    b.end(moov);
    return b;
  };
  // The tables' sizes do not depend on the offsets in them: built once to measure, then with the payload's place.
  const size_t moov_size = build_moov(0).d.size();
  const uint64_t base = ftyp.d.size() + moov_size + 8;
  if (base + payload > 0xffffffffull) {
    problem_ = "the clip is too large for this file's tables";
    return false;
  }
  const Bytes moov = build_moov(static_cast<uint32_t>(base));
  Bytes mdat;
  mdat.u32(static_cast<uint32_t>(payload + 8));
  mdat.tag("mdat");

  OutFile &o = out_;
  o.open(out);
  o.write(ftyp.d);
  o.write(moov.d);
  o.write(mdat.d);
  o.append_file(work_path_, payload);
  return o.close();
}

// ---- Reading -----------------------------------------------------------------------------------------------------

namespace {

uint32_t be32(const uint8_t *p) {
  return static_cast<uint32_t>(p[0]) << 24 | static_cast<uint32_t>(p[1]) << 16 | static_cast<uint32_t>(p[2]) << 8 | p[3];
}

// Calls `f(type, body, size)` for each box in [p, p + n).
template <class F>
void boxes(const uint8_t *p, size_t n, F &&f) {
  size_t i = 0;
  while (i + 8 <= n) {
    uint64_t size = be32(p + i);
    size_t head = 8;
    if (size == 1 && i + 16 <= n) {
      size = static_cast<uint64_t>(be32(p + i + 8)) << 32 | be32(p + i + 12);
      head = 16;
    } else if (size == 0) {
      size = n - i;
    }
    if (size < head || i + size > n) return;
    f(std::string(reinterpret_cast<const char *>(p + i + 4), 4), p + i + head, static_cast<size_t>(size - head));
    i += static_cast<size_t>(size);
  }
}

}  // namespace

int64_t mp4_declared_priming(const std::filesystem::path &file) {
  std::ifstream in(file, std::ios::binary);
  const std::vector<uint8_t> all{std::istreambuf_iterator<char>(in), {}};
  int64_t found = -1;
  boxes(all.data(), all.size(), [&](const std::string &t, const uint8_t *p, size_t n) {
    if (t != "moov") return;
    boxes(p, n, [&](const std::string &t2, const uint8_t *p2, size_t n2) {
      if (t2 != "trak") return;
      bool sound = false;
      int64_t media_time = -1;
      boxes(p2, n2, [&](const std::string &t3, const uint8_t *p3, size_t n3) {
        if (t3 == "edts")
          boxes(p3, n3, [&](const std::string &t4, const uint8_t *p4, size_t n4) {
            if (t4 == "elst" && n4 >= 16 && p4[0] == 0) media_time = static_cast<int32_t>(be32(p4 + 12));
          });
        if (t3 == "mdia")
          boxes(p3, n3, [&](const std::string &t4, const uint8_t *p4, size_t n4) {
            if (t4 == "hdlr" && n4 >= 12 && std::memcmp(p4 + 8, "soun", 4) == 0) sound = true;
          });
      });
      if (sound) found = media_time;
    });
  });
  return found;
}

// Where a system has no encoder of its own (Linux), or the free one is not built in (Windows; a Mac build for both
// processors), these stand in for them.
#if !defined(__APPLE__) && !defined(_WIN32)
bool system_encoder_built() { return false; }
std::unique_ptr<Encoder> make_system_encoder(std::string &why) {
  why = "this system has no H.264 encoder of its own";
  return nullptr;
}
Readback read_mp4_system(const std::filesystem::path &, const std::set<int64_t> &) {
  Readback r;
  r.problem = "this system has no MP4 reader of its own";
  return r;
}
#endif
#ifndef RG_CLIP_WEBM
bool free_encoder_built() { return false; }
std::unique_ptr<Encoder> make_free_encoder(std::string &why) {
  why = "the free encoder (VP8 + Opus) is not built in";
  return nullptr;
}
Readback read_webm(const std::filesystem::path &, const std::set<int64_t> &) {
  Readback r;
  r.problem = "the free encoder's reader is not built in";
  return r;
}
#endif

Readback read_clip(const std::filesystem::path &file, const std::set<int64_t> &want) {
  if (file.extension() == ".webm") return read_webm(file, want);
  Readback r = read_mp4_system(file, want);
  r.declared_skip = mp4_declared_priming(file);
  return r;
}

}  // namespace rg::clip
