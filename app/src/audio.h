// The board's sound through SDL: the chip's 16,000 Hz mono samples go into an SDL audio stream, which resamples
// them to the device. The program paces the machine by how much sound is waiting (App::frames_due), so the game
// runs at the rate the device plays and the two stay in step with no change of pitch.
#pragma once
#include <SDL3/SDL.h>

#include <cstdint>
#include <vector>

namespace rg {

class Audio {
 public:
  Audio() = default;
  Audio(const Audio &) = delete;
  Audio &operator=(const Audio &) = delete;
  ~Audio() { close(); }
  void close();  // before SDL quits

  // Opens the default playback device (or SDL's dummy driver in the self-test). Returns false if there is none;
  // the program then runs without sound.
  bool open();
  bool ok() const { return stream_ != nullptr; }

  // Queues samples. Returns false if SDL refused them.
  bool push(const std::vector<int16_t> &samples);
  // Samples queued and not yet played (at 16,000 Hz).
  int queued() const;
  // Drops what is queued.
  void clear();

 private:
  SDL_AudioStream *stream_ = nullptr;
};

}  // namespace rg
