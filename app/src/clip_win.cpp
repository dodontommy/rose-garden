// The Windows clip encoder (clip_codec.h): Media Foundation's own H.264 and AAC encoders (part of Windows, which
// carries their patent licences), used as transforms, their samples written into the program's own MP4
// (clip_mp4.cpp); and the self-test's reader of such a file, Media Foundation's Source Reader.
//
// Media Foundation is loaded at run time: an N edition of Windows has none until the Media Feature Pack is added, and
// the program must start there all the same (only its GUIDs, from the static library mfuuid, are linked).
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
// After windows.h.
#include <codecapi.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mftransform.h>
#include <strmif.h>  // ICodecAPI
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <mutex>

#include "clip_codec.h"

using Microsoft::WRL::ComPtr;

namespace rg::clip {
namespace {

// The few functions of mfplat.dll and mfreadwrite.dll used, found at run time.
struct Mf {
  decltype(&MFStartup) startup = nullptr;
  decltype(&MFShutdown) shutdown = nullptr;
  decltype(&MFCreateMediaType) create_type = nullptr;
  decltype(&MFCreateSample) create_sample = nullptr;
  decltype(&MFCreateMemoryBuffer) create_buffer = nullptr;
  decltype(&MFCreateAttributes) create_attributes = nullptr;
  decltype(&MFTEnumEx) enum_ex = nullptr;
  decltype(&MFCreateSourceReaderFromURL) source_reader = nullptr;
  std::string missing;  // what was not found
};

const Mf &mf() {
  static Mf m;
  static std::once_flag once;
  std::call_once(once, [] {
    HMODULE plat = LoadLibraryExW(L"mfplat.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    HMODULE rw = LoadLibraryExW(L"mfreadwrite.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!plat) {
      m.missing = "mfplat.dll";
      return;
    }
    auto get = [](HMODULE h, const char *name) { return h ? reinterpret_cast<void *>(GetProcAddress(h, name)) : nullptr; };
    m.startup = reinterpret_cast<decltype(&MFStartup)>(get(plat, "MFStartup"));
    m.shutdown = reinterpret_cast<decltype(&MFShutdown)>(get(plat, "MFShutdown"));
    m.create_type = reinterpret_cast<decltype(&MFCreateMediaType)>(get(plat, "MFCreateMediaType"));
    m.create_sample = reinterpret_cast<decltype(&MFCreateSample)>(get(plat, "MFCreateSample"));
    m.create_buffer = reinterpret_cast<decltype(&MFCreateMemoryBuffer)>(get(plat, "MFCreateMemoryBuffer"));
    m.create_attributes = reinterpret_cast<decltype(&MFCreateAttributes)>(get(plat, "MFCreateAttributes"));
    m.enum_ex = reinterpret_cast<decltype(&MFTEnumEx)>(get(plat, "MFTEnumEx"));
    m.source_reader = reinterpret_cast<decltype(&MFCreateSourceReaderFromURL)>(get(rw, "MFCreateSourceReaderFromURL"));
    if (!m.startup || !m.shutdown || !m.create_type || !m.create_sample || !m.create_buffer || !m.create_attributes ||
        !m.enum_ex)
      m.missing = "functions of mfplat.dll";
  });
  return m;
}

std::string hr_text(const char *what, HRESULT hr) {
  char b[160];
  std::snprintf(b, sizeof b, "%s failed (HRESULT 0x%08lx)", what, static_cast<unsigned long>(hr));
  return b;
}

// COM and Media Foundation for the calling thread, for as long as it lives.
class MfSession {
 public:
  MfSession() {
    const HRESULT c = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    com_ = SUCCEEDED(c);
    if (mf().missing.empty()) ok_ = SUCCEEDED(mf().startup(MF_VERSION, MFSTARTUP_LITE));
  }
  ~MfSession() {
    if (ok_) mf().shutdown();
    if (com_) CoUninitialize();
  }
  bool ok() const { return ok_; }

