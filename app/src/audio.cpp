#include "audio.h"

#include "ymz770.h"

namespace rg {

void Audio::close() {
  if (stream_) SDL_DestroyAudioStream(stream_);
  stream_ = nullptr;
}

bool Audio::open() {
  const SDL_AudioSpec spec{SDL_AUDIO_S16, 1, static_cast<int>(ibara::Ymz770::kSampleRate)};
  stream_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
  if (!stream_) return false;
  SDL_ResumeAudioStreamDevice(stream_);
  return true;
}

bool Audio::push(const std::vector<int16_t> &samples) {
  if (!stream_ || samples.empty()) return stream_ != nullptr;
  return SDL_PutAudioStreamData(stream_, samples.data(), static_cast<int>(samples.size() * sizeof(int16_t)));
}

int Audio::queued() const {
  if (!stream_) return 0;
  const int bytes = SDL_GetAudioStreamQueued(stream_);
  return bytes < 0 ? 0 : bytes / static_cast<int>(sizeof(int16_t));
}

void Audio::clear() {
  if (stream_) SDL_ClearAudioStream(stream_);
}

}  // namespace rg
