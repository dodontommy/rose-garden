// The handheld's suspend and resume, and its menus at rest (the group `handheld-resume`): a credit played on a
// 1280 x 800 screen with the self-test's pad alone, paced by the system's clock as a player's, and in it:
//   handheld-picture        in play, the picture as large as it can be on the 1280 x 800 screen with each scaling,
//                           upright and turned a quarter: Fit as large as the screen holds (600 x 800 upright, 1066 x 800
//                           on its side), Whole-number at the largest whole scale (480 x 640, 960 x 720), centred, the
//                           side panels and the gadgets beside it taking none of it. Pictures handheld-play-*.png.
//   handheld-resume-clock   three made-up sleeps in play: the wall's clock five hours on with the loop's still (Linux's
//                           and macOS's clocks through a suspend), then both three hours on (Windows's), then the wall's
//                           thirty seconds on with the loop's still (a short one on Linux or macOS). Each pauses play
//                           in the loop that sees it, before any frame of it, the note saying why; after Resume (the
//                           pad's B) the board runs at its rate, no faster: its first second no more frames than the
//                           board's rate and a twentieth, no loop more than four, and on.
//   handheld-resume-sound   another playback device gone leaves play and the sound alone; the sound's own device gone
//                           (SDL's event for it) pauses play and closes the sound; a device come
//                           opens it again, its volumes as they were; after Resume the device mixes again.
//   handheld-resume-pad     the pad pulled out pauses play; plugged in again it is player 1's once more and its B
//                           resumes play.
//   handheld-resume-credit  after all of it the credit is the one begun: still a credit, still plain (a suspend makes
//                           nothing casual), every board frame in its recording, and the board ran no frame while paused.
//   handheld-idle           at 1280 x 800, the pause menu at rest and the title menu at rest (the board waiting behind it
//                           where it takes a coin): at most 2 pictures drawn in 2 s, the board still, the loop resting.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>

#include "app.h"
#include "screen.h"
#include "selftest_groups.h"
#include "selftest_state.h"
#include "selftest_util.h"

