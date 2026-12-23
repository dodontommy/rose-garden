// The self-test's reader of an MP4 clip on a Mac (clip_codec.h, read_mp4_system): AVFoundation, the framework
// QuickTime Player and Safari play video with, decodes it as they would: the pictures turned to RGB by its own
// conversion (from the colours the file declares) and the sound from the presentation's start, after its edit list.
#import <AVFoundation/AVFoundation.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreVideo/CoreVideo.h>

#include <algorithm>
#include <cstring>

#include "clip_codec.h"
#include "utf8.h"

// The synchronous properties of AVAsset are deprecated in favour of loaders with completion handlers; the self-test
// reads a local file, where they answer at once.
#pragma clang diagnostic ignored "-Wdeprecated-declarations"

namespace rg::clip {

namespace {

std::string four_cc(FourCharCode c) {
  std::string s;
  for (int i = 3; i >= 0; --i) s += static_cast<char>((c >> (8 * i)) & 0xff);
  return s;
}

}  // namespace

Readback read_mp4_system(const std::filesystem::path &file, const std::set<int64_t> &want) {
  Readback r;
  r.reader = "AVFoundation";
  @autoreleasepool {
    NSString *p = [NSString stringWithUTF8String:path_to_utf8(file).c_str()];
    AVURLAsset *asset = [AVURLAsset URLAssetWithURL:[NSURL fileURLWithPath:p]
                                            options:@{AVURLAssetPreferPreciseDurationAndTimingKey : @YES}];
    r.duration = CMTimeGetSeconds(asset.duration);
    NSArray<AVAssetTrack *> *videos = [asset tracksWithMediaType:AVMediaTypeVideo];
    NSArray<AVAssetTrack *> *sounds = [asset tracksWithMediaType:AVMediaTypeAudio];
    if (videos.count != 1 || sounds.count != 1) {
      r.problem = "AVFoundation found " + std::to_string(videos.count) + " picture and " +
                  std::to_string(sounds.count) + " sound tracks";
      return r;
    }
    AVAssetTrack *vt = videos[0], *at = sounds[0];
    r.width = static_cast<int>(vt.naturalSize.width);
    r.height = static_cast<int>(vt.naturalSize.height);
    r.nominal_fps = vt.nominalFrameRate;
    if (vt.formatDescriptions.count > 0)
      r.codecs = four_cc(CMFormatDescriptionGetMediaSubType(
          (__bridge CMFormatDescriptionRef)vt.formatDescriptions[0]));
    if (at.formatDescriptions.count > 0)
      r.codecs += " + " + four_cc(CMFormatDescriptionGetMediaSubType(
                              (__bridge CMFormatDescriptionRef)at.formatDescriptions[0]));

    // The pictures.
    {
      NSError *err = nil;
      AVAssetReader *reader = [AVAssetReader assetReaderWithAsset:asset error:&err];
      AVAssetReaderTrackOutput *out = [AVAssetReaderTrackOutput
          assetReaderTrackOutputWithTrack:vt
                           outputSettings:@{(id)kCVPixelBufferPixelFormatTypeKey : @(kCVPixelFormatType_32BGRA)}];
      if (!reader || ![reader canAddOutput:out]) {
        r.problem = "AVAssetReader refused the picture track";
        return r;
      }
      [reader addOutput:out];
      if (![reader startReading]) {
        r.problem = std::string("AVAssetReader could not start: ") +
                    (reader.error ? reader.error.localizedDescription.UTF8String : "no reason given");
        return r;
      }
      double sum = 0, prev = -1;
      while (CMSampleBufferRef sb = [out copyNextSampleBuffer]) {
        const double t = CMTimeGetSeconds(CMSampleBufferGetPresentationTimeStamp(sb));
        if (r.frames == 0) r.first_pts = t;
        if (prev >= 0) sum += t - prev;
        prev = t;
        r.last_pts = t;
        if (want.count(r.frames)) {
          CVImageBufferRef img = CMSampleBufferGetImageBuffer(sb);
          if (img) {
            CVPixelBufferLockBaseAddress(img, kCVPixelBufferLock_ReadOnly);
            const auto *base = static_cast<const uint8_t *>(CVPixelBufferGetBaseAddress(img));
            const size_t stride = CVPixelBufferGetBytesPerRow(img);
            const int w = static_cast<int>(CVPixelBufferGetWidth(img)), h = static_cast<int>(CVPixelBufferGetHeight(img));
            std::vector<uint32_t> px(static_cast<size_t>(w) * h);
            for (int y = 0; y < h; ++y)
              for (int x = 0; x < w; ++x) {
                const uint8_t *q = base + y * stride + x * 4;  // B, G, R, A
                px[static_cast<size_t>(y) * w + x] = static_cast<uint32_t>(q[2]) << 16 | q[1] << 8 | q[0];
              }
            CVPixelBufferUnlockBaseAddress(img, kCVPixelBufferLock_ReadOnly);
            if (w == r.width && h == r.height) r.pictures.emplace_back(r.frames, std::move(px));
          }
        }
        ++r.frames;
        CFRelease(sb);
      }
      if (reader.status == AVAssetReaderStatusFailed) {
        r.problem = std::string("AVAssetReader failed on the pictures: ") + reader.error.localizedDescription.UTF8String;
        return r;
      }
      r.mean_frame = r.frames > 1 ? sum / static_cast<double>(r.frames - 1) : 0;
    }

    // The sound, as 16-bit samples.
    {
      NSError *err = nil;
      AVAssetReader *reader = [AVAssetReader assetReaderWithAsset:asset error:&err];
      AVAssetReaderTrackOutput *out = [AVAssetReaderTrackOutput assetReaderTrackOutputWithTrack:at
                                                                                  outputSettings:@{
                                                                                    AVFormatIDKey : @(kAudioFormatLinearPCM),
                                                                                    AVLinearPCMBitDepthKey : @16,
                                                                                    AVLinearPCMIsFloatKey : @NO,
                                                                                    AVLinearPCMIsBigEndianKey : @NO,
                                                                                    AVLinearPCMIsNonInterleaved : @NO,
                                                                                  }];
      if (!reader || ![reader canAddOutput:out]) {
        r.problem = "AVAssetReader refused the sound track";
        return r;
      }
      [reader addOutput:out];
      [reader startReading];
      bool first = true;
      while (CMSampleBufferRef sb = [out copyNextSampleBuffer]) {
        if (first) {
          r.audio_start = CMTimeGetSeconds(CMSampleBufferGetPresentationTimeStamp(sb));
          const AudioStreamBasicDescription *d =
              CMAudioFormatDescriptionGetStreamBasicDescription(CMSampleBufferGetFormatDescription(sb));
          if (d) {
            r.audio_rate = static_cast<int>(d->mSampleRate);
            r.audio_channels = static_cast<int>(d->mChannelsPerFrame);
          }
          first = false;
        }
        CMBlockBufferRef bb = CMSampleBufferGetDataBuffer(sb);
        const size_t n = bb ? CMBlockBufferGetDataLength(bb) : 0;
        std::vector<int16_t> s(n / 2);
        if (n) CMBlockBufferCopyDataBytes(bb, 0, n, s.data());
        const int ch = std::max(1, r.audio_channels);
        for (size_t i = 0; i + ch <= s.size(); i += ch) r.audio.push_back(s[i] / 32768.0f);
        CFRelease(sb);
      }
      if (reader.status == AVAssetReaderStatusFailed) {
        r.problem = std::string("AVAssetReader failed on the sound: ") + reader.error.localizedDescription.UTF8String;
        return r;
      }
    }
  }
  return r;
}

}  // namespace rg::clip