 private:
  bool com_ = false, ok_ = false;
};

// A synchronous transform of `category` from `in` to `out` (the encoders and the decoder Windows itself has).
ComPtr<IMFTransform> find_transform(const GUID &category, const GUID &major, const GUID &in, const GUID &out,
                                    const CLSID &fallback) {
  ComPtr<IMFTransform> t;
  MFT_REGISTER_TYPE_INFO ti{major, in}, to{major, out};
  IMFActivate **found = nullptr;
  UINT32 n = 0;
  if (SUCCEEDED(mf().enum_ex(category, MFT_ENUM_FLAG_SYNCMFT | MFT_ENUM_FLAG_LOCALMFT | MFT_ENUM_FLAG_SORTANDFILTER,
                             &ti, &to, &found, &n))) {
    for (UINT32 i = 0; i < n; ++i) {
      if (!t) found[i]->ActivateObject(IID_PPV_ARGS(&t));
      found[i]->Release();
    }
    CoTaskMemFree(found);
  }
  if (!t) CoCreateInstance(fallback, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&t));
  return t;
}

// Microsoft's own: the H.264 Video Encoder, the AAC Encoder and the AAC Decoder (wmcodecdsp.h's CLSIDs).
constexpr CLSID kH264Encoder = {0x6ca50344, 0x051a, 0x4ded, {0x97, 0x79, 0xa4, 0x33, 0x05, 0x16, 0x5e, 0x35}};
constexpr CLSID kAacEncoder = {0x93af0c51, 0x2275, 0x45d2, {0xa3, 0x5b, 0xf2, 0xba, 0x21, 0xca, 0xed, 0x00}};
constexpr CLSID kAacDecoder = {0x32d186a7, 0x218f, 0x4c75, {0x88, 0x76, 0xdd, 0x77, 0x27, 0x3a, 0x89, 0x99}};

void set_u32(ICodecAPI *api, const GUID &key, ULONG value) {
  VARIANT v{};  // (VariantInit would need oleaut32 for nothing more)
  v.vt = VT_UI4;
  v.ulVal = value;
  api->SetValue(&key, &v);
}

// The bytes of a sample.
std::vector<uint8_t> bytes_of(IMFSample *s) {
  std::vector<uint8_t> out;
  ComPtr<IMFMediaBuffer> b;
  if (FAILED(s->ConvertToContiguousBuffer(&b))) return out;
  BYTE *p = nullptr;
  DWORD n = 0;
  if (SUCCEEDED(b->Lock(&p, nullptr, &n))) {
    out.assign(p, p + n);
    b->Unlock();
  }
  return out;
}

ComPtr<IMFSample> sample_of(const void *data, size_t n, LONGLONG time, LONGLONG duration) {
  ComPtr<IMFSample> s;
  ComPtr<IMFMediaBuffer> b;
  if (FAILED(mf().create_sample(&s)) || FAILED(mf().create_buffer(static_cast<DWORD>(n), &b))) return nullptr;
  BYTE *p = nullptr;
  if (FAILED(b->Lock(&p, nullptr, nullptr))) return nullptr;
  std::memcpy(p, data, n);
  b->Unlock();
  b->SetCurrentLength(static_cast<DWORD>(n));
  s->AddBuffer(b.Get());
  s->SetSampleTime(time);
  s->SetSampleDuration(duration);
  return s;
}

// Everything a transform has ready, each to `each`.
HRESULT drain(IMFTransform *t, const std::function<HRESULT(IMFSample *)> &each) {
  for (;;) {
    MFT_OUTPUT_STREAM_INFO info{};
    HRESULT hr = t->GetOutputStreamInfo(0, &info);
    if (FAILED(hr)) return hr;
    const bool provides = (info.dwFlags & (MFT_OUTPUT_STREAM_PROVIDES_SAMPLES | MFT_OUTPUT_STREAM_CAN_PROVIDE_SAMPLES));
    ComPtr<IMFSample> mine;
    if (!provides) {
      ComPtr<IMFMediaBuffer> b;
      if (FAILED(mf().create_sample(&mine)) ||
          FAILED(mf().create_buffer(info.cbSize ? info.cbSize : DWORD{4} << 20, &b)))  // its size, or a key frame's
        return E_OUTOFMEMORY;
      mine->AddBuffer(b.Get());
    }
    MFT_OUTPUT_DATA_BUFFER out{};
    out.pSample = mine.Get();
    DWORD status = 0;
    hr = t->ProcessOutput(0, 1, &out, &status);
    if (out.pEvents) out.pEvents->Release();
    if (hr == MF_E_TRANSFORM_NEED_MORE_INPUT) return S_OK;
    if (hr == MF_E_TRANSFORM_STREAM_CHANGE) {
      ComPtr<IMFMediaType> type;
      if (FAILED(t->GetOutputAvailableType(0, 0, &type)) || FAILED(t->SetOutputType(0, type.Get(), 0))) return hr;
      continue;
    }
    if (FAILED(hr)) return hr;
    if (out.pSample) {
      hr = each(out.pSample);
      if (provides) out.pSample->Release();
      if (FAILED(hr)) return hr;
    }
  }
}

// Gives a transform one sample, taking out what it has ready first when it will take no more.
HRESULT give(IMFTransform *t, IMFSample *s, const std::function<HRESULT(IMFSample *)> &each) {
  HRESULT hr = t->ProcessInput(0, s, 0);
  if (hr == MF_E_NOTACCEPTING) {
    if (FAILED(hr = drain(t, each))) return hr;
    hr = t->ProcessInput(0, s, 0);
  }
  if (FAILED(hr)) return hr;
  return drain(t, each);
}

HRESULT finish_stream(IMFTransform *t, const std::function<HRESULT(IMFSample *)> &each) {
  t->ProcessMessage(MFT_MESSAGE_NOTIFY_END_OF_STREAM, 0);
  t->ProcessMessage(MFT_MESSAGE_COMMAND_DRAIN, 0);
  return drain(t, each);
}

ComPtr<IMFMediaType> pcm_type() {
  ComPtr<IMFMediaType> t;
  if (FAILED(mf().create_type(&t))) return nullptr;
  t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
  t->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
  t->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
  t->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, kAudioRate);
  t->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 1);
  t->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 2);
  t->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, kAudioRate * 2);
  return t;
}

