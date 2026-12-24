// The loop (app.h): run() and its start, and the board's frames, paced to its rate, and its picture.
#include "app.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "app_parts.h"
#include "ink_log.h"
#include "log_info.h"
#include "machine_engine.h"
#include "power_on_clock.h"
#include "run_log.h"
#include "selftest_groups.h"
#include "selftest_state.h"
#include "utf8.h"

namespace rg {

namespace {

// The arguments as one line, each with spaces in it quoted.
std::string args_line(const std::vector<std::string> &args) {
  if (args.empty()) return "(none)";
  std::string out;
  for (const std::string &a : args) {
    if (!out.empty()) out += ' ';
    out += a.find(' ') == std::string::npos && !a.empty() ? a : "\"" + a + "\"";
  }
  return out;
}

}  // namespace

using namespace app_parts;

int App::frames_due() {
  const bool slow = slow_ && !fast_ && mode_ == Mode::kGame;
  if (selftest_mode() && !real_timing_) {
    // As fast as it goes, nobody watching: one frame a loop, three fast-forwarded (or as many as a start that looks at
    // no picture asks), one every other in slow motion.
    if (slow) return (slow_phase_ = !slow_phase_) ? 1 : 0;
    if (fast_ && st_ && st_->fast_frames > 0) return st_->fast_frames;
    return fast_ ? kFastForward : 1;
  }
  const uint64_t now = SDL_GetTicksNS();
  double dt = static_cast<double>(now - last_tick_ns_) / 1e9;
  last_tick_ns_ = now;
  if (dt > 0.25) dt = 1.0 / kFrameRate;  // after a stall (a dragged window), carry on rather than catch up
  double rate = kFrameRate;
  if (slow) {
    // Half the board's rate; each sample is played twice (run_frame), so the sound keeps its pace an octave down.
    frame_credit_ += dt * rate * 0.5;
    const int n = std::min(static_cast<int>(frame_credit_), 2);
    frame_credit_ -= static_cast<int>(frame_credit_);
    return n;
  }
  if (fast_) {
    // Fast-forward: three frames for each of the board's, without sound (run_frame).
    frame_credit_ += dt * rate * kFastForward;
    const int n = std::min(static_cast<int>(frame_credit_), 4 * kFastForward);
    frame_credit_ -= static_cast<int>(frame_credit_);
    return n;
  }
  if (audio_.ok()) {
    const int queued = audio_.queued();
    if (queued > 6 * queue_target_) {
      audio_.clear();  // far behind (after a stall): drop the backlog rather than play it late
      queued_avg_ = 0;
    } else {
      queued_avg_ += (queued - queued_avg_) * 0.05;
    }
    rate *= 1.0 + std::clamp((queue_target_ - queued_avg_) / queue_target_ * 0.01, -0.005, 0.005);
  }
  frame_credit_ += dt * rate;
  int n = static_cast<int>(frame_credit_);
  frame_credit_ -= n;
  if (n > 4) n = 4;
  return n;
}

void App::run_frame(bool live) {
  if (test_frames_ > 0 && --test_frames_ == 0) input_.press(ibara::Button::test, false);
  if (restart_.on) {
    const uint64_t f = machine_->frame() + 1;
    using B = ibara::Button;
    input_.press(B::coin1, f >= restart_.coin_at && f < restart_.coin_at + 6);
    input_.press(B::start1, f >= restart_.start_at && f < restart_.start_at + 6);
  }
  if (player_) {
    player_->apply(*machine_);  // a replay: the inputs it recorded, not the player's
  } else {
    // The self-tests' presses, by the frame; nothing outside them.
    if (st_) ach_inputs(), versus_inputs(), games_gadget_inputs(), games_ach_inputs(), session_inputs(), drop_inputs();
    input_.apply(*machine_, live);
    rec_.note(*machine_);  // what the board is given, frame by frame, for the credit's replay
  }
  machine_->run_frame();
  story_.after_frame(*machine_);  // reads; changes nothing
  const bool plain = !player_ && earns(rec_);
  gadgets_.after_frame(*machine_, SDL_GetTicksNS(), plain);  // they read; they change nothing
  if (const std::string e = gadgets_.take_problem(); !e.empty()) warn(e);
  if (st_) versus_after_frame(), games_gadget_after_frame(), games_ach_after_frame(), drop_after_frame();
  ach_.after_frame(*machine_, plain);  // reads too; reports a plain credit's
  sound_.clear();
  machine_->take_sound(sound_);
  const bool slow = slow_ && !fast_ && live;
  if (fast_ || (stepping_ && live)) {
    audio_.clear();  // fast-forward and frame advance are silent
  } else if (slow) {
    std::vector<int16_t> twice(sound_.size() * 2);
    for (size_t i = 0; i < sound_.size(); ++i) twice[2 * i] = twice[2 * i + 1] = sound_[i];
    if (!audio_.push(twice) && st_) st_->push_failed = true;
  } else if (!audio_.push(sound_) && st_) {
    st_->push_failed = true;
  }
  if (selftest_mode() && audio_.queued() > 16000) audio_.clear();  // the dummy device plays in real time
  if (++frames_since_save_check_ >= 300) {  // the scores, a few seconds after the game writes them
    frames_since_save_check_ = 0;
    save_eeprom_now();
  }
  if (player_ && machine_->frame() >= player_->frames()) end_replay();
}

void App::update_picture() {
  // The board draws 320 x 240; MAME shows it turned 270 degrees (ROT270), so the player sees it upright, 240 x 320:
  // the board's right edge is the top of the picture.
  const std::vector<uint32_t> &src = machine_->screen();
  constexpr int SW = ibara::Machine::kScreenWidth;
  bool any = false;
  for (int y = 0; y < kGameHeight; ++y)
    for (int x = 0; x < kGameWidth; ++x) {
      const uint32_t p = src[static_cast<size_t>(x) * SW + (SW - 1 - y)];
      upright_[static_cast<size_t>(y) * kGameWidth + x] = p;
      any = any || (p & 0xffffff);
    }
  game_drawn_ = game_drawn_ || any;
  SDL_UpdateTexture(game_tex_, nullptr, upright_.data(), kGameWidth * 4);
}

int App::run() {
  // The log is the first thing once the data folder is known (run_log.h): without it the program goes on.
  runlog::open(opt_.data);
  runlog::line("arguments: " + args_line(opt_.args));
  try {
    exit_code_ = run_loop();
  } catch (const std::exception &e) {
    // A line that ends the log: written even past the 1 MB at which ordinary lines stop.
    runlog::end_line(std::string("error: the program stops on an error: ") + e.what());
    exit_code_ = -1;
    throw;
  } catch (...) {
    runlog::end_line("error: the program stops on an error of an unknown kind");
    exit_code_ = -1;
    throw;
  }
  return exit_code_;
}

int App::run_loop() {
  start_ns_ = SDL_GetTicksNS();
  {
    std::error_code ec;
    std::filesystem::create_directories(opt_.data, ec);
    if (ec) warn("cannot make the data folder " + runlog::shown(opt_.data) + ": " + ec.message());
    std::string warning;
    settings_ = load_settings(opt_.data, warning);
    if (!warning.empty()) warn(warning);
    runlog::stage("settings", std::filesystem::exists(settings_path(opt_.data), ec)
                                  ? "settings read from " + runlog::shown(settings_path(opt_.data))
                                  : "settings: none kept yet, so the defaults");
    // Saves of the first versions, from before each game had a folder, belong to Ibara.
    std::string error;
    const std::string moved = carry_over_legacy_saves(opt_.data, default_game().id, error);
    if (!error.empty()) warn(error);
    if (!moved.empty()) warn(moved);
  }
  // How this run reports achievements: to the launcher (for the game it started), to the library's test log, or not.
  ach_.open(opt_.data, opt_.play.value_or(""));
  {
    // The program's words: lang/ beside it, and a lang/ in the data folder for a language a person adds there.
    const std::filesystem::path exe_dir = program_dir();
    if (selftest_mode()) fix_system_language("en");  // Auto means English in the self-test, on any computer
    if (std::string e = load_languages({exe_dir / "lang", opt_.data / "lang"}); !e.empty()) warn(e);
  }
  // The launcher keeps the program up to date itself. It sets RECOMPLAUNCHER=1 for every program it starts, and
  // RECOMPLAUNCHER_DATA for one with a manifest (its DEVELOPERS.md: never update yourself when RECOMPLAUNCHER=1).
  if (const char *env = SDL_getenv("RECOMPLAUNCHER"); env && std::string(env) == "1") launcher_ = true;
  if (const char *env = SDL_getenv("RECOMPLAUNCHER_DATA"); env && *env) launcher_ = true;
  runlog::line(launcher_ ? "started by RecompLauncher" + (opt_.play ? " for " + *opt_.play : std::string())
                         : std::string("not started by RecompLauncher"));
  if (selftest_mode())
    runlog::line("a self-test start (phase " + std::to_string(opt_.selftest_phase) + ")" +
                 (opt_.selftest_child.empty() ? "" : ", " + opt_.selftest_child));
  if (const std::string why = init_sdl(); !why.empty()) {
    // The self-test's starts share a log: a start that could not begin is said there, and fails the whole run.
    if (opt_.log && opt_.log->start_error.empty()) opt_.log->start_error = why;
    return 1;
  }
  apply_settings(true);
  // Is a newer release out? Asked once, on a thread of its own: starting does not wait, and offline nothing is said.
  if (settings_.check_updates && !launcher_ && !selftest_mode()) update_.start();

  if (selftest_mode()) selftest_begin();
  // The game the command line names, at its title menu; with none named, the game select (app_start.cpp).
  if (!open_named_game() && selftest_mode() && (opt_.selftest_phase <= 1 || opt_.selftest_phase == kArtSelftestPhase))
    return selftest_bad_set_exit();

  while (!quit_) {
    ++ui_frames_;
    ui_->set_time(ui_now());
    if (st_) selftest_tick();
    if (pump_events()) poke();
    if (quit_) break;
    if (collect_art()) poke();
    {
      // A ready card's art, cut while the game select is shown (card_art.h).
      const bool cards = mode_ == Mode::kMenu && ui_->page() == Page::kGameSelect;
      if (cards_.poll(opt_.data, machine_ ? game_ : nullptr, settings_.rom_set, cards) && cards) poke();
    }
    collect_save_job(false);  // a state written in the background: done, or its trouble said
    if (collect_pick() | collect_check() | collect_update()) poke();
    offer_update_if_calm();
    int ran = 0;
    if (machine_) {
      const bool live = mode_ == Mode::kGame;
      const bool frozen = mode_ == Mode::kMenu && ui_->covers_game() && !restart_.on;
      // Behind the menus the board boots to where it takes a coin and waits there for Play (a board left running
      // would keep a core busy for a picture nobody sees); it stops under the pause menu.
      const bool held = mode_ != Mode::kGame && !frozen && !legacy_loop_ && machine_->frame() >= boot_hold_frame();
      audio_.set_game_level(live ? 1.0f : 0.0f);
      if (restart_.on) {
        // Restarting a credit: the board runs as fast as it goes to where it takes a coin, unseen and unheard.
        const uint64_t until = SDL_GetTicksNS() + 14'000'000;
        do {
          run_frame(false);
          ++ran;
        } while (!selftest_mode() && SDL_GetTicksNS() < until && machine_->frame() < restart_.show_at);
        audio_.clear();
        if (machine_->frame() >= restart_.show_at) {
          restart_.on = false;
          input_.release_forced();
          ui_->actions.push_back(Action::kPlay);
        }
      } else if (!frozen && !held && !replay_done_ && !(st_ && st_->hold_machine())) {
        const bool was_fast = fast_;
        fast_ = live && input_.held(Sys::kFastForward);
        if (was_fast && !fast_) {
          last_tick_ns_ = SDL_GetTicksNS();  // back to the board's rate from now, the sound queue refilling
          queued_avg_ = queue_target_;
        }
        if (stepping_ && live && !fast_) {
          // Frame advance: the board stands still but for a frame each press of the key.
          for (; steps_ > 0 && !replay_done_; --steps_, ++ran) run_frame(live);
          steps_ = 0;
          last_tick_ns_ = SDL_GetTicksNS();
        } else {
          // A self-test that wants a picture of the frame just run ends the loop's frames there.
          for (int n = frames_due(); n > 0 && !replay_done_ && !(st_ && st_->stop_loop); --n, ++ran) run_frame(live);
        }
      }
      if (ran) update_picture();
    }
    if (tell_session()) poke();
    const bool draw = wants_draw(ran);
    if (draw) {
      render();
      ++draws_;
      if (shot_wanted_) {
        shot_wanted_ = false;
        if (mode_ == Mode::kGame) take_screenshot();
      }
    }
    collect_screenshots();
    if (st_ && ran) selftest_after_frame(machine_->frame());
    if (draw) present();
    if (draw && !picture_logged_) {
      // The start's last stage: its first screen is up.
      picture_logged_ = true;
      runlog::stage("picture", "first picture shown: " +
                                   (mode_ == Mode::kMessage ? "the message \"" + message_.title + "\""
                                    : mode_ == Mode::kGame  ? std::string("the game")
                                    : machine_              ? std::string("the menus, the game behind them")
                                                            : std::string("the menus")));
    }
    if (handle_actions()) poke();
    if (quit_) break;
    if (!draw && idle_waits()) {
      wait_idle();  // nothing moves: sleep until input comes, or the next thing due
    } else if (legacy_loop_) {
      // The loop as it was, measured under --selftest (no vsync there): held to a 60 Hz display as vsync held it.
      const uint64_t period = 16'666'667, now = SDL_GetTicksNS();
      SDL_DelayNS(period - now % period);
    } else if (!selftest_mode() && ran == 0) {
      // Without vsync the loop would spin: rest a little when there was nothing to run.
      SDL_DelayNS(mode_ == Mode::kGame ? 1'000'000 : 4'000'000);
    }
  }
  shutdown_game();
  if (st_) selftest_finish();
  return 0;
}

}  // namespace rg
