// The Mac's clip encoder (clip_codec.h): VideoToolbox's H.264 (the Mac's own, in hardware where it has it) and
// AudioToolbox's AAC, written into the program's own MP4 (clip_mp4.cpp). Both come with macOS, which carries their
// patent licences; nothing is linked but the system's frameworks.
#ifdef __APPLE__
#include <AudioToolbox/AudioToolbox.h>
#include <CoreMedia/CoreMedia.h>
#include <CoreVideo/CoreVideo.h>
#include <VideoToolbox/VideoToolbox.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>

#include "clip_codec.h"

namespace rg::clip {
namespace {

constexpr OSStatus kNoMoreYet = 'more';  // the sound given so far is used up; more comes later

std::string os_error(const char *what, OSStatus s) {
  return std::string(what) + " failed (OSStatus " + std::to_string(static_cast<int>(s)) + ")";
}

void set_number(VTCompressionSessionRef s, CFStringRef key, double v) {
  CFNumberRef n = CFNumberCreate(nullptr, kCFNumberDoubleType, &v);
  VTSessionSetProperty(s, key, n);
  CFRelease(n);
}

void set_int(VTCompressionSessionRef s, CFStringRef key, int v) {
  CFNumberRef n = CFNumberCreate(nullptr, kCFNumberIntType, &v);
  VTSessionSetProperty(s, key, n);
  CFRelease(n);
}

class AppleEncoder final : public Encoder {
 public:
  ~AppleEncoder() override {
    if (session_) {
      VTCompressionSessionInvalidate(session_);
      CFRelease(session_);
    }
    if (aac_) AudioConverterDispose(aac_);
  }

  const char *extension() const override { return ".mp4"; }
  std::string describe() const override { return "H.264 + AAC in MP4 (VideoToolbox, AudioToolbox)"; }