ComPtr<IMFMediaType> aac_type(bool for_decoder) {
  ComPtr<IMFMediaType> t;
  if (FAILED(mf().create_type(&t))) return nullptr;
  t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
  t->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_AAC);
  t->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
  t->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, kAudioRate);
  t->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 1);
  t->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, kAudioBitrate / 8);
  t->SetUINT32(MF_MT_AAC_PAYLOAD_TYPE, 0);  // raw AAC frames
  t->SetUINT32(MF_MT_AAC_AUDIO_PROFILE_LEVEL_INDICATION, 0x29);
  if (for_decoder) {
    // HEAACWAVEINFO's fields after WAVEFORMATEX (payload type, profile, struct type, reserved), then the
    // AudioSpecificConfig: AAC-LC, 48 kHz, one channel.
    const UINT8 user[] = {0, 0, 0x29, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x11, 0x88};
    t->SetBlob(MF_MT_USER_DATA, user, sizeof user);
  }
  return t;
}

// The AAC encoder, its types set (input first, as its documentation asks; the other order where it refuses).
ComPtr<IMFTransform> aac_encoder(std::string &why) {
  ComPtr<IMFTransform> t =
      find_transform(MFT_CATEGORY_AUDIO_ENCODER, MFMediaType_Audio, MFAudioFormat_PCM, MFAudioFormat_AAC, kAacEncoder);
  if (!t) {
    why = "no AAC encoder";
    return nullptr;
  }
  ComPtr<IMFMediaType> in = pcm_type(), out = aac_type(false);
  HRESULT hr = t->SetInputType(0, in.Get(), 0);
  if (SUCCEEDED(hr)) hr = t->SetOutputType(0, out.Get(), 0);
  if (FAILED(hr)) {
    hr = t->SetOutputType(0, out.Get(), 0);
    if (SUCCEEDED(hr)) hr = t->SetInputType(0, in.Get(), 0);
  }
  if (FAILED(hr)) {
    why = hr_text("setting the AAC encoder's formats", hr);
    return nullptr;
  }
  t->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
  t->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);
  return t;
}

