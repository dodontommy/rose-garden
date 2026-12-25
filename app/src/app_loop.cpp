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
  rate = board_rate();
  frame_credit_ += dt * rate;
  int n = static_cast<int>(frame_credit_);
  frame_credit_ -= n;
  if (n > 4) n = 4;
  return n;
}

double App::board_rate() {
  double rate = kFrameRate;
  // The self-test's made-up clock runs faster than the sound plays: its loops keep the board's own rate.
  if (audio_.ok() && clock_ == &system_clock_) {
    const int queued = audio_.queued();
    if (queued > 6 * queue_target_) {
      audio_.clear();  // far behind (after a stall): drop the backlog rather than play it late
      queued_avg_ = 0;
    } else {
      queued_avg_ += (queued - queued_avg_) * 0.05;
    }
    rate *= 1.0 + std::clamp((queue_target_ - queued_avg_) / queue_target_ * 0.01, -0.005, 0.005);
  }
  return rate;
}

bool App::pacing_wanted() const {
  if (!machine_ || mode_ != Mode::kGame || fast_ || slow_ || stepping_ || restart_.on || legacy_loop_) return false;
  // Under --selftest the board runs a frame a loop as fast as it goes, but while the self-test measures the loop on
  // its made-up clock, or as a player's (light-frame).
  return !selftest_mode() || clock_ != &system_clock_ || (st_ && st_->as_player);
}

int App::run_ahead_most() const {
  // Full speed: the board's frames and the run-ahead's (and its quick save and load) in 85% of a board frame's time,
  // by what they took here lately, the rest for the picture. Until enough is measured, everything is offered.
  if (ahead_failed_) return 0;
  if (frames_measured_ < 300 || (st_ && st_->run_ahead_any)) return ibara::RunAhead::kMaxFrames;
  const double budget = 0.85e9 / kFrameRate;
  const double quick = quick_ns_avg_ > 0 ? quick_ns_avg_ : 0.25 * frame_ns_avg_;
  const double ahead = ahead_frame_ns_avg_ > 0 ? ahead_frame_ns_avg_ : 2 * frame_ns_avg_;
  int most = 0;
  for (int n = 1; n <= ibara::RunAhead::kMaxFrames; ++n)
    if (frame_ns_avg_ + quick + n * ahead <= budget) most = n;
  return most;
}

int App::run_ahead_wanted() const {
  // Not for a replay watched (there is no press to answer), nor out of play.
  if (player_ || mode_ != Mode::kGame) return 0;
  return std::min(settings_.run_ahead, run_ahead_most());
}