namespace rg {
namespace {

constexpr int kHandheldResumePhase = 131;
constexpr SDL_Point kDeck{1280, 800};
constexpr uint64_t kHour = 3'600'000'000'000ull;

struct Finding {
  bool ok = true;
  std::string note;
  void add(bool good, const std::string &s) {
    ok = ok && good;
    note += (note.empty() ? "" : "; ") + s;
  }
};

struct Probe {
  Finding picture, clock, sound, pad, credit, idle;
  uint64_t frame0 = 0, gaps0 = 0, t0 = 0, run0 = 0;
  int64_t rec_off = 0;   // the board's frames less the credit's recorded ones, at the credit's start
  uint64_t paused_frames = 0;  // frames the board ran while paused (none wanted)
  int most_in_loop = 0;
  uint64_t last_frame = 0;
  float ui_gain0 = 0, game_gain0 = 0;
  uint64_t mixes0 = 0;
  // A stretch at rest, counted.
  bool on = false;
  int tries = 0;
  uint64_t since = 0, rest_t0 = 0, draws0 = 0, rest_frame0 = 0, loops0 = 0;
  std::string woke;
};

std::string frames_note(uint64_t n) { return std::to_string(n) + (n == 1 ? " frame" : " frames"); }

}  // namespace

namespace {
struct HandheldResumeSteps;
}  // namespace

template <>
void App::group_steps<HandheldResumeSteps>() {
  auto &S_ = st_->script;
  test_canvas_ = kDeck;
  st_->pad_hints = true;
  auto g = std::make_shared<Probe>();
  auto step = [this](const std::string &name, bool ok, const std::string &note) {
    st_->log->steps.push_back({name, ok, "", note});
  };
  auto wait = [this](uint64_t n) { return [this, n] { return st_->stage_frames >= n; }; };
  auto run = [&](std::function<void()> f) {
    S_.push_back([f] {
      f();
      return true;
    });
  };
  // A button of the self-test's pad: held three loops, let go, five more.
  auto pad = [&](SDL_GamepadButton b) {
    S_.push_back([this, b] {
      if (st_->pad && st_->stage_frames == 0) SDL_SetJoystickVirtualButton(st_->pad, b, true);
      if (st_->stage_frames < 3) return false;
      if (st_->pad) SDL_SetJoystickVirtualButton(st_->pad, b, false);
      return true;
    });
    S_.push_back(wait(5));
  };
  // Paced by the system's clock as a player's play is, or as fast as it goes.
  auto as_player = [this](bool on) {
    st_->as_player = on;
    real_timing_ = on;
    last_tick_ns_ = SDL_GetTicksNS();
  };
  auto paused = [this] { return mode_ == Mode::kMenu && ui_->page() == Page::kPause; };
  // Until paused, or 60 loops; the board's frames meanwhile counted.
  auto until_paused = [&] {
    S_.push_back([=, this] { return paused() || st_->stage_frames >= 60; });
  };
  // Resumed with the pad's B, then a second of play by the clock: its frames, and the most a loop ran.
  auto resume_and_play = [&](Finding &f, const std::string &what) {
    pad(SDL_GAMEPAD_BUTTON_EAST);
    S_.push_back([=, this] { return mode_ == Mode::kGame || st_->stage_frames >= 60; });
    run([=, this] {
      g->t0 = SDL_GetTicksNS();
      g->run0 = g->last_frame = machine_ ? machine_->frame() : 0;
      g->most_in_loop = 0;
    });
    S_.push_back([=, this] {
      const uint64_t f = machine_ ? machine_->frame() : 0;
      g->most_in_loop = std::max(g->most_in_loop, static_cast<int>(f - g->last_frame));
      g->last_frame = f;
      return SDL_GetTicksNS() - g->t0 >= 1'000'000'000ull;
    });
    run([=, this, &f] {
      const double secs = static_cast<double>(SDL_GetTicksNS() - g->t0) / 1e9;
      const uint64_t ran = (machine_ ? machine_->frame() : 0) - g->run0;
      const double most = kFrameRate * secs * 1.05 + 2;
      const bool live = mode_ == Mode::kGame;
      f.add(live && ran >= 10 && static_cast<double>(ran) <= most && g->most_in_loop <= 4,
            what + ": B resumed play" + (live ? "" : " (NOT: still paused)") + ", then " + frames_note(ran) + " in " +
                std::to_string(secs).substr(0, 4) + " s (at most " + std::to_string(static_cast<int>(most)) +
                "), at most " + std::to_string(g->most_in_loop) + " in a loop (at most 4)");
    });
  };
  // A made-up sleep: the loop stands half a second, and the clocks resume_watch reads move on by `mono` and `wall`.
  auto sleep_in_play = [&](Finding &f, const std::string &what, uint64_t mono, int64_t wall) {
    run([=, this] {
      g->frame0 = machine_ ? machine_->frame() : 0;
      g->gaps0 = gaps_seen_;
      SDL_DelayNS(500'000'000ull);
      st_->mono_skew_ns += mono;
      st_->wall_skew_ns += wall;
    });
    until_paused();
    run([=, this, &f] {
      const uint64_t ran = (machine_ ? machine_->frame() : 0) - g->frame0;
      const bool seen = gaps_seen_ == g->gaps0 + 1;
      const bool noted = note_ == tr(S::kResumedPaused);
      f.add(seen && paused() && ran == 0 && noted,
            what + ": " + (seen ? "seen as a suspend" : "NOT seen as a suspend") + ", " +
                (paused() ? "play paused" : "play NOT paused") + " after " + frames_note(ran) + " (none wanted)" +
                (noted ? ", the note saying so" : ", the note NOT said (\"" + note_ + "\")"));
    });
    S_.push_back(wait(20));  // a moment on the pause menu, the board still
    run([=, this, &f] {
      const uint64_t ran = (machine_ ? machine_->frame() : 0) - g->frame0;
      g->paused_frames += ran;
      if (ran) f.add(false, what + ": the board ran " + frames_note(ran) + " under the pause menu");
    });
    resume_and_play(f, what);
  };
  // Two seconds at rest, counted (as light-frame counts them): at most 2 pictures, no board frame, a resting loop. A
  // stretch woken by an event from outside is counted again, three times at most.
  auto rest_counted = [&](const std::string &what, Page page) {
    run([=, this] {
      st_->idle_test = true;
      poke();
      g->on = false;
      g->tries = 0;
      g->woke.clear();
      g->since = SDL_GetTicksNS();
    });
    S_.push_back([=, this] {
      const uint64_t now = SDL_GetTicksNS();
      if (!g->on) {
        if ((now <= redraw_until_ns_ + 300'000'000ull || ui_->animating(ui_now())) && now - g->since < 10'000'000'000ull)
          return false;
        g->on = true;
        g->rest_t0 = now;
        g->draws0 = draws_;
        g->rest_frame0 = machine_ ? machine_->frame() : 0;
        g->loops0 = ui_frames_;
        st_->events_seen.clear();
        return false;
      }
      if (now - g->rest_t0 < 2'000'000'000ull) return false;
      const uint64_t drawn = draws_ - g->draws0, frames = (machine_ ? machine_->frame() : 0) - g->rest_frame0,
                     loops = ui_frames_ - g->loops0;
      const bool rested = drawn <= 2 && frames == 0 && loops <= 20 && ui_->page() == page;
      g->woke = std::to_string(drawn) + " pictures drawn in 2 s (at most 2), " + std::to_string(loops) +
                " loops (at most 20), the board ran " + frames_note(frames) + " (stretch " + std::to_string(g->tries + 1) + ")";
      if (!rested && !st_->events_seen.empty() && g->tries < 2) {
        ++g->tries;
        g->on = false;
        g->since = now;
        return false;
      }
      g->idle.add(rested, what + ": " + g->woke);
      st_->idle_test = false;
      return true;
    });
  };

  // The art, the title menu, the board waiting behind it; Play with the pad's A.
  S_.push_back([this] {
    const bool done = art_.ok() || (art_job_.done() && !art_job_.running()) || SDL_GetTicksNS() - st_->started_ns > 150000000000ull;
    if (done) st_->waiting_for_art = false;
    return done;
  });
  S_.push_back([this] { return machine_ && machine_->frame() >= boot_hold_frame() && ui_->page() == Page::kTitle; });
  run([this] { ui_->set_selection(Page::kTitle, 0); });
  S_.push_back(wait(4));
  pad(SDL_GAMEPAD_BUTTON_SOUTH);
  S_.push_back([this] { return mode_ == Mode::kGame || st_->stage_frames >= 120; });
  // A coin and Start (the pad's Back and Start), and a few seconds of the credit.
  S_.push_back(wait(30));
  pad(SDL_GAMEPAD_BUTTON_BACK);
  S_.push_back(wait(40));
  pad(SDL_GAMEPAD_BUTTON_START);
  S_.push_back(wait(200));

  // handheld-picture: each scaling, upright and on its side, drawn and held against the largest the screen holds.
  run([=, this] {
    const Settings was = settings_;
    struct Way {
      int rotation;
      Scaling scaling;
      const char *name;
    };
    const Way ways[] = {{0, Scaling::kFit, "upright-fit"},
                        {0, Scaling::kInteger, "upright-whole"},
                        {90, Scaling::kFit, "side-fit"},
                        {90, Scaling::kInteger, "side-whole"}};
    for (const Way &w : ways) {
      settings_.rotation = w.rotation;
      settings_.scaling = w.scaling;
      apply_settings(false);
      render();
      std::vector<uint8_t> rgb;
      int cw = 0, ch = 0;
      const bool shot = read_canvas(rgb, cw, ch) && write_png(st_->out / ("handheld-play-" + std::string(w.name) + ".png"), rgb, cw, ch);
      present();
      const ScreenLayout l = layout_screen(settings_, cw, ch);
      const int gw = l.side ? GameScreen::kGameH : GameScreen::kGameW, gh = l.side ? GameScreen::kGameW : GameScreen::kGameH;
      const int fw = static_cast<int>(l.footprint.w), fh = static_cast<int>(l.footprint.h);
      // The largest: Fit, within a pixel or two of the screen's height or width (even sizes); Whole, the next whole
      // scale too large for it.
      const bool inside = fw <= cw && fh <= ch;
      bool largest = false;
      if (w.scaling == Scaling::kFit) {
        largest = (ch - fh <= 2 || cw - fw <= 2) &&
                  std::abs(static_cast<double>(fw) / fh - static_cast<double>(gw) / gh) < 0.01;
      } else {
        const int k = fw / gw;
        largest = k >= 1 && fw == k * gw && fh == k * gh && ((k + 1) * gw > cw || (k + 1) * gh > ch);
      }
      const bool centred = std::abs(l.footprint.x - (cw - fw) / 2.0f) <= 1 && std::abs(l.footprint.y - (ch - fh) / 2.0f) <= 1;
      g->picture.add(shot && cw == kDeck.x && ch == kDeck.y && inside && largest && centred,
                     std::string(w.name) + ": " + std::to_string(fw) + " x " + std::to_string(fh) + " on " +
                         std::to_string(cw) + " x " + std::to_string(ch) + (largest ? "" : " (NOT the largest)") +
                         (centred ? "" : " (NOT centred)") + (shot ? "" : " (NO picture)"));
    }
    settings_ = was;
    apply_settings(false);
    step("handheld-picture", g->picture.ok, g->picture.note);
  });
  S_.push_back(wait(10));
  run([=, this] {
    g->rec_off = static_cast<int64_t>(machine_ ? machine_->frame() : 0) - static_cast<int64_t>(rec_.frames);
    as_player(true);
  });
  S_.push_back(wait(30));

  // handheld-resume-clock
  sleep_in_play(g->clock, "the wall's clock 5 h on, the loop's still", 0, static_cast<int64_t>(5 * kHour));
  sleep_in_play(g->clock, "both clocks 3 h on", 3 * kHour, static_cast<int64_t>(3 * kHour));
  // A short sleep (a handheld's lid closed for half a minute) on Linux or macOS: only the wall's clock moves.
  sleep_in_play(g->clock, "the wall's clock 30 s on, the loop's still", 0, 30'000'000'000ll);
  run([=] { step("handheld-resume-clock", g->clock.ok, g->clock.note); });

  // handheld-resume-sound
  run([=, this] {
    g->ui_gain0 = audio_.ui_gain();
    g->game_gain0 = audio_.game_gain();
    g->frame0 = machine_ ? machine_->frame() : 0;
    const bool had = audio_.ok();
    g->sound.add(had, had ? "sound open" : "NO sound open to lose");
    // First another playback device goes (a screen's HDMI sound): nothing of the program's.
    SDL_Event e{};
    e.type = SDL_EVENT_AUDIO_DEVICE_REMOVED;
    e.adevice.timestamp = SDL_GetTicksNS();
    e.adevice.which = audio_.device() + 0x1000;
    e.adevice.recording = false;
    SDL_PushEvent(&e);
  });
  S_.push_back(wait(20));
  run([=, this] {
    const bool on = !paused() && mode_ == Mode::kGame && audio_.ok() && !audio_lost_;
    g->sound.add(on, std::string("another device gone: ") + (on ? "play and the sound go on" : "play paused or the sound closed"));
    g->frame0 = machine_ ? machine_->frame() : 0;
    SDL_Event e{};
    e.type = SDL_EVENT_AUDIO_DEVICE_REMOVED;
    e.adevice.timestamp = SDL_GetTicksNS();
    e.adevice.which = audio_.device();
    e.adevice.recording = false;
    SDL_PushEvent(&e);
  });
  until_paused();
  run([=, this] {
    const uint64_t ran = (machine_ ? machine_->frame() : 0) - g->frame0;
    g->sound.add(paused() && !audio_.ok() && audio_lost_ && ran <= 1,
                 std::string("its device gone: ") + (paused() ? "play paused" : "play NOT paused") + " after " +
                     frames_note(ran) + ", " + (!audio_.ok() ? "the sound closed" : "the sound NOT closed") +
                     (note_ == tr(S::kSoundLostPaused) ? ", the note saying so" : ", the note NOT said"));
    g->frame0 = machine_ ? machine_->frame() : 0;
    SDL_Event e{};
    e.type = SDL_EVENT_AUDIO_DEVICE_ADDED;
    e.adevice.timestamp = SDL_GetTicksNS();
    e.adevice.which = 0x7fff;
    e.adevice.recording = false;
    SDL_PushEvent(&e);
  });
  S_.push_back([this] { return audio_.ok() || st_->stage_frames >= 30; });
  run([=, this] {
    const float ui = audio_.ui_gain();
    const bool same = audio_.ok() && std::fabs(ui - g->ui_gain0) < 1e-5f;
    g->sound.add(same && !audio_lost_ && paused(),
                 std::string("a device come: ") + (audio_.ok() ? "the sound open again" : "the sound NOT open again") +
                     (same ? ", the menus' volume as it was" : ", the menus' volume NOT as it was") +
                     (paused() ? ", play still paused for the player" : ", play NOT paused"));
    g->paused_frames += (machine_ ? machine_->frame() : 0) - g->frame0;
    g->mixes0 = audio_.mixes();
  });
  resume_and_play(g->sound, "after the device came");
  run([=, this] {
    const float game = audio_.game_gain();
    const bool same = std::fabs(game - g->game_gain0) < 1e-5f;
    const bool mixing = audio_.mixes() > g->mixes0;
    g->sound.add(same && mixing, std::string("in play, the game's volume ") + (same ? "as it was" : "NOT as it was") +
                                     (mixing ? ", the device mixing" : ", the device NOT mixing"));
    step("handheld-resume-sound", g->sound.ok, g->sound.note);
  });

  // handheld-resume-pad
  run([=, this] {
    g->frame0 = machine_ ? machine_->frame() : 0;
    if (st_->pad) SDL_CloseJoystick(st_->pad);
    st_->pad = nullptr;
    if (st_->pad_id) SDL_DetachVirtualJoystick(st_->pad_id);
    st_->pad_id = 0;
  });
  until_paused();
  run([=, this] {
    const uint64_t ran = (machine_ ? machine_->frame() : 0) - g->frame0;
    g->pad.add(paused() && ran <= 1, std::string("pulled out: ") + (paused() ? "play paused" : "play NOT paused") +
                                         " after " + frames_note(ran));
    g->frame0 = machine_ ? machine_->frame() : 0;
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    desc.axis_mask = (1u << SDL_GAMEPAD_AXIS_COUNT) - 1;
    desc.button_mask = (1u << SDL_GAMEPAD_BUTTON_COUNT) - 1;
    desc.name = "Rose Garden self-test pad";
    st_->pad_id = SDL_AttachVirtualJoystick(&desc);
    if (st_->pad_id) st_->pad = SDL_OpenJoystick(st_->pad_id);
  });
  S_.push_back(wait(10));
  run([=, this] {
    const int player = st_->pad_id ? input_.player_of_pad(st_->pad_id) : -2;
    g->pad.add(player == 0 && paused(), std::string("plugged in again: ") +
                                            (player == 0 ? "player 1's" : "NOT player 1's") +
                                            (paused() ? ", play still paused" : ", play NOT paused"));
    g->paused_frames += (machine_ ? machine_->frame() : 0) - g->frame0;
  });
  resume_and_play(g->pad, "its B");
  run([=] { step("handheld-resume-pad", g->pad.ok, g->pad.note); });

  // handheld-resume-credit
  run([=, this] {
    const int64_t off = static_cast<int64_t>(machine_ ? machine_->frame() : 0) - static_cast<int64_t>(rec_.frames);
    g->credit.add(rec_.credit, rec_.credit ? "still a credit" : "NOT a credit any more");
    g->credit.add(!rec_.casual, rec_.casual ? "made CASUAL" : "still plain");
    g->credit.add(off == g->rec_off, off == g->rec_off ? "every board frame recorded (" + std::to_string(rec_.frames) + ")"
                                                       : "the recording " + std::to_string(off - g->rec_off) + " frames OFF the board's");
    g->credit.add(g->paused_frames == 0, frames_note(g->paused_frames) + " run while paused (none wanted)");
    g->credit.add(!replay_done_ && mode_ == Mode::kGame, mode_ == Mode::kGame ? "in play" : "NOT in play");
    step("handheld-resume-credit", g->credit.ok, g->credit.note);
  });

  // handheld-idle: the pause menu at rest (the pad's Guide opens it), then the title menu at rest.
  pad(SDL_GAMEPAD_BUTTON_GUIDE);
  until_paused();
  run([=] { as_player(false); });
  rest_counted("the pause menu", Page::kPause);
  run([this] { ui_->actions.push_back(Action::kQuitToMenu); });
  S_.push_back([this] { return (mode_ == Mode::kMenu && ui_->page() == Page::kTitle) || st_->stage_frames > 600; });
  S_.push_back([this, t0 = std::make_shared<uint64_t>(0)] {
    const uint64_t now = SDL_GetTicksNS();
    if (*t0 == 0) *t0 = now;
    return (machine_ && machine_->frame() >= boot_hold_frame()) || now - *t0 >= 60'000'000'000ull;
  });
  rest_counted("the title menu, the board waiting behind it", Page::kTitle);
  run([=, this] {
    step("handheld-idle", g->idle.ok && canvas_w_ == kDeck.x && canvas_h_ == kDeck.y,
         "on a 1280 x 800 screen: " + g->idle.note);
  });
  S_.push_back(wait(4));
  run([this] { quit_ = true; });
}

namespace {

[[maybe_unused]] const bool kGroupSteps =
    selftest_steps([](int p) { return p == kHandheldResumePhase; }, &App::group_steps<HandheldResumeSteps>);
[[maybe_unused]] const bool kGroup = selftest_group("handheld-resume", 501, [](SelftestRun &r) {
  r.guided_start(kHandheldResumePhase, "selftest-handheld-resume");
});

}  // namespace

}  // namespace rg
