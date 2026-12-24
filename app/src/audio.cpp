#include "audio.h"

#include <algorithm>
#include <cmath>

#include "ymz770.h"

namespace rg {
namespace {

constexpr int kUiRate = 48000;
constexpr float kTau = 6.28318530718f;
// The menus' sounds against the games' level in play (-16.7 dBFS RMS at 100%, docs/notes/findings.md, "The sound's
// level"): the loudest, Confirm, 6 dB under it over its loudest tenth of a second, the ticks of moving 14 dB under.
constexpr float kUiLevel = 3.0f;
// SDL's mixer cuts off flat whatever passes full scale as it adds the streams up (SDL_MixAudio), before the limiter
// sees it. So the streams go into the mix this many times too quiet, and the last stage makes it up: more than the
// largest gain a game can have (5 for Pink Sweets, 2.25 for a game volume of 150%).
constexpr float kMixRoom = 16.0f;

// A soft bell: a sine with a quieter octave and fifth, a short attack and an exponential fall.
void bell(std::vector<float> &out, float start_s, float freq, float len_s, float level) {
  const size_t a = static_cast<size_t>(start_s * kUiRate), n = static_cast<size_t>(len_s * kUiRate);
  if (out.size() < a + n) out.resize(a + n, 0.0f);
  for (size_t i = 0; i < n; ++i) {
    const float t = static_cast<float>(i) / kUiRate;
    const float env = std::min(1.0f, t / 0.004f) * std::exp(-t * 5.5f / len_s);
    const float s = std::sin(kTau * freq * t) + 0.28f * std::sin(kTau * freq * 2 * t) +
                    0.12f * std::sin(kTau * freq * 3 * t);
    out[a + i] += level * env * s;
  }
}

// A short tick: a fast-falling sine burst with a breath of noise, for moving between items.
void tick(std::vector<float> &out, float freq, float len_s, float level) {
  const size_t n = static_cast<size_t>(len_s * kUiRate);
  out.resize(std::max(out.size(), n), 0.0f);
  uint32_t seed = 0x1234567u;
  for (size_t i = 0; i < n; ++i) {
    const float t = static_cast<float>(i) / kUiRate;
    seed = seed * 1664525u + 1013904223u;
    const float noise = static_cast<float>(seed >> 9) / static_cast<float>(1u << 23) - 1.0f;
    const float env = std::min(1.0f, t / 0.002f) * std::exp(-t * 6.0f / len_s);
    out[i] += level * env * (std::sin(kTau * freq * t) + 0.15f * noise);
  }
}

}  // namespace

void Audio::close() {
  if (stream_) SDL_DestroyAudioStream(stream_);
  if (ui_stream_) SDL_DestroyAudioStream(ui_stream_);
  if (museum_stream_) SDL_DestroyAudioStream(museum_stream_);
  stream_ = ui_stream_ = museum_stream_ = nullptr;
  if (device_) SDL_CloseAudioDevice(device_);
  device_ = 0;
}

bool Audio::open() {
  device_ = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, nullptr);
  if (!device_) return false;
  SDL_AudioSpec device_spec{};
  SDL_GetAudioDeviceFormat(device_, &device_spec, nullptr);
  const SDL_AudioSpec game{SDL_AUDIO_S16, 1, static_cast<int>(ibara::Ymz770::kSampleRate)};
  const SDL_AudioSpec ui{SDL_AUDIO_F32, 1, kUiRate};
  // The limiter works on the finished mix, in floats, before SDL makes it the device's format.
  limiter_ = Limiter{};
  if (!SDL_SetAudioPostmixCallback(device_, last_stage, this)) {
    close();
    return false;
  }
  stream_ = SDL_CreateAudioStream(&game, &device_spec);
  ui_stream_ = SDL_CreateAudioStream(&ui, &device_spec);
  if (!stream_ || !SDL_BindAudioStream(device_, stream_)) {
    close();
    return false;
  }
  if (ui_stream_ && !SDL_BindAudioStream(device_, ui_stream_)) {
    SDL_DestroyAudioStream(ui_stream_);
    ui_stream_ = nullptr;
  }
  museum_stream_ = SDL_CreateAudioStream(&game, &device_spec);
  if (museum_stream_ && !SDL_BindAudioStream(device_, museum_stream_)) {
    SDL_DestroyAudioStream(museum_stream_);
    museum_stream_ = nullptr;
  }
  apply_gains();
  SDL_ResumeAudioDevice(device_);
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

bool Audio::push_museum(const std::vector<int16_t> &samples) {
  if (!museum_stream_ || samples.empty()) return museum_stream_ != nullptr;
  return SDL_PutAudioStreamData(museum_stream_, samples.data(), static_cast<int>(samples.size() * sizeof(int16_t)));
}

int Audio::museum_queued() const {
  if (!museum_stream_) return 0;
  const int bytes = SDL_GetAudioStreamQueued(museum_stream_);
  return bytes < 0 ? 0 : bytes / static_cast<int>(sizeof(int16_t));
}

void Audio::flush_museum() {
  if (museum_stream_) SDL_FlushAudioStream(museum_stream_);
}

void Audio::clear_museum() {
  if (museum_stream_) SDL_ClearAudioStream(museum_stream_);
}

void Audio::set_master(float v) {
  master_ = std::clamp(v, 0.0f, 1.0f);
  apply_gains();
}

void Audio::set_game_level(float v) {
  game_level_ = std::clamp(v, 0.0f, 1.0f);
  apply_gains();
}

void Audio::set_game(float amplifier, float volume) {
  amplifier_ = std::max(amplifier, 0.0f);
  game_volume_ = std::max(volume, 0.0f);
  apply_gains();
}

float Audio::game_gain() const { return stream_ ? SDL_GetAudioStreamGain(stream_) * kMixRoom : -1.0f; }
float Audio::ui_gain() const { return ui_stream_ ? SDL_GetAudioStreamGain(ui_stream_) * kMixRoom : -1.0f; }
float Audio::museum_gain() const {
  return museum_stream_ ? SDL_GetAudioStreamGain(museum_stream_) * kMixRoom : -1.0f;
}

void Audio::apply_gains() {
  // A volume control follows the ear: the setting's square is the gain.
  const float g = master_ * master_ / kMixRoom;
  if (stream_) SDL_SetAudioStreamGain(stream_, g * game_level_ * amplifier_ * game_volume_ * game_volume_);
  if (ui_stream_) SDL_SetAudioStreamGain(ui_stream_, g);
  // The museum's: the game's level in play, whatever the menus over the game do to the game's own stream.
  if (museum_stream_) SDL_SetAudioStreamGain(museum_stream_, g * amplifier_ * game_volume_ * game_volume_);
}

void SDLCALL Audio::last_stage(void *self, const SDL_AudioSpec *spec, float *buffer, int bytes) {
  Audio &a = *static_cast<Audio *>(self);
  const size_t channels = static_cast<size_t>(std::max(1, spec->channels));
  const size_t frames = static_cast<size_t>(bytes) / sizeof(float) / channels;
  for (size_t i = 0; i < frames * channels; ++i) buffer[i] *= kMixRoom;
  a.limiter_.process(buffer, frames, spec->channels, spec->freq);
  if (a.heard_)
    for (size_t i = 0; i < frames; ++i) a.heard_->push_back(buffer[i * channels]);
  a.mixes_.fetch_add(1, std::memory_order_release);
}

void Audio::listen(std::vector<float> *out) {
  if (!device_) return;
  // SDL changes the callback under the device's lock: once it is off, its thread is out of last_stage.
  SDL_SetAudioPostmixCallback(device_, nullptr, nullptr);
  heard_ = out;
  SDL_SetAudioPostmixCallback(device_, last_stage, this);
}

void Audio::hold(bool on) {
  if (!device_) return;
  if (on)
    SDL_PauseAudioDevice(device_);
  else
    SDL_ResumeAudioDevice(device_);
}

int Audio::finish() {
  int left = 0;
  for (SDL_AudioStream *s : {stream_, ui_stream_, museum_stream_}) {
    if (!s) continue;
    SDL_FlushAudioStream(s);
    left += std::max(0, SDL_GetAudioStreamAvailable(s));
  }
  return left;
}

int Audio::device_rate() const {
  SDL_AudioSpec spec{};
  return device_ && SDL_GetAudioDeviceFormat(device_, &spec, nullptr) ? spec.freq : 0;
}

void Audio::ui(UiSound s, float pitch) {
  if (!ui_on_ || !ui_stream_) return;
  scratch_.clear();
  switch (s) {
    case UiSound::kMove: tick(scratch_, 2350.0f * pitch, 0.035f, 0.10f); break;
    case UiSound::kAdjust: tick(scratch_, 1700.0f * pitch, 0.03f, 0.09f); break;
    case UiSound::kConfirm:  // a rising fifth: E6 then B6
      bell(scratch_, 0.0f, 1318.5f, 0.16f, 0.07f);
      bell(scratch_, 0.055f, 1975.5f, 0.22f, 0.06f);
      break;
    case UiSound::kPage: bell(scratch_, 0.0f, 1567.98f, 0.14f, 0.05f); break;
    case UiSound::kBack:  // a falling fourth: A6 then E6
      bell(scratch_, 0.0f, 1760.0f, 0.12f, 0.05f);
      bell(scratch_, 0.045f, 1318.5f, 0.16f, 0.045f);
      break;
    case UiSound::kLocked:  // low, muted, twice
      bell(scratch_, 0.0f, 392.0f, 0.09f, 0.07f);
      bell(scratch_, 0.07f, 370.0f, 0.10f, 0.06f);
      break;
  }
  for (float &v : scratch_) v *= kUiLevel;
  // Only the newest sound plays if they come faster than they end (holding a direction).
  if (SDL_GetAudioStreamQueued(ui_stream_) > kUiRate / 20 * static_cast<int>(sizeof(float))) SDL_ClearAudioStream(ui_stream_);
  SDL_PutAudioStreamData(ui_stream_, scratch_.data(), static_cast<int>(scratch_.size() * sizeof(float)));
  ++ui_played_;
}

}  // namespace rg