// How many samples of silence the AAC encoder puts before the first it is given (its priming), measured once: a
// sound of known noise through a second encoder and Windows' own AAC decoder, and where it comes out. Returns -1 when
// it cannot be measured.
int measure_priming(std::string &why) {
  std::string w;
  ComPtr<IMFTransform> enc = aac_encoder(w);
  ComPtr<IMFTransform> dec =
      find_transform(MFT_CATEGORY_AUDIO_DECODER, MFMediaType_Audio, MFAudioFormat_AAC, MFAudioFormat_PCM, kAacDecoder);
  if (!enc || !dec) {
    why = enc ? "no AAC decoder" : w;
    return -1;
  }
  ComPtr<IMFMediaType> din = aac_type(true);
  if (FAILED(dec->SetInputType(0, din.Get(), 0))) {
    why = "the AAC decoder refused the format";
    return -1;
  }
  bool set = false;
  for (DWORD i = 0; !set; ++i) {
    ComPtr<IMFMediaType> t;
    if (FAILED(dec->GetOutputAvailableType(0, i, &t))) break;
    GUID sub{};
    UINT32 bits = 0;
    t->GetGUID(MF_MT_SUBTYPE, &sub);
    t->GetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, &bits);
    if (sub == MFAudioFormat_PCM && bits == 16) set = SUCCEEDED(dec->SetOutputType(0, t.Get(), 0));
  }
  if (!set) {
    why = "the AAC decoder gives no 16-bit PCM";
    return -1;
  }
  dec->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
  dec->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);
  // Half a second of noise in bursts.
  std::vector<int16_t> sound(kAudioRate / 2);
  uint32_t seed = 12345;
  for (size_t i = 0; i < sound.size(); ++i) {
    seed = seed * 1664525u + 1013904223u;
    const bool on = (i / 2400) % 2 == 1;
    sound[i] = on ? static_cast<int16_t>(static_cast<int32_t>(seed >> 16) % 12000) : 0;
  }
  std::vector<int16_t> heard;
  auto to_decoder = [&](IMFSample *s) -> HRESULT {
    const std::vector<uint8_t> b = bytes_of(s);
    ComPtr<IMFSample> in = sample_of(b.data(), b.size(), 0, 0);
    if (!in) return E_OUTOFMEMORY;
    return give(dec.Get(), in.Get(), [&](IMFSample *o) {
      const std::vector<uint8_t> pcm = bytes_of(o);
      for (size_t k = 0; k + 1 < pcm.size(); k += 2)
        heard.push_back(static_cast<int16_t>(pcm[k] | pcm[k + 1] << 8));
      return S_OK;
    });
  };
  for (size_t at = 0; at < sound.size(); at += 1024) {
    const size_t n = std::min<size_t>(1024, sound.size() - at);
    ComPtr<IMFSample> s = sample_of(&sound[at], n * 2, static_cast<LONGLONG>(at) * 10000000 / kAudioRate,
                                    static_cast<LONGLONG>(n) * 10000000 / kAudioRate);
    if (!s || FAILED(give(enc.Get(), s.Get(), to_decoder))) {
      why = "the AAC encoder failed on the measuring sound";
      return -1;
    }
  }
  if (FAILED(finish_stream(enc.Get(), to_decoder))) {
    why = "the AAC encoder failed at the measuring sound's end";
    return -1;
  }
  finish_stream(dec.Get(), [&](IMFSample *o) {
    const std::vector<uint8_t> pcm = bytes_of(o);
    for (size_t k = 0; k + 1 < pcm.size(); k += 2) heard.push_back(static_cast<int16_t>(pcm[k] | pcm[k + 1] << 8));
    return S_OK;
  });
  int best = -1;
  double best_c = 0.5;
  for (int lag = 0; lag <= 4096; ++lag) {
    double xy = 0, xx = 0, yy = 0;
    for (size_t i = 4800; i < sound.size() - 4800; i += 3) {
      if (i + lag >= heard.size()) break;
      const double x = sound[i], y = heard[i + lag];
      xy += x * y;
      xx += x * x;
      yy += y * y;
    }
    const double c = xx > 0 && yy > 0 ? xy / std::sqrt(xx * yy) : 0;
    if (c > best_c) {
      best_c = c;
      best = lag;
    }
  }
  if (best < 0) why = "the measuring sound did not come back through the AAC decoder";
  return best;
}

