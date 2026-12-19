// Sound through SDL. The board's 16,000 Hz mono samples go into one SDL audio stream, which resamples them to the
// device; the program paces the machine by how much sound is waiting (App::frames_due), so the game runs at the
// rate the device plays and the two stay in step with no change of pitch. A second stream on the same device plays
// the menus' own small sounds, which the program makes itself (no sound of the game's is used for them).
#pragma once
#include <SDL3/SDL.h>

#include <cstdint>
#include <vector>

namespace rg {

enum class UiSound { kMove, kConfirm, kBack, kLocked, kAdjust, kPage };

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

  // Queues the game's samples. Returns false if SDL refused them.
  bool push(const std::vector<int16_t> &samples);
  // Game samples queued and not yet played (at 16,000 Hz).
  int queued() const;
  // Drops what is queued.
  void clear();

  // Master volume 0..1 (both streams); the game's own level on top (0 while a menu covers it).
  void set_master(float v);
  void set_game_level(float v);
  float game_gain() const;  // as SDL holds it now
  float ui_gain() const;

  // Plays a menu sound, unless menu sounds are off.
  void ui(UiSound s, float pitch = 1.0f);
  void set_ui_enabled(bool on) { ui_on_ = on; }
  uint64_t ui_played() const { return ui_played_; }

 private:
  void apply_gains();
  SDL_AudioDeviceID device_ = 0;
  SDL_AudioStream *stream_ = nullptr;
  SDL_AudioStream *ui_stream_ = nullptr;
  float master_ = 0.8f, game_level_ = 1.0f;
  bool ui_on_ = true;
  uint64_t ui_played_ = 0;
  std::vector<float> scratch_;
};

}  // namespace rg
