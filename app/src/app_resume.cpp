// A suspend and resume, as a handheld does when its lid closes or its power button is pressed, and the sound device
// going and coming back.
//
// Nothing tells a desktop program that the computer slept: it sees a loop that took hours. Which clock shows them
// differs: the loop's clock (SDL_GetTicksNS) counts on through a sleep on Windows and stands still through one on Linux
// and macOS, where only the wall's clock (SDL_GetCurrentTime) moves on. So each loop holds both against the last loop's:
// the loop's clock having stood this long in play (play's loops come every frame), or the wall's having moved on far
// further than the loop's, is a suspend. Then play pauses, as when a player's pad is pulled out, and the time away is let
// go: no board frames owed for it (the pacer and frames_due start from now), the sound's queue from empty. The board
// itself saw nothing: its frames, the credit's recording and the scores go on from the frame it stood on.
#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdio>
#include <string>

#include "app.h"
#include "log_info.h"
#include "run_log.h"
#include "selftest_state.h"

namespace rg {
namespace {

constexpr uint64_t kMonoGap = 10'000'000'000ull;  // the loop's clock stood this long between two loops in play
// The wall's clock moved this much further than the loop's: on Linux (a Steam Deck) and macOS the only sign of a
// sleep, so a short one counts too. Their two clocks otherwise keep within milliseconds of each other; a wall clock
// set by hand or by the network as far pauses play too, which is harmless.
constexpr int64_t kWallGap = 5'000'000'000ll;

std::string seconds_shown(double s) {
  char b[48];
  if (s >= 3600)
    std::snprintf(b, sizeof b, "%.1f h", s / 3600);
  else
    std::snprintf(b, sizeof b, "%.1f s", s);
  return b;
}

}  // namespace

void App::resume_watch() {
  uint64_t mono = SDL_GetTicksNS();
  SDL_Time wall = 0;
  if (!SDL_GetCurrentTime(&wall)) wall = 0;
  if (st_) {
    // The self-test's made-up sleeps (handheld-resume): the clocks as a computer that slept would show them.
    mono += st_->mono_skew_ns;
    wall += st_->wall_skew_ns;
  }
  const uint64_t last_mono = watch_mono_;
  const int64_t last_wall = watch_wall_;
  watch_mono_ = mono;
  watch_wall_ = wall;
  if (last_mono == 0 || last_wall == 0 || wall == 0) return;
  const uint64_t dm = mono - last_mono;
  const int64_t dw = wall - last_wall;
  // A menu at rest sleeps between loops as long as nothing comes: only play's loops are held to the loop's clock.
  if (mode_ == Mode::kGame && dm > kMonoGap) {
    after_gap("the loop's clock stood " + seconds_shown(static_cast<double>(dm) / 1e9));
  } else if (dw - static_cast<int64_t>(dm) > kWallGap || dw < -kWallGap) {
    after_gap("the wall's clock moved " + seconds_shown(static_cast<double>(dw) / 1e9) + " in a loop of " +
              seconds_shown(static_cast<double>(dm) / 1e9));
  }
}

void App::after_gap(const std::string &why) {
  ++gaps_seen_;
  const bool playing = mode_ == Mode::kGame;
  runlog::line("a suspend and resume, it seems (" + why + ")" + (playing ? ": play paused" : ""));
  // The time away is not caught up: the frames from now at the board's rate, the sound's queue from empty.
  pacer_.reset();
  last_tick_ns_ = SDL_GetTicksNS();
  frame_credit_ = 0;
  audio_.clear();
  queued_avg_ = queue_target_;
  if (playing) {
    pause();
    show_note(tr(S::kResumedPaused));
  }
  poke("a suspend and resume");
}

void App::suit_small_screen() {
  if (settings_.first_run_done) return;
  std::string why;
  const char *deck = SDL_getenv("SteamDeck");
  const bool on_deck = deck && *deck && std::string(deck) != "0";
  if (on_deck) why = "SteamDeck in the environment";
  int w = 0, h = 0;
  if (selftest_mode()) {
    w = test_canvas_.x;
    h = test_canvas_.y;
  } else if (const SDL_DisplayMode *m = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window_))) {
    w = m->w;
    h = m->h;
  }
  if (why.empty() && w > 0 && h > 0 && std::max(w, h) <= 1280 && std::min(w, h) <= 800)
    why = "a screen of " + std::to_string(w) + " x " + std::to_string(h);
  if (why.empty()) return;
  const bool windowed = settings_.window == WindowMode::kWindowed;
  if (windowed) settings_.window = WindowMode::kBorderless;
  settings_.scaling = Scaling::kFit;
  if (settings_.gadget_layout == GadgetLayout::kFull) settings_.gadget_layout = GadgetLayout::kCompact;
  ui_->set_small_screen(true);
  if (on_deck) ui_->set_device(Device::kPad);  // a Deck's controls are its pad
  if (windowed) apply_window();
  save_settings_now();
  runlog::line("the first start on a small screen (" + why + "): full screen, the picture fitted, the gadgets compact");
}

void App::audio_event(const SDL_Event &e) {
  if (e.adevice.recording) return;  // a microphone: nothing of the program's
  if (e.type == SDL_EVENT_AUDIO_DEVICE_REMOVED) {
    const bool ours = audio_.ok() && e.adevice.which == audio_.device();
    runlog::line(std::string("a sound device went away") + (ours ? ": the one the sound was on" : ""));
    if (!ours) return;  // another device (a screen's HDMI sound, a headset off): the sound plays on
    // Its streams play nowhere now: closed, to be opened again on the device that comes.
    audio_.close();
    audio_lost_ = true;
    if (mode_ == Mode::kGame) {
      pause();
      show_note(tr(S::kSoundLostPaused));
    }
    poke("a sound device gone");
    return;
  }
  if (e.type != SDL_EVENT_AUDIO_DEVICE_ADDED || !(audio_lost_ || !audio_.ok())) return;
  // A device came where the sound had none (its own gone, or none at the start): the system's default, opened again,
  // with the volumes as they were (Audio keeps them).
  if (audio_.open()) {
    audio_lost_ = false;
    audio_.clear();
    queued_avg_ = queue_target_;
    runlog::log_audio(audio_.device());
    runlog::line("sound open again");
    show_note(tr(S::kSoundBack));
    poke("a sound device come");
  }
}

}  // namespace rg