class MfEncoder final : public Encoder {
 public:
  const char *extension() const override { return ".mp4"; }
  std::string describe() const override { return "H.264 + AAC in MP4 (Media Foundation)"; }

  Failure open(const std::filesystem::path &work) override {
    if (!session_.ok()) return {"Media Foundation would not start"};
    // The picture: NV12 in, H.264 High profile out, no B-frames (decode order is presentation order).
    h264_ = find_transform(MFT_CATEGORY_VIDEO_ENCODER, MFMediaType_Video, MFVideoFormat_NV12, MFVideoFormat_H264,
                           kH264Encoder);
    if (!h264_) return {"Windows has no H.264 encoder"};
    ComPtr<ICodecAPI> api;
    if (SUCCEEDED(h264_.As(&api))) {
      set_u32(api.Get(), CODECAPI_AVEncCommonRateControlMode, eAVEncCommonRateControlMode_UnconstrainedVBR);
      set_u32(api.Get(), CODECAPI_AVEncCommonMeanBitRate, static_cast<uint32_t>(video_bitrate_));
      set_u32(api.Get(), CODECAPI_AVEncMPVGOPSize, 120);
      set_u32(api.Get(), CODECAPI_AVEncMPVDefaultBPictureCount, 0);
      set_u32(api.Get(), CODECAPI_AVEncCommonQualityVsSpeed, 50);
      // One: the encoder's own threads keep a normal priority (only the clip's thread is lowered), so the fewer the
      // better for the game the player plays. A ten-second clip took 15.8 s with two at the gate.
      set_u32(api.Get(), CODECAPI_AVEncNumWorkerThreads, 1);
    }
    ComPtr<IMFMediaType> out, in;
    if (FAILED(mf().create_type(&out)) || FAILED(mf().create_type(&in))) return {"no media type"};
    for (IMFMediaType *t : {out.Get(), in.Get()}) {
      t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
      MFSetAttributeSize(t, MF_MT_FRAME_SIZE, kWidth, kHeight);
      MFSetAttributeRatio(t, MF_MT_FRAME_RATE, kRateNum, kRateDen);
      MFSetAttributeRatio(t, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
      t->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
      t->SetUINT32(MF_MT_VIDEO_PRIMARIES, MFVideoPrimaries_BT709);
      t->SetUINT32(MF_MT_TRANSFER_FUNCTION, MFVideoTransFunc_709);
      t->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709);
      t->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235);
    }
    out->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
    out->SetUINT32(MF_MT_AVG_BITRATE, static_cast<UINT32>(video_bitrate_));
    out->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_High);
    in->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
    HRESULT hr = h264_->SetOutputType(0, out.Get(), 0);
    if (SUCCEEDED(hr)) hr = h264_->SetInputType(0, in.Get(), 0);
    if (FAILED(hr)) return {hr_text("setting the H.264 encoder's formats", hr)};
    h264_->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
    h264_->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);

    std::string why;
    aac_ = aac_encoder(why);
    if (!aac_) return {why};
    static std::mutex measured_mutex;
    static int measured = -2;
    static std::string measured_why;
    {
      std::lock_guard<std::mutex> l(measured_mutex);
      if (measured == -2) measured = measure_priming(measured_why);
      if (measured < 0) return {"the AAC encoder's delay could not be measured: " + measured_why};
      priming_ = measured;
    }
    if (!mp4_.open(work)) return {mp4_.error(), mp4_.disk_full()};
    nv12_.resize(static_cast<size_t>(kWidth) * kHeight * 3 / 2);
    return {};
  }

  Failure video(const Frame420 &f) override {
    std::memcpy(nv12_.data(), f.y.data(), f.y.size());
    uint8_t *uv = nv12_.data() + f.y.size();
    for (size_t i = 0; i < f.u.size(); ++i) {
      uv[2 * i] = f.u[i];
      uv[2 * i + 1] = f.v[i];
    }
    const LONGLONG t = given_ * 10000000LL * kRateDen / kRateNum;
    const LONGLONG next = (given_ + 1) * 10000000LL * kRateDen / kRateNum;
    ComPtr<IMFSample> s = sample_of(nv12_.data(), nv12_.size(), t, next - t);
    if (!s) return {"no sample for a picture"};
    ++given_;
    const HRESULT hr = give(h264_.Get(), s.Get(), [this](IMFSample *o) { return took_video(o); });
    if (FAILED(hr)) return failed("the H.264 encoder", hr);
    return {};
  }

  Failure audio(const int16_t *samples, size_t n) override {
    if (!n) return {};
    const LONGLONG t = audio_given_ * 10000000LL / kAudioRate;
    audio_given_ += static_cast<int64_t>(n);
    ComPtr<IMFSample> s = sample_of(samples, n * 2, t, audio_given_ * 10000000LL / kAudioRate - t);
    if (!s) return {"no sample for the sound"};
    const HRESULT hr = give(aac_.Get(), s.Get(), [this](IMFSample *o) { return took_audio(o); });
    if (FAILED(hr)) return failed("the AAC encoder", hr);
    return {};
  }

  Failure finish(const std::filesystem::path &out) override {
    HRESULT hr = finish_stream(h264_.Get(), [this](IMFSample *o) { return took_video(o); });
    if (FAILED(hr)) return failed("the H.264 encoder at the end", hr);
    hr = finish_stream(aac_.Get(), [this](IMFSample *o) { return took_audio(o); });
    if (FAILED(hr)) return failed("the AAC encoder at the end", hr);
    if (!mp4_.has_avc()) {
      // The parameter sets, from the encoder's output type, when its samples did not carry them.
      ComPtr<IMFMediaType> t;
      UINT32 n = 0;
      if (SUCCEEDED(h264_->GetOutputCurrentType(0, &t)) && SUCCEEDED(t->GetBlobSize(MF_MT_MPEG_SEQUENCE_HEADER, &n)) &&
          n > 0) {
        std::vector<uint8_t> b(n);
        t->GetBlob(MF_MT_MPEG_SEQUENCE_HEADER, b.data(), n, nullptr);
        mp4_.video_annexb(b.data(), b.size());
      }
    }
    if (mp4_.video_frames() != given_)
      return {"the H.264 encoder gave " + std::to_string(mp4_.video_frames()) + " frames for " +
              std::to_string(given_)};
    mp4_.set_aac(priming_);
    if (!mp4_.finish(out, audio_given_)) return {mp4_.error(), mp4_.disk_full()};
    return {};
  }

 private:
  HRESULT took_video(IMFSample *s) {
    const std::vector<uint8_t> b = bytes_of(s);
    if (b.empty()) return S_OK;
    return mp4_.video_annexb(b.data(), b.size()) ? S_OK : E_FAIL;
  }
  HRESULT took_audio(IMFSample *s) {
    const std::vector<uint8_t> b = bytes_of(s);
    if (b.empty()) return S_OK;
    return mp4_.audio(b.data(), b.size()) ? S_OK : E_FAIL;
  }
  Failure failed(const char *what, HRESULT hr) {
    if (mp4_.disk_full() || !mp4_.error().empty()) return {mp4_.error(), mp4_.disk_full()};
    return {hr_text(what, hr)};
  }

  MfSession session_;
  ComPtr<IMFTransform> h264_, aac_;
  Mp4Writer mp4_;
  std::vector<uint8_t> nv12_;
  int64_t given_ = 0, audio_given_ = 0;
  int priming_ = 0;
};

}  // namespace

