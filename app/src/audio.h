// Sound through SDL. The board's 16,000 Hz mono samples go into one SDL audio stream, which resamples them to the
// device; the program paces the machine by how much sound is waiting (App::frames_due), so the game runs at the
// rate the device plays and the two stay in step with no change of pitch. A second stream on the same device plays
// the menus' own small sounds, which the program makes itself (no sound of the game's is used for them).
//
// The amplifier: the board's chip plays far under full scale, each game at its own level, because the cabinet's
// amplifier made it up. So the game's stream is amplified by a fixed gain a game (GameDesc::sound_gain, measured:
// docs/notes/findings.md, "The sound's level"), times the player's volume for that game and the master volume, and the
// finished mix goes through a limiter (limiter.h) as the last thing before the device. The samples given to push()
// are the board's own and stay as they are.
#pragma once
#include <SDL3/SDL.h>

#include <atomic>
#include <cstdint>
#include <vector>

#include "limiter.h"

namespace rg {

enum class UiSound { kMove, kConfirm, kBack, kLocked, kAdjust, kPage };
inline constexpr int kUiSounds = 6;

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
  SDL_AudioDeviceID device() const { return device_; }  // 0 when none is open (for the log)

  // Queues the game's samples. Returns false if SDL refused them.
  bool push(const std::vector<int16_t> &samples);
  // Game samples queued and not yet played (at 16,000 Hz).
  int queued() const;
  // Drops what is queued.
  void clear();

  // Master volume 0..1 (both streams); the game's own level on top (0 while a menu covers it).
  void set_master(float v);
  void set_game_level(float v);
  // The game being played: its amplifier's gain (GameDesc::sound_gain) and the player's volume for it (1: 100%).
  void set_game(float amplifier, float volume);
  float game_gain() const;  // as SDL holds it now (its room in the mix made up)
  float ui_gain() const;

  // The museum's sounds (app_museum.cpp): a stream of their own, 16-bit at the chip's 16,000 a second, as loud as the
  // game in play (its amplifier, the player's volume for it and the master volume), whatever the menus do to the game's.
  bool push_museum(const std::vector<int16_t> &samples);
  int museum_queued() const;  // samples not yet played
  void clear_museum();
  void flush_museum();  // nothing more to come: what the converter holds back is let through
  float museum_gain() const;  // as SDL holds it now (its room in the mix made up)

  // Plays a menu sound, unless menu sounds are off.
  void ui(UiSound s, float pitch = 1.0f);
  void set_ui_enabled(bool on) { ui_on_ = on; }
  uint64_t ui_played() const { return ui_played_; }

  // For the self-test: what leaves the program for the device, from here on, is also kept in `out` (the first
  // channel, after the limiter, -1..1). Null stops it.
  void listen(std::vector<float> *out);
  // Holds the device still (what is queued waits), or lets it go on.
  void hold(bool on);
  // Lets the streams play out what they still hold for their resampler. Returns the bytes left for the device.
  int finish();
  // The device's mixes so far (its thread counts each it hands on): a mix begun after a moment has its sound in.
  uint64_t mixes() const { return mixes_.load(std::memory_order_acquire); }
  int device_rate() const;
  const Limiter &limiter() const { return limiter_; }  // read while listen() is off and the device held

 private:
  static void SDLCALL last_stage(void *self, const SDL_AudioSpec *spec, float *buffer, int bytes);  // SDL's thread
  void apply_gains();
  SDL_AudioDeviceID device_ = 0;
  SDL_AudioStream *stream_ = nullptr;
  SDL_AudioStream *ui_stream_ = nullptr;
  SDL_AudioStream *museum_stream_ = nullptr;
  float master_ = 0.8f, game_level_ = 1.0f, amplifier_ = 1.0f, game_volume_ = 1.0f;
  Limiter limiter_;                  // SDL's thread's, once the device is open
  std::vector<float> *heard_ = nullptr;
  std::atomic<uint64_t> mixes_{0};
  bool ui_on_ = true;
  uint64_t ui_played_ = 0;
  std::vector<float> scratch_;
};

}  // namespace rg