  Failure open(const std::filesystem::path &work) override {
    // The picture: NV12 in, H.264 High profile out, no frame reordering (decode order is presentation order).
    const void *keys[] = {kCVPixelBufferPixelFormatTypeKey, kCVPixelBufferWidthKey, kCVPixelBufferHeightKey};
    const int format = kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange, w = kWidth, h = kHeight;
    CFNumberRef vals[] = {CFNumberCreate(nullptr, kCFNumberIntType, &format),
                          CFNumberCreate(nullptr, kCFNumberIntType, &w), CFNumberCreate(nullptr, kCFNumberIntType, &h)};
    CFDictionaryRef attrs = CFDictionaryCreate(nullptr, keys, reinterpret_cast<const void **>(vals), 3,
                                               &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    for (CFNumberRef v : vals) CFRelease(v);
    OSStatus s = VTCompressionSessionCreate(nullptr, kWidth, kHeight, kCMVideoCodecType_H264, nullptr, attrs, nullptr,
                                            &AppleEncoder::encoded, this, &session_);
    CFRelease(attrs);
    if (s != noErr || !session_) return {os_error("VTCompressionSessionCreate", s)};
    VTSessionSetProperty(session_, kVTCompressionPropertyKey_RealTime, kCFBooleanFalse);
    VTSessionSetProperty(session_, kVTCompressionPropertyKey_ProfileLevel, kVTProfileLevel_H264_High_AutoLevel);
    VTSessionSetProperty(session_, kVTCompressionPropertyKey_AllowFrameReordering, kCFBooleanFalse);
    VTSessionSetProperty(session_, kVTCompressionPropertyKey_H264EntropyMode, kVTH264EntropyMode_CABAC);
    set_int(session_, kVTCompressionPropertyKey_AverageBitRate, video_bitrate_);
    set_int(session_, kVTCompressionPropertyKey_MaxKeyFrameInterval, 120);
    set_number(session_, kVTCompressionPropertyKey_MaxKeyFrameIntervalDuration, 2.0);
    set_number(session_, kVTCompressionPropertyKey_ExpectedFrameRate, static_cast<double>(kRateNum) / kRateDen);
    VTSessionSetProperty(session_, kVTCompressionPropertyKey_ColorPrimaries, kCMFormatDescriptionColorPrimaries_ITU_R_709_2);
    VTSessionSetProperty(session_, kVTCompressionPropertyKey_TransferFunction,
                         kCMFormatDescriptionTransferFunction_ITU_R_709_2);
    VTSessionSetProperty(session_, kVTCompressionPropertyKey_YCbCrMatrix, kCMFormatDescriptionYCbCrMatrix_ITU_R_709_2);
    s = VTCompressionSessionPrepareToEncodeFrames(session_);
    if (s != noErr) return {os_error("VTCompressionSessionPrepareToEncodeFrames", s)};

    // The sound: 16-bit mono at 48 kHz in, AAC-LC out.
    AudioStreamBasicDescription in{};
    in.mSampleRate = kAudioRate;
    in.mFormatID = kAudioFormatLinearPCM;
    in.mFormatFlags = kAudioFormatFlagIsSignedInteger | kAudioFormatFlagIsPacked;
    in.mBytesPerPacket = 2;
    in.mFramesPerPacket = 1;
    in.mBytesPerFrame = 2;
    in.mChannelsPerFrame = 1;
    in.mBitsPerChannel = 16;
    AudioStreamBasicDescription out{};
    out.mSampleRate = kAudioRate;
    out.mFormatID = kAudioFormatMPEG4AAC;
    out.mFormatFlags = kMPEG4Object_AAC_LC;
    out.mFramesPerPacket = 1024;
    out.mChannelsPerFrame = 1;
    s = AudioConverterNew(&in, &out, &aac_);
    if (s != noErr || !aac_) return {os_error("AudioConverterNew (AAC)", s)};
    UInt32 rate = kAudioBitrate;
    AudioConverterSetProperty(aac_, kAudioConverterEncodeBitRate, sizeof rate, &rate);
    AudioConverterPrimeInfo prime{};
    UInt32 size = sizeof prime;
    if (AudioConverterGetProperty(aac_, kAudioConverterPrimeInfo, &size, &prime) == noErr)
      priming_ = static_cast<int>(prime.leadingFrames);
    UInt32 most = 0;
    size = sizeof most;
    AudioConverterGetProperty(aac_, kAudioConverterPropertyMaximumOutputPacketSize, &size, &most);
    most_ = std::max<UInt32>(most, 2048);
    packet_.resize(most_);

    if (!mp4_.open(work)) return {mp4_.error(), mp4_.disk_full()};
    return {};
  }

  Failure video(const Frame420 &f) override {
    if (Failure e = drain_video(8)) return e;
    CVPixelBufferPoolRef pool = VTCompressionSessionGetPixelBufferPool(session_);
    CVPixelBufferRef pb = nullptr;
    if (!pool || CVPixelBufferPoolCreatePixelBuffer(nullptr, pool, &pb) != kCVReturnSuccess || !pb)
      return {"no picture buffer from VideoToolbox"};
    CVPixelBufferLockBaseAddress(pb, 0);
    auto *y = static_cast<uint8_t *>(CVPixelBufferGetBaseAddressOfPlane(pb, 0));
    const size_t ys = CVPixelBufferGetBytesPerRowOfPlane(pb, 0);
    for (int r = 0; r < kHeight; ++r) std::memcpy(y + r * ys, &f.y[static_cast<size_t>(r) * kWidth], kWidth);
    auto *uv = static_cast<uint8_t *>(CVPixelBufferGetBaseAddressOfPlane(pb, 1));
    const size_t uvs = CVPixelBufferGetBytesPerRowOfPlane(pb, 1);
    for (int r = 0; r < kHeight / 2; ++r) {
      uint8_t *row = uv + r * uvs;
      const size_t o = static_cast<size_t>(r) * (kWidth / 2);
      for (int c = 0; c < kWidth / 2; ++c) {
        row[2 * c] = f.u[o + c];
        row[2 * c + 1] = f.v[o + c];
      }
    }
    CVPixelBufferUnlockBaseAddress(pb, 0);
    CVBufferSetAttachment(pb, kCVImageBufferYCbCrMatrixKey, kCVImageBufferYCbCrMatrix_ITU_R_709_2,
                          kCVAttachmentMode_ShouldPropagate);
    CVBufferSetAttachment(pb, kCVImageBufferColorPrimariesKey, kCVImageBufferColorPrimaries_ITU_R_709_2,
                          kCVAttachmentMode_ShouldPropagate);
    CVBufferSetAttachment(pb, kCVImageBufferTransferFunctionKey, kCVImageBufferTransferFunction_ITU_R_709_2,
                          kCVAttachmentMode_ShouldPropagate);
    {
      std::lock_guard<std::mutex> l(m_);
      ++submitted_;
    }
    const OSStatus s = VTCompressionSessionEncodeFrame(
        session_, pb, CMTimeMake(given_ * kRateDen, kRateNum), CMTimeMake(kRateDen, kRateNum), nullptr, nullptr,
        nullptr);
    CVPixelBufferRelease(pb);
    if (s != noErr) {
      std::lock_guard<std::mutex> l(m_);
      --submitted_;
      return {os_error("VTCompressionSessionEncodeFrame", s)};
    }
    ++given_;
    return {};
  }

  Failure audio(const int16_t *samples, size_t n) override {
    pcm_.insert(pcm_.end(), samples, samples + n);
    audio_given_ += static_cast<int64_t>(n);
    return drain_audio(false);
  }

  Failure finish(const std::filesystem::path &out) override {
    const OSStatus s = VTCompressionSessionCompleteFrames(session_, kCMTimeInvalid);
    if (s != noErr) return {os_error("VTCompressionSessionCompleteFrames", s)};
    if (Failure e = drain_video(0)) return e;
    if (Failure e = drain_audio(true)) return e;
    if (mp4_.video_frames() != given_)
      return {"VideoToolbox gave " + std::to_string(mp4_.video_frames()) + " frames for " + std::to_string(given_)};
    mp4_.set_aac(priming_);
    if (!mp4_.finish(out, audio_given_)) return {mp4_.error(), mp4_.disk_full()};
    return {};
  }

 private:
  struct Encoded {
    int64_t index;
    std::vector<uint8_t> data;
    bool sync;
  };

  static void encoded(void *self, void *, OSStatus status, VTEncodeInfoFlags flags, CMSampleBufferRef sb) {
    auto *e = static_cast<AppleEncoder *>(self);
    std::lock_guard<std::mutex> l(e->m_);
    ++e->done_;
    e->cv_.notify_all();
    if (status != noErr || !sb || (flags & kVTEncodeInfo_FrameDropped)) {
      if (e->vt_error_.empty())
        e->vt_error_ = status != noErr ? os_error("VideoToolbox's encoding", status) : "VideoToolbox dropped a frame";
      return;
    }
    Encoded out;
    out.sync = true;
    if (CFArrayRef att = CMSampleBufferGetSampleAttachmentsArray(sb, false); att && CFArrayGetCount(att) > 0) {
      auto d = static_cast<CFDictionaryRef>(CFArrayGetValueAtIndex(att, 0));
      const void *ns = nullptr;
      if (CFDictionaryGetValueIfPresent(d, kCMSampleAttachmentKey_NotSync, &ns) && ns == kCFBooleanTrue)
        out.sync = false;
    }
    const CMTime pts = CMSampleBufferGetPresentationTimeStamp(sb);
    out.index = pts.timescale == static_cast<int32_t>(kRateNum) ? pts.value / kRateDen
                                                                : static_cast<int64_t>(std::llround(
                                                                      CMTimeGetSeconds(pts) * kRateNum / kRateDen));
    CMBlockBufferRef bb = CMSampleBufferGetDataBuffer(sb);
    const size_t len = bb ? CMBlockBufferGetDataLength(bb) : 0;
    out.data.resize(len);
    if (len) CMBlockBufferCopyDataBytes(bb, 0, len, out.data.data());
    if (e->sps_.empty()) {
      CMFormatDescriptionRef fd = CMSampleBufferGetFormatDescription(sb);
      const uint8_t *p = nullptr;
      size_t n = 0, count = 0;
      int header = 4;
      if (CMVideoFormatDescriptionGetH264ParameterSetAtIndex(fd, 0, &p, &n, &count, &header) == noErr)
        e->sps_.assign(p, p + n);
      if (CMVideoFormatDescriptionGetH264ParameterSetAtIndex(fd, 1, &p, &n, nullptr, nullptr) == noErr)
        e->pps_.assign(p, p + n);
      e->length_size_ = header;
    }
    e->pending_.push_back(std::move(out));
  }

  // Writes what VideoToolbox has given, in order; waits while more than `most` frames are with it.
  Failure drain_video(int64_t most) {
    std::vector<Encoded> ready;
    {
      std::unique_lock<std::mutex> l(m_);
      cv_.wait_for(l, std::chrono::seconds(20), [&] { return submitted_ - done_ <= most; });
      if (submitted_ - done_ > most) return {"VideoToolbox stopped answering"};
      if (!vt_error_.empty()) return {vt_error_};
      ready.swap(pending_);
      if (!sps_.empty() && !mp4_.has_avc()) mp4_.set_avc(sps_, pps_);
    }
    std::sort(ready.begin(), ready.end(), [](const Encoded &a, const Encoded &b) { return a.index < b.index; });
    for (Encoded &e : ready) {
      if (length_size_ != 4) return {"VideoToolbox's NAL lengths are not 4 bytes"};
      if (!mp4_.video(e.data.data(), e.data.size(), e.sync)) return {mp4_.error(), mp4_.disk_full()};
    }
    return {};
  }

  static OSStatus feed(AudioConverterRef, UInt32 *packets, AudioBufferList *io, AudioStreamPacketDescription **,
                       void *self) {
    auto *e = static_cast<AppleEncoder *>(self);
    const size_t left = e->pcm_.size() - e->pcm_at_;
    if (left == 0) {
      *packets = 0;
      io->mBuffers[0].mDataByteSize = 0;
      return e->eof_ ? noErr : kNoMoreYet;
    }
    const size_t n = std::min<size_t>(*packets, left);
    e->feeding_.assign(e->pcm_.begin() + static_cast<std::ptrdiff_t>(e->pcm_at_),
                       e->pcm_.begin() + static_cast<std::ptrdiff_t>(e->pcm_at_ + n));
    e->pcm_at_ += n;
    io->mNumberBuffers = 1;
    io->mBuffers[0].mNumberChannels = 1;
    io->mBuffers[0].mData = e->feeding_.data();
    io->mBuffers[0].mDataByteSize = static_cast<UInt32>(n * 2);
    *packets = static_cast<UInt32>(n);
    return noErr;
  }

  Failure drain_audio(bool end) {
    eof_ = end;
    // At the end many packets a call: the converter gives everything it still holds in the call that finds the end.
    const UInt32 want = end ? 64 : 1;
    if (packet_.size() < want * most_) packet_.resize(want * most_);
    std::vector<AudioStreamPacketDescription> desc(want);
    for (;;) {
      if (!end && pcm_.size() - pcm_at_ < 1024) break;
      AudioBufferList abl{};
      abl.mNumberBuffers = 1;
      abl.mBuffers[0].mNumberChannels = 1;
      abl.mBuffers[0].mDataByteSize = static_cast<UInt32>(packet_.size());
      abl.mBuffers[0].mData = packet_.data();
      UInt32 packets = want;
      const OSStatus s =
          AudioConverterFillComplexBuffer(aac_, &AppleEncoder::feed, this, &packets, &abl, desc.data());
      for (UInt32 p = 0; p < packets; ++p)
        if (!mp4_.audio(packet_.data() + desc[p].mStartOffset, desc[p].mDataByteSize))
          return {mp4_.error(), mp4_.disk_full()};
      if (s == kNoMoreYet) break;
      if (s != noErr) return {os_error("AudioConverterFillComplexBuffer (AAC)", s)};
      if (packets == 0) break;  // the end, all of it out
    }
    if (pcm_at_ > (1u << 16)) {
      pcm_.erase(pcm_.begin(), pcm_.begin() + static_cast<std::ptrdiff_t>(pcm_at_));
      pcm_at_ = 0;
    }
    return {};
  }

  VTCompressionSessionRef session_ = nullptr;
  AudioConverterRef aac_ = nullptr;
  Mp4Writer mp4_;
  int64_t given_ = 0;
  // Shared with VideoToolbox's thread.
  std::mutex m_;
  std::condition_variable cv_;
  int64_t submitted_ = 0, done_ = 0;
  std::vector<Encoded> pending_;
  std::string vt_error_;
  std::vector<uint8_t> sps_, pps_;
  int length_size_ = 4;
  // The sound.
  std::vector<int16_t> pcm_, feeding_;
  size_t pcm_at_ = 0;
  bool eof_ = false;
  int priming_ = 0;
  int64_t audio_given_ = 0;
  UInt32 most_ = 2048;
  std::vector<uint8_t> packet_;
};

}  // namespace

bool system_encoder_built() { return true; }

std::unique_ptr<Encoder> make_system_encoder(std::string &why) {
  why.clear();
  return std::make_unique<AppleEncoder>();
}

}  // namespace rg::clip
#endif