bool system_encoder_built() { return true; }

std::unique_ptr<Encoder> make_system_encoder(std::string &why) {
  if (!mf().missing.empty()) {
    why = "media-foundation";  // clip.cpp tells the player how to add it
    return nullptr;
  }
  why.clear();
  return std::make_unique<MfEncoder>();
}

Readback read_mp4_system(const std::filesystem::path &file, const std::set<int64_t> &want) {
  Readback r;
  r.reader = "Media Foundation";
  if (!mf().missing.empty() || !mf().source_reader) {
    r.problem = "Media Foundation is not on this Windows";
    return r;
  }
  MfSession session;
  if (!session.ok()) {
    r.problem = "Media Foundation would not start";
    return r;
  }
  ComPtr<IMFSourceReader> reader;
  HRESULT hr = mf().source_reader(file.wstring().c_str(), nullptr, &reader);
  if (FAILED(hr)) {
    r.problem = hr_text("MFCreateSourceReaderFromURL", hr);
    return r;
  }
  const DWORD kVideo = static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
  const DWORD kSound = static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM);
  PROPVARIANT var;
  PropVariantInit(&var);
  if (SUCCEEDED(reader->GetPresentationAttribute(static_cast<DWORD>(MF_SOURCE_READER_MEDIASOURCE), MF_PD_DURATION, &var)))
    r.duration = static_cast<double>(var.uhVal.QuadPart) / 1e7;
  PropVariantClear(&var);
  {
    ComPtr<IMFMediaType> native;
    if (SUCCEEDED(reader->GetNativeMediaType(kVideo, 0, &native))) {
      UINT32 num = 0, den = 0, w = 0, h = 0;
      MFGetAttributeRatio(native.Get(), MF_MT_FRAME_RATE, &num, &den);
      MFGetAttributeSize(native.Get(), MF_MT_FRAME_SIZE, &w, &h);
      if (den) r.nominal_fps = static_cast<double>(num) / den;
      r.width = static_cast<int>(w);
      r.height = static_cast<int>(h);
      GUID sub{};
      native->GetGUID(MF_MT_SUBTYPE, &sub);
      r.codecs = sub == MFVideoFormat_H264 ? "H.264" : "another video format";
    }
    ComPtr<IMFMediaType> sound;
    if (SUCCEEDED(reader->GetNativeMediaType(kSound, 0, &sound))) {
      GUID sub{};
      sound->GetGUID(MF_MT_SUBTYPE, &sub);
      r.codecs += sub == MFAudioFormat_AAC ? " + AAC" : " + another sound format";
    }
  }
  // The pictures as the decoder gives them (NV12), turned to RGB by the test's own BT.709 conversion.
  ComPtr<IMFMediaType> vt, at;
  mf().create_type(&vt);
  vt->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
  vt->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
  if (FAILED(hr = reader->SetCurrentMediaType(kVideo, nullptr, vt.Get()))) {
    r.problem = hr_text("asking NV12 pictures of the reader", hr);
    return r;
  }
  at = pcm_type();
  at->DeleteItem(MF_MT_AUDIO_SAMPLES_PER_SECOND);
  at->DeleteItem(MF_MT_AUDIO_NUM_CHANNELS);
  at->DeleteItem(MF_MT_AUDIO_BLOCK_ALIGNMENT);
  at->DeleteItem(MF_MT_AUDIO_AVG_BYTES_PER_SECOND);
  if (FAILED(hr = reader->SetCurrentMediaType(kSound, nullptr, at.Get()))) {
    r.problem = hr_text("asking 16-bit sound of the reader", hr);
    return r;
  }
  UINT32 cw = kWidth, ch = kHeight;
  {
    ComPtr<IMFMediaType> cur;
    if (SUCCEEDED(reader->GetCurrentMediaType(kVideo, &cur))) MFGetAttributeSize(cur.Get(), MF_MT_FRAME_SIZE, &cw, &ch);
    ComPtr<IMFMediaType> sc;
    if (SUCCEEDED(reader->GetCurrentMediaType(kSound, &sc))) {
      UINT32 rate = 0, chans = 0;
      sc->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &rate);
      sc->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &chans);
      r.audio_rate = static_cast<int>(rate);
      r.audio_channels = static_cast<int>(chans);
    }
  }
  reader->SetStreamSelection(kSound, FALSE);
  double sum = 0, prev = -1;
  for (;;) {
    DWORD index = 0, flags = 0;
    LONGLONG ts = 0;
    ComPtr<IMFSample> s;
    if (FAILED(hr = reader->ReadSample(kVideo, 0, &index, &flags, &ts, &s))) {
      r.problem = hr_text("reading a picture", hr);
      return r;
    }
    if (flags & MF_SOURCE_READERF_ENDOFSTREAM) break;
    if (!s) continue;
    const double t = static_cast<double>(ts) / 1e7;
    if (r.frames == 0) r.first_pts = t;
    if (prev >= 0) sum += t - prev;
    prev = t;
    r.last_pts = t;
    if (want.count(r.frames)) {
      ComPtr<IMFMediaBuffer> b;
      ComPtr<IMF2DBuffer> b2;
      BYTE *base = nullptr;
      LONG pitch = 0;
      std::vector<uint8_t> flat;
      if (SUCCEEDED(s->ConvertToContiguousBuffer(&b))) {
        if (SUCCEEDED(b.As(&b2)) && SUCCEEDED(b2->Lock2D(&base, &pitch))) {
          flat.resize(static_cast<size_t>(std::abs(pitch)) * ch * 3 / 2);
          for (UINT32 y = 0; y < ch * 3 / 2; ++y)
            std::memcpy(&flat[static_cast<size_t>(y) * std::abs(pitch)], base + static_cast<LONGLONG>(y) * pitch,
                        static_cast<size_t>(std::abs(pitch)));
          b2->Unlock2D();
        } else {
          BYTE *p = nullptr;
          DWORD n = 0;
          if (SUCCEEDED(b->Lock(&p, nullptr, &n))) {
            flat.assign(p, p + n);
            pitch = static_cast<LONG>(cw);
            b->Unlock();
          }
        }
      }
      const size_t stride = static_cast<size_t>(std::abs(pitch));
      if (stride >= cw && flat.size() >= stride * ch * 3 / 2) {
        std::vector<uint32_t> px(static_cast<size_t>(cw) * ch);
        const uint8_t *uv = flat.data() + stride * ch;
        for (UINT32 y = 0; y < ch; ++y)
          for (UINT32 x = 0; x < cw; ++x) {
            const uint8_t *c = uv + (y / 2) * stride + (x / 2) * 2;
            px[static_cast<size_t>(y) * cw + x] = yuv_to_rgb(flat[y * stride + x], c[0], c[1]);
          }
        if (static_cast<int>(cw) == r.width && static_cast<int>(ch) == r.height)
          r.pictures.emplace_back(r.frames, std::move(px));
      }
    }
    ++r.frames;
  }
  r.mean_frame = r.frames > 1 ? sum / static_cast<double>(r.frames - 1) : 0;
  // The sound.
  reader->SetStreamSelection(kVideo, FALSE);
  reader->SetStreamSelection(kSound, TRUE);
  PROPVARIANT start;
  PropVariantInit(&start);
  start.vt = VT_I8;
  start.hVal.QuadPart = 0;
  const GUID in_100ns{};  // GUID_NULL: the position in 100-ns units
  reader->SetCurrentPosition(in_100ns, start);
  bool first = true;
  for (;;) {
    DWORD index = 0, flags = 0;
    LONGLONG ts = 0;
    ComPtr<IMFSample> s;
    if (FAILED(hr = reader->ReadSample(kSound, 0, &index, &flags, &ts, &s))) {
      r.problem = hr_text("reading the sound", hr);
      return r;
    }
    if (flags & MF_SOURCE_READERF_ENDOFSTREAM) break;
    if (!s) continue;
    if (first) {
      r.audio_start = static_cast<double>(ts) / 1e7;
      first = false;
    }
    const std::vector<uint8_t> b = bytes_of(s.Get());
    const int chans = std::max(1, r.audio_channels);
    for (size_t k = 0; k + 2 * chans <= b.size(); k += 2 * chans)
      r.audio.push_back(static_cast<int16_t>(b[k] | b[k + 1] << 8) / 32768.0f);
  }
  return r;
}

}  // namespace rg::clip
#endif
