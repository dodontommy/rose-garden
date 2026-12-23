// The encoders behind clips (clip.h), and the readers the self-test plays a clip back with. Nothing here knows the
// machine: an encoder is given finished pictures (YUV 4:2:0, already scaled) and the finished sound (48 kHz mono), and
// writes one file. Which encoder a system has (docs/notes/findings.md, "Clips"):
//
//   Windows   Media Foundation's own H.264 and AAC encoders, in an MP4 file this program writes (clip_win.cpp)
//   macOS     VideoToolbox's H.264 and AudioToolbox's AAC, in the same MP4 (clip_apple.cpp)
//   Linux     libvpx's VP8 and libopus, in a WebM file (clip_webm.cpp); a Mac build for one processor has it too
//
// The MP4 files are written by clip_mp4.cpp, the WebM files by clip_webm.cpp: the program, not the system, decides the
// timing, the edit lists and the order of the boxes, so the files are the same in kind on every system.
#pragma once
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace rg::clip {

// The picture: the board's upright 240 x 320 at three times, every board pixel a 3 x 3 block.
inline constexpr int kScale = 3;
inline constexpr int kWidth = 240 * kScale, kHeight = 320 * kScale;
// The board's own rate, 60.024 frames a second (cv1k.cpp's set_refresh), as a fraction: each frame lasts kRateDen
// ticks of a clock of kRateNum ticks a second.
inline constexpr uint32_t kRateNum = 60024, kRateDen = 1000;
// The sound: the board's 16,000 Hz, three times over (every system's AAC encoder takes 48 kHz).
inline constexpr int kAudioRate = 48000;
inline constexpr int kBoardAudioRate = 16000;
// What a second of clip costs at most: about 1.27 MB (a 30-second clip about 38 MB). A clip asked to fit in a size
// (ClipRequest::max_bytes) is given less, down to kMinVideoBitrate (video_bitrate_for).
inline constexpr int kVideoBitrate = 10'000'000;
inline constexpr int kAudioBitrate = 128'000;
inline constexpr int kMinVideoBitrate = 1'000'000;
// What a free Discord account uploads at most, 10 MB (docs/notes/findings.md, "Clips": Discord's limit as remembered,
// GUESS), counted as 10,000,000 bytes so either reading of "MB" holds: what a clip to post there is asked to fit in.
inline constexpr uint64_t kShareBytes = 10'000'000;
// The picture's bitrate for a clip of `seconds` that must fit in `max_bytes` (0: no limit, kVideoBitrate): the sound's
// and the file's own share taken off, aiming at 85% of it (encoders overshoot their mean a little), at most
// kVideoBitrate. 0 when it would be under kMinVideoBitrate: the clip is too long for that size.
inline int video_bitrate_for(uint64_t max_bytes, double seconds) {
  if (max_bytes == 0) return kVideoBitrate;
  const double bits = static_cast<double>(max_bytes) * 8 * 0.85 - 64.0 * 1024 * 8;  // the boxes, the index
  const double video = bits / seconds - kAudioBitrate;
  if (video < kMinVideoBitrate) return 0;
  return video >= kVideoBitrate ? kVideoBitrate : static_cast<int>(video);
}

// Samples of sound that belong with `frames` frames: frames / 60.024 seconds at 48 kHz, to the nearest sample.
inline int64_t audio_samples_for(int64_t frames) {
  return (frames * kAudioRate * static_cast<int64_t>(kRateDen) + kRateNum / 2) / kRateNum;
}

// One picture, planar 4:2:0 (I420), BT.709 limited range, rows packed: y is kWidth x kHeight, u and v half that each
// way.
struct Frame420 {
  std::vector<uint8_t> y, u, v;
};

// `upright`: 240 x 320, 0x--RRGGBB. Scaled three times with hard edges and turned into `out`.
void to_frame420(const std::vector<uint32_t> &upright, Frame420 &out);

// A file being written, which remembers its first error and whether it was a full disk.
class OutFile {
 public:
  OutFile() = default;
  OutFile(const OutFile &) = delete;
  OutFile &operator=(const OutFile &) = delete;
  ~OutFile() { close(); }
  bool open(const std::filesystem::path &p);
  bool write(const void *data, size_t n);
  bool write(const std::vector<uint8_t> &b) { return write(b.data(), b.size()); }
  // Flushes and closes; false if anything failed on the way.
  bool close();
  uint64_t size() const { return size_; }
  bool failed() const { return !error_.empty(); }
  bool disk_full() const { return disk_full_; }
  const std::string &error() const { return error_; }
  // Copies `n` bytes of `from` (from its start) to the end of this file.
  bool append_file(const std::filesystem::path &from, uint64_t n);

 private:
  void fail(int err);
  std::FILE *f_ = nullptr;
  std::filesystem::path path_;
  uint64_t size_ = 0;
  std::string error_;
  bool disk_full_ = false;
};

// Whether an errno value is a full disk (or a quota).
bool errno_disk_full(int err);

// What an encoder reports when something fails: what, in English (for the log), and whether the disk was full.
struct Failure {
  std::string text;
  bool disk_full = false;
  explicit operator bool() const { return !text.empty(); }
};

class Encoder {
 public:
  virtual ~Encoder() = default;
  // The picture's mean bitrate, bits a second; before open (else kVideoBitrate).
  void set_video_bitrate(int bps) { video_bitrate_ = bps; }
  int video_bitrate() const { return video_bitrate_; }
  // Opens the encoders. `work`: a temporary file the encoder may write its samples to as they come.
  virtual Failure open(const std::filesystem::path &work) = 0;
  // The pictures in order, one each frame from 0 on, and the sound in order (48 kHz mono, 16-bit), given as each frame
  // is made, so the two are written side by side.
  virtual Failure video(const Frame420 &f) = 0;
  virtual Failure audio(const int16_t *samples, size_t n) = 0;
  // Writes the finished file to `out` (a temporary file too: the caller renames it into place). The file shows the
  // frames given and the sound given, no more and no less.
  virtual Failure finish(const std::filesystem::path &out) = 0;
  // The file's extension (".mp4") and what makes it, for the log ("H.264 + AAC (Media Foundation)").
  virtual const char *extension() const = 0;
  virtual std::string describe() const = 0;

 protected:
  int video_bitrate_ = kVideoBitrate;
};

enum class EncoderKind { kSystem, kFree };

// The system's own encoder (H.264 + AAC in MP4), or null where there is none (Linux), with why in `why`.
std::unique_ptr<Encoder> make_system_encoder(std::string &why);
// The free one built from source (VP8 + Opus in WebM), or null where it is not built.
std::unique_ptr<Encoder> make_free_encoder(std::string &why);
bool free_encoder_built();
bool system_encoder_built();

// ---- MP4 (clip_mp4.cpp) -----------------------------------------------------------------------------------------

// Writes H.264 and AAC samples as they come to a work file, and at the end the MP4: ftyp, moov (with an edit list for
// each track: the video from its first frame, the sound from after the AAC encoder's priming), mdat. moov comes first,
// so a browser plays the file before it has all of it.
class Mp4Writer {
 public:
  bool open(const std::filesystem::path &work);
  // The H.264 parameter sets (from the encoder), once, before finish.
  void set_avc(std::vector<uint8_t> sps, std::vector<uint8_t> pps);
  bool has_avc() const { return !sps_.empty() && !pps_.empty(); }
  // An access unit, as length-prefixed NAL units (4 bytes each, big-endian): one frame, in order; no frame
  // reordering, so decode order is presentation order.
  bool video(const uint8_t *data, size_t n, bool sync);
  // The same from an Annex B byte stream (start codes): its SPS and PPS are taken, an access unit delimiter dropped.
  bool video_annexb(const uint8_t *data, size_t n);
  // One raw AAC-LC frame of 1024 samples. `priming`: the samples the encoder put before the first one given it.
  void set_aac(int priming) { priming_ = priming; }
  bool audio(const uint8_t *data, size_t n);
  // Writes the file. `audio_samples`: how many samples of sound were given (the edit list shows that many).
  bool finish(const std::filesystem::path &out, int64_t audio_samples);
  // What went wrong, once something did.
  std::string error() const {
    return work_.failed() ? work_.error() : out_.failed() ? out_.error() : problem_;
  }
  bool disk_full() const { return work_.disk_full() || out_.disk_full(); }
  int64_t video_frames() const { return static_cast<int64_t>(video_.size()); }
  int64_t audio_frames() const { return static_cast<int64_t>(audio_.size()); }

 private:
  struct Sample {
    uint64_t offset;  // in the work file
    uint32_t size;
    bool sync;
  };
  OutFile work_;
  OutFile out_;
  std::string problem_;
  std::filesystem::path work_path_;
  std::vector<uint8_t> sps_, pps_;
  std::vector<Sample> video_, audio_;
  int priming_ = 0;
  std::vector<uint8_t> scratch_;
};

// ---- Reading a clip back (the self-test's) ----------------------------------------------------------------------

struct Readback {
  std::string problem;      // what could not be read; empty when all went well
  std::string reader;       // what decoded it: "AVFoundation", "Media Foundation", "libvpx + libopus"
  std::string codecs;       // as the file names them
  int width = 0, height = 0;
  int64_t frames = 0;       // pictures decoded
  double nominal_fps = 0;   // the frame rate the reader reports for the video track
  double duration = 0;      // the file's duration as the reader reports it, seconds
  double first_pts = -1, last_pts = -1;  // the first and last picture's times, seconds
  double mean_frame = 0;    // the mean time between two pictures, seconds
  // The pictures asked for (by index from 0), 0x00RRGGBB, width x height each.
  std::vector<std::pair<int64_t, std::vector<uint32_t>>> pictures;
  std::vector<float> audio;  // the sound decoded, first channel, -1..1
  int audio_rate = 0, audio_channels = 0;
  double audio_start = 0;    // the time of the first sample the reader gave, seconds
  // MP4: the samples the file's edit list says to skip at the sound's start (the encoder's priming), and whether the
  // reader skipped them itself (otherwise they are still at the start of `audio`).
  int64_t declared_skip = 0;
  bool reader_skipped = true;
};

// Reads `file` with the system's own player framework (MP4) or the test's own reader and the codecs' decoders (WebM).
Readback read_clip(const std::filesystem::path &file, const std::set<int64_t> &want);

// The system's reader (clip_apple_read.mm, clip_win.cpp), for MP4.
Readback read_mp4_system(const std::filesystem::path &file, const std::set<int64_t> &want);
// WebM (clip_webm.cpp).
Readback read_webm(const std::filesystem::path &file, const std::set<int64_t> &want);
// The AAC priming an MP4's edit list declares (the sound track's media time), or -1.
int64_t mp4_declared_priming(const std::filesystem::path &file);

// BT.709 limited range to 0x00RRGGBB, as a player shows it.
uint32_t yuv_to_rgb(int y, int u, int v);

}  // namespace rg::clip