void App::run_ahead_now() {
  const bool fresh = !machine_->has_quick_state();
  bullets_.before_ahead(*machine_, ahead_now_);
  if (ghost_on()) ghost_view_.watch_ahead(*machine_);  // the ghost goes under what the frames run ahead draw
  const bool ran = ahead_.run(*machine_, ahead_now_);
  if (ghost_on()) ghost_view_.unwatch_ahead(*machine_, ahead_now_);
  bullets_.after_ahead(*machine_);
  if (!ran) {
    // No memory for its copies: run-ahead is off for this run, and the sound held back for it is played.
    ahead_failed_ = true;
    ahead_shown_ = false;
    warn("run-ahead is off: there is no memory for its copy of the board");
    return;
  }
  ahead_shown_ = true;
  const ibara::RunAhead::Times &t = ahead_.last();
  // Not the first save's, which copies the whole board, nor one far past the rest (after a state loaded, which marks
  // the whole board written).
  const double q = static_cast<double>(t.save_ns + t.load_ns);
  if (!fresh && !(quick_ns_avg_ > 0 && q > 8 * quick_ns_avg_))
    quick_ns_avg_ = quick_ns_avg_ == 0 ? q : quick_ns_avg_ + (q - quick_ns_avg_) * 0.01;
  const double a = static_cast<double>(t.frames_ns) / ahead_now_;
  if (!fresh) ahead_frame_ns_avg_ = ahead_frame_ns_avg_ == 0 ? a : ahead_frame_ns_avg_ + (a - ahead_frame_ns_avg_) / 256.0;
  // The sound heard: as far ahead as the picture, each frame's once (the real frames' already heard go unheard:
  // run_frame).
  const uint64_t last = machine_->frame();
  ahead_heard_from_ = ahead_now_;
  for (int i = ahead_now_ - 1; i >= 0 && last + 1 + static_cast<uint64_t>(i) > heard_until_; --i) ahead_heard_from_ = i;
  for (int i = ahead_heard_from_; i < ahead_now_; ++i)
    if (!audio_.push(ahead_.sound(i)) && st_) st_->push_failed = true;
  heard_until_ = std::max(heard_until_, last + static_cast<uint64_t>(ahead_now_));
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
    const auto c = cost_.part(LoopCost::kInput);
    player_->apply(*machine_);  // a replay: the inputs it recorded, not the player's
  } else {
    // The self-tests' presses, by the frame; nothing outside them.
    if (st_) {
      const auto c = cost_.part(LoopCost::kSelftest);
      clip_inputs();
      ach_inputs(), versus_inputs(), games_gadget_inputs(), games_ach_inputs(), session_inputs(), drop_inputs(),
          input_delay_inputs(), rank_screen_inputs(), ghost_screen_inputs();
    }
    {
      const auto c = cost_.part(LoopCost::kInput);
      input_.apply(*machine_, live);
    }
    const auto c = cost_.part(LoopCost::kRecord);
    rec_.note(*machine_);  // what the board is given, frame by frame, for the credit's replay
  }
  {
    // What a board frame takes here (after the boot's first heavy frames), for the run-ahead's offer.
    const auto c = cost_.part(LoopCost::kBoard);
    bullets_.before_frame(*machine_, bullet_marks_on());  // logs the frame's draws for the marks, or nothing
    const uint64_t t0 = SDL_GetTicksNS();
    ghost_watch();  // the draws the ghost goes under, caught as the board makes them (it reads; it changes nothing)
    machine_->run_frame();
    const uint64_t dt = SDL_GetTicksNS() - t0;
    bullets_.after_frame(*machine_);  // reads; changes nothing
    loop_board_ns_ += dt;
    if (machine_->frame() > 120 && !restart_.on) {
      const double d = static_cast<double>(dt);
      frame_ns_avg_ = frames_measured_ == 0 ? d : frame_ns_avg_ + (d - frame_ns_avg_) / 256.0;
      ++frames_measured_;
    }
  }
  {
    const auto c = cost_.part(LoopCost::kRankStory);
    story_.after_frame(*machine_);  // reads; changes nothing
    marks_.after_frame(*machine_);
  }
  ghost_after_frame();  // reads too
  if (st_) ghost_screen_after_frame();
  const bool plain = !player_ && earns(rec_);
  {
    const auto c = cost_.part(LoopCost::kGadgetRead);
    gadgets_.after_frame(*machine_, SDL_GetTicksNS(), plain);  // they read; they change nothing
    if (const std::string e = gadgets_.take_problem(); !e.empty()) warn(e);
  }
  if (st_) {
    const auto c = cost_.part(LoopCost::kSelftest);
    versus_after_frame(), games_gadget_after_frame(), games_ach_after_frame(), drop_after_frame(),
        rank_screen_after_frame();
  }
  {
    const auto c = cost_.part(LoopCost::kAchievements);
    ach_.after_frame(*machine_, plain);  // reads too; reports a plain credit's
    if (practising()) practice_after_frame();  // reads: a life lost, the score
  }
  {
    const auto c = cost_.part(LoopCost::kRecord);
    keep_clip_state();  // reads too: a state now and then, for the clip button
  }
  if (st_) {
    const auto c = cost_.part(LoopCost::kSelftest);
    clip_after_frame();
  }
  const auto sound_cost = cost_.part(LoopCost::kSound);
  sound_.clear();
  machine_->take_sound(sound_);
  // Heard already when a run-ahead played it (run_ahead_now: at most its frames back); a board that went back (a
  // state loaded, a new credit) or on is heard from where it is.
  {
    const uint64_t f = machine_->frame();
    if (f + ibara::RunAhead::kMaxFrames <= heard_until_ || f > heard_until_ + 1) heard_until_ = f - 1;
    frame_heard_ = f > heard_until_;
    heard_until_ = std::max(heard_until_, f);
  }
  if (st_) input_delay_after_frame();
  const bool slow = slow_ && !fast_ && live;
  if (fast_ || (stepping_ && live)) {
    audio_.clear();  // fast-forward and frame advance are silent
  } else if (!frame_heard_) {
    // heard from the run-ahead
  } else if (slow) {
    sound_twice_.resize(sound_.size() * 2);  // kept: no memory taken each frame
    for (size_t i = 0; i < sound_.size(); ++i) sound_twice_[2 * i] = sound_twice_[2 * i + 1] = sound_[i];
    if (!audio_.push(sound_twice_) && st_) st_->push_failed = true;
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
  // With run-ahead, the picture of the last frame it ran ahead.
  const std::vector<uint32_t> &src = ahead_shown_ ? ahead_.screen() : machine_->screen();
  // The enemy bullets' marks (Settings > Display), on a copy: upright_ stays the board's own picture.
  const int ahead = ahead_shown_ ? ahead_.frames() : 0;
  picture_marked_ = bullet_marks_on() &&
                    (bullets_.draw(src, machine_->video_ram(), settings_.enemy_bullets, ahead, marked_board_) ||
                     draw_paused_ahead());
  if (picture_marked_) upright_marked_.resize(upright_.size());  // once: kept after
  // Square by square (16 x 16), so both pictures stay in the processor's cache while one is read down and the other
  // across (read column by column across the whole picture, as before, it took a third of a millisecond).
  constexpr int SW = ibara::Machine::kScreenWidth, T = 16;
  static_assert(kGameWidth % T == 0 && kGameHeight % T == 0);
  // Turns `from_pic` (the board's picture, or a copy of it with marks) upright into `into`; returns the bits changed.
  const auto turn = [&](const std::vector<uint32_t> &from_pic, std::vector<uint32_t> &into, uint32_t &lit) {
    uint32_t changed = 0;
    for (int y0 = 0; y0 < kGameHeight; y0 += T)
      for (int x0 = 0; x0 < kGameWidth; x0 += T)
        for (int x = x0; x < x0 + T; ++x) {
          const uint32_t *from = from_pic.data() + static_cast<size_t>(x) * SW + (SW - 1 - y0);
          uint32_t *to = into.data() + static_cast<size_t>(y0) * kGameWidth + x;
          for (int dy = 0; dy < T; ++dy) {
            const uint32_t p = *(from - dy);
            uint32_t &q = to[static_cast<size_t>(dy) * kGameWidth];
            changed |= q ^ p;
            q = p;
            lit |= p;
          }
        }
    return changed;
  };
  uint32_t lit = 0, unused = 0;
  const uint32_t changed = turn(src, upright_, lit);
  game_drawn_ = game_drawn_ || (lit & 0xffffff) != 0;
  if (picture_marked_) turn(marked_board_, upright_marked_, unused);
  // The ghost over the finished picture (the marked one, with marks), in the copy shown (upright_ stays the board's
  // own: screenshots, states).
  ghost_paint(picture_marked_ ? upright_marked_ : upright_);
  if (ghost_painted_ || picture_marked_) {
    // The marks and the ghost move: their picture is sent each time, and the plain one again after it.
    SDL_UpdateTexture(game_tex_, nullptr, (ghost_painted_ ? ghost_picture_ : upright_marked_).data(), kGameWidth * 4);
    game_tex_current_ = false;
  } else {
    // The texture holds the last picture uploaded: the same picture again (a still screen, a repeated frame) is not
    // sent.
    if (changed || !game_tex_current_) SDL_UpdateTexture(game_tex_, nullptr, upright_.data(), kGameWidth * 4);
    game_tex_current_ = true;
  }
  // Now and then, a still of the bullets for the Enemy bullets row (at most a second apart, kept when it has as many).
  if (picture_marked_ && machine_->frame() >= still_next_frame_) {
    still_next_frame_ = machine_->frame() + 60;
    const std::vector<BulletMark> &shown = bullets_.marks(ahead);
    if (shown.size() >= 4 && (!still_.ok || still_.sample || shown.size() >= still_.bullets ||
                              machine_->frame() > still_.frame + 1800))
      take_still(src, shown, false);
  }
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
  suit_small_screen();  // after the self-test's start, which sets the screen it pictures
  // The game the command line names, at its title menu; with none named, the game select (app_start.cpp).
  if (!open_named_game() && selftest_mode() && (opt_.selftest_phase <= 1 || opt_.selftest_phase == kArtSelftestPhase))
    return selftest_bad_set_exit();

  thread_cpu_known();        // the loop thread's time on the processor made ready (on Windows measured once, beside it)
  count_allocations_here();  // the loop's thread: its heap allocations counted (loop_cost.h)
  while (!quit_) {
    cost_.loop_begin();
    ++ui_frames_;
    // Play at the board's rate (pacing.h): the loop waits for the moment to read the controls and run the frames due
    // for the next refresh, so a press is read as late as it can be before the frame that takes it.
    const bool paced = pacing_wanted();
    if (paced != paced_) {
      paced_ = paced;
      pacer_.reset();
      last_tick_ns_ = SDL_GetTicksNS();  // back to the old pace from now
      frame_credit_ = 0;
    }
    Pacer::Plan plan;
    if (paced) {
      if (clock_ == &system_clock_ && (ui_frames_ % 120 == 1 || system_clock_.period() == 0)) {
        const SDL_DisplayMode *m = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window_));
        system_clock_.set_refresh_rate(m ? m->refresh_rate : 0.0f);
      }
      // Out of sight no refresh is waited for: each board frame when the board's clock says.
      plan = pacer_.plan(*clock_, board_rate(), vsync_on() && !hidden_);
      {
        const auto c = cost_.part(LoopCost::kWait);
        clock_->wait_until(plan.start);
      }
      if (st_) input_delay_tick();
    }
    ui_->set_time(ui_now());
    if (st_) {
      const auto c = cost_.part(LoopCost::kSelftest);
      selftest_tick();
    }
    bool events = false;
    {
      const auto c = cost_.part(LoopCost::kEvents);
      events = pump_events();
    }
    if (events) poke("input");
    resume_watch();  // a suspend and resume: play paused before the loop's frames (app_resume.cpp)
    const uint64_t read_at = clock_->now();
    if (quit_ && clips_hold_quit()) quit_ = false;  // the clips being made saved first (app_clips.cpp)
    if (quit_) break;
    collect_clips();  // a clip made, or its trouble said; the next one begun
    if (collect_art()) poke("the art");
    {
      // A ready card's art, cut while the game select is shown (card_art.h).
      const bool cards = mode_ == Mode::kMenu && ui_->page() == Page::kGameSelect;
      if (cards_.poll(opt_.data, machine_ ? game_ : nullptr, settings_.rom_set, cards) && cards) poke("a card's art");
    }
    collect_ghost_job();                           // a ghost made from a replay in the background
    // A replay's seek lasts while it plays and while its list stays open after it; the bar's held keys and the jump
    // asked for (app_replay_bar.cpp), before the loop's frames.
    if (replay_seek_ && !player_ && !(mode_ == Mode::kMenu && ui_->page() == Page::kReplays)) close_seek();
    replay_bar_tick();
    collect_save_job(false);  // a state written in the background: done, or its trouble said
    if (collect_rank_job()) poke("a rank story");  // a replay's rank story told
    if (collect_pick() | collect_check() | collect_update()) poke("a picker, a check or the update");
    if (practice_tick()) poke("practice");
    if (challenge_tick()) poke("a challenge");
    if (board_tick()) poke("the replay board");  // an answer of the board's, or a ghost made of a shared run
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
        ahead_shown_ = false;
        audio_.clear();
        if (machine_->frame() >= restart_.show_at) {
          restart_.on = false;
          input_.release_forced();
          ui_->actions.push_back(Action::kPlay);
        }
      } else if (seek_.on && std::find(ui_->actions.begin(), ui_->actions.end(), Action::kStopReplay) != ui_->actions.end()) {
        // Back pressed while it runs on: nothing more of it before it stops (and no Play after the stop).
      } else if (seek_.on) {
        // A replay running on to a moment of it: as fast as it goes, unseen and unheard (under the self-test a number
        // of frames a loop, so it repeats).
        const uint64_t until = SDL_GetTicksNS() + 14'000'000;
        int budget = selftest_mode() ? 500 : 1 << 30;
        while (machine_->frame() < seek_.to && budget-- > 0 && (selftest_mode() || SDL_GetTicksNS() < until)) {
          run_frame(false);
          ++ran;
        }
        audio_.clear();
        if (machine_->frame() >= seek_.to || !player_) {
          seek_.on = false;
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
          for (; steps_ > 0 && !replay_done_ && !challenge_held(); --steps_, ++ran) run_frame(live);
          if (ran) ahead_shown_ = false;  // the frames stepped show themselves, not a run-ahead's from before
          steps_ = 0;
          last_tick_ns_ = SDL_GetTicksNS();
        } else if (paced && live && !fast_ && !slow_) {
          // The frames due for the refresh planned, then run-ahead's, whose picture and sound go out instead.
          ahead_now_ = run_ahead_wanted();
          loop_board_ns_ = 0;
          // A challenge decided stops the frames there: its end shows the frame it was decided on.
          for (int n = plan.frames; n > 0 && !replay_done_ && !(st_ && st_->stop_loop) && !challenge_held(); --n, ++ran)
            run_frame(live);
          if (ran && ahead_now_ && machine_ && !challenge_held()) {
            const auto c = cost_.part(LoopCost::kAhead);
            run_ahead_now();
          }
          if (ran && !ahead_now_) ahead_shown_ = false;
        } else {
          // A self-test that wants a picture of the frame just run ends the loop's frames there.
          for (int n = frames_due(); n > 0 && !replay_done_ && !(st_ && st_->stop_loop) && !challenge_held(); --n, ++ran)
            run_frame(live);
          if (ran) ahead_shown_ = false;
        }
      }
      if (ran) {
        const auto c = cost_.part(LoopCost::kUpload);
        update_picture();
      }
      // Run-ahead's copy of the board, given back when it is turned off.
      if (settings_.run_ahead == 0 && machine_ && machine_->has_quick_state()) machine_->drop_quick_state();
    }
    const uint64_t frames_done = clock_->now();
    if (tell_session()) poke("the session note");
    museum_tick();  // the museum's catalogue collected, its sound fed (app_museum.cpp)
    const bool draw = wants_draw(ran);
    if (quiet_wake_ && !draw) ++quiet_loops_;
    if (draw) {
      render();
      ++draws_;
      if (shot_wanted_) {
        shot_wanted_ = false;
        if (mode_ == Mode::kGame) take_screenshot();
      }
    }
    collect_screenshots();
    if (st_ && ran) {
      const auto c = cost_.part(LoopCost::kSelftest);
      selftest_after_frame(machine_->frame());
    }
    if (draw) {
      // The picture handed to the renderer, and presented: once a loop, nothing else queued.
      const uint64_t handed = clock_->now();
      // And the thread's own time meanwhile: the pacer tells a present that waited (asleep) from a slow one (working).
      const bool cpu_known = paced && ran && thread_cpu_known();
      const uint64_t handed_cpu = cpu_known ? thread_cpu_ns() : 0;
      clock_->presenting();
      {
        const auto c = cost_.part(LoopCost::kPresent);
        present();
        if (st_ && paced && ran) input_delay_present();
      }
      clock_->presented();
      if (paced && ran) {
        Pacer::Loop l;
        l.plan = plan;
        l.read = read_at;
        l.frames_done = frames_done;
        l.handed = handed;
        l.presented = clock_->now();
        l.present_cpu = cpu_known ? thread_cpu_ns() - handed_cpu : 0;
        l.present_cpu_known = cpu_known;
        l.first_frame = machine_ ? machine_->frame() + 1 - static_cast<uint64_t>(ran) : 0;
        if (clock_ != &system_clock_) l.shown = static_cast<SimClock *>(clock_)->last_shown();
        pacer_.done(l, loop_board_ns_);
      }
    }
    // The gadgets' own screen, after the game's: drawn there only when what it shows changed (gadget_screen.h).
    {
      const auto c = cost_.part(LoopCost::kGadgetScreen);
      update_gadget_screen();
    }
    if (draw && !picture_logged_) {
      // The start's last stage: its first screen is up.
      picture_logged_ = true;
      runlog::stage("picture", "first picture shown: " +
                                   (mode_ == Mode::kMessage ? "the message \"" + message_.title + "\""
                                    : mode_ == Mode::kGame  ? std::string("the game")
                                    : machine_              ? std::string("the menus, the game behind them")
                                                            : std::string("the menus")));
    }
    if (handle_actions()) poke("an action");
    if (quit_ && clips_hold_quit()) quit_ = false;  // the clips being made saved first (app_clips.cpp)
    if (quit_) break;
    {
      const auto c = cost_.part(LoopCost::kWait);
      if (paced) {
        // The pacer waits, at the top of the loop.
      } else if (!draw && idle_waits() && !(mode_ == Mode::kGame && hidden_)) {
        wait_idle();  // nothing moves: sleep until input comes, or the next thing due
      } else if (legacy_loop_) {
        // The loop as it was, measured under --selftest (no vsync there): held to a 60 Hz display as vsync held it.
        const uint64_t period = 16'666'667, now = SDL_GetTicksNS();
        SDL_DelayNS(period - now % period);
      } else if ((!selftest_mode() || (st_ && st_->as_player)) && ran == 0) {
        // Without vsync the loop would spin: rest a little when there was nothing to run.
        SDL_DelayNS(mode_ == Mode::kGame ? 1'000'000 : 4'000'000);
      }
    }
    cost_.loop_end(draw, ran);
  }
  shutdown_game();
  if (st_) selftest_finish();
  return 0;
}

}  // namespace rg
