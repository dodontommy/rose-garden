// The self-test's start for the time from a press to the picture (pacing.h) and for run-ahead (runner/run_ahead.h): a
// credit of Ibara from a factory-fresh EEPROM, the art at hand, its loop run on a made-up display clock (SimClock), so
// the window stays hidden and the refreshes are known.
//   66. input-delay-game-frames  the game's own frames before it answers: from a state in play (looked at first), the
//                                ship pushed one way from a frame on and not, the first frame whose picture differs;
//                                with run-ahead 1 and 2, the picture shown after the frame that takes the press differs
//                                that many frames sooner.
//       run-ahead-exact          a stretch of the credit with presses that change, from a state saved, without
//                                run-ahead, then with 1 and with 2 (whatever this computer offers) through the program's
//                                own loop: every board frame's work RAM, picture and sound the same, and the rank
//                                writes the rank story's watch saw in it (none in the frames undone); the picture shown
//                                after each frame that of the frame 1 or 2 later wherever the buttons stayed as they
//                                were; one frame's sound heard for each frame, none missing or twice, that frame's
//                                wherever the buttons stayed; and the credit with run-ahead on still a plain one.
//       input-delay-measured     presses of player 1's button D, each as a key the program reads as a player's, at
//                                times that fall all over the refresh: for each the board frame that took it (the first
//                                whose input has it), the loop that ran that frame, and the refresh its picture is
//                                shown at. The loop as it ran before (the frames due when the loop comes round, the
//                                present waiting for the refresh) and as it runs now, at 60 Hz and 144 Hz with
//                                vertical sync, with no display clock (the refreshes learnt from the presents), with
//                                vertical sync off, and with run-ahead as far as this computer offers it: the time from
//                                the press to the refresh that shows it, its mean and 95th percentile against fixed
//                                limits for now, at 60 Hz at least half a refresh less than before, and with run-ahead,
//                                less its frames, less than without. OUT/input-delay.json holds every number.
//       input-delay-no-drop      over each of those: every board frame run once, in order, as many as the board's
//                                rate gives for the time, each loop's picture at a refresh of its own, at most one in
//                                twenty late for the refresh planned.
//       input-delay-learnt       with no display clock, the refreshes learnt from presents that waited: as the
//                                learnt row runs and again with one present in four 2.5 ms slower and one in
//                                thirteen 6 ms slower by work alone (the thread kept busy in it, as a software
//                                renderer or a panel drawn again keeps it): a refresh learnt by the 30th loop, where
//                                the display's are (findings.md, "A press as soon as before"), at most one picture in
//                                twenty after the refresh planned; the slow row within the learnt row's limits, its
//                                frames as input-delay-no-drop holds them, at most one loop in ten of two frames (a
//                                slow present is no late picture: findings.md, "The delay it first won").
//       input-delay-spin         with the display's clock, a swap chain that waits on the processor (a driver that
//                                spins) and one picture a refresh late (the 60th): within the 60 Hz row's limits, at
//                                most one picture in twenty after the refresh planned, not a refresh late for good.
//       run-ahead-setting        Settings > Game: the Run-ahead row set to 2 frames from the pause menu (as far as this
//                                computer offers), shown with its note (the picture), written to settings.toml and
//                                read back.
//       run-ahead-frame-advance  back in play with it on (from run-ahead-exact's state), End stops the board; each of
//                                eight presses after runs one frame and shows that frame's own picture, not the one
//                                run ahead before (the picture).
#include <algorithm>
#include <cmath>
#include <fstream>
#include <map>
#include <memory>

#include "app.h"
#include "crc32.h"
#include "ink_log.h"
#include "selftest_groups.h"
#include "selftest_state.h"
#include "selftest_util.h"

namespace rg {
namespace {

using namespace selftest;
using B = ibara::Button;

// The group `input-delay`'s one start (selftest_groups.h: a phase not taken elsewhere).
constexpr int kInputDelaySelftestPhase = 66;

constexpr const char *kSteps[] = {"input-delay-measured", "input-delay-no-drop", "input-delay-learnt", "input-delay-spin",
                                  "input-delay-game-frames", "run-ahead-exact", "run-ahead-setting",
                                  "run-ahead-frame-advance"};
constexpr uint64_t kCoinAfter = 10;        // the coin, frames after Play
constexpr uint64_t kInPlay = 470;          // frames after the coin: the ship is in play (long-play's presses)
constexpr uint64_t kConfigFrames = 240;    // board frames each loop measured runs
constexpr uint64_t kExactFrames = 240;     // and run-ahead's stretch
constexpr int kReactFrames = 20;           // frames looked at for the game's answer
constexpr int kSteppedFrames = 8;          // frame advance's presses with run-ahead on: enough to leave the
                                           // picture run ahead behind, even where the game slows down
constexpr B kUsed[] = {B::coin1, B::start1, B::p1_b1, B::p1_b2, B::p1_b3, B::p1_b4,
                       B::p1_up, B::p1_down, B::p1_left, B::p1_right};

struct Config {
  const char *name;
  bool before;   // the loop as it ran before
  double hz;
  bool clock;    // the display's clock known (else learnt from the presents)
  bool vsync;
  int ahead;
  double mean_ms, p95_ms;  // the limits now (none for before)
  bool busy = false;       // some presents slow by work of their own (input-delay-learnt's)
  bool spin = false;       // the swap chain's waits spent on the processor (input-delay-spin's)
};
constexpr Config kConfigs[] = {
    {"before, 60 Hz, vertical sync", true, 60, false, true, 0, 0, 0},
    {"before, 144 Hz, vertical sync", true, 144, false, true, 0, 0, 0},
    {"before, 60 Hz, no vertical sync", true, 60, false, false, 0, 0, 0},
    // The limits, by refreshes at 60 Hz (16.7 ms), hold on any computer that keeps full speed (a loop's work at most a
    // refresh: half a refresh's wait for the next board frame, the work, the picture shown): with the display's clock
    // 1.75 and 2.25 (before: 2.5 and 3); 2.25 and 2.75 with the refreshes learnt; 1.25 and 1.75 without vertical sync.
    // Run-ahead (as far as this computer offers it, up to 2) starts its loop sooner for its frames: 2 and 3, and its
    // picture is that many frames on (see the step).
    {"now, 60 Hz, vertical sync", false, 60, true, true, 0, 29.2, 37.5},
    {"now, 144 Hz, vertical sync", false, 144, true, true, 0, 29.2, 37.5},
    {"now, 60 Hz, vertical sync, refreshes learnt", false, 60, false, true, 0, 37.5, 45.9},
    {"now, 60 Hz, no vertical sync", false, 60, true, false, 0, 20.9, 29.2},
    {"now, 60 Hz, vertical sync, run-ahead", false, 60, true, true, 2, 33.3, 50.0},
    // input-delay-learnt's: the refreshes learnt while one present in four takes 2.5 ms more and one in thirteen 6 ms
    // more by work alone (a software renderer drawing what was queued, a panel drawn again): the learnt row's limits.
    {"now, 60 Hz, vertical sync, refreshes learnt, slow presents", false, 60, false, true, 0, 37.5, 45.9, true},
    // input-delay-spin's: the display's clock known, the swap chain's waits spent on the processor (a driver that
    // spins), one picture shown a refresh late: the 60 Hz row's limits.
    {"now, 60 Hz, vertical sync, a present that spins in its wait", false, 60, true, true, 0, 29.2, 37.5, false, true},
};
constexpr int kConfigCount = static_cast<int>(std::size(kConfigs));

struct Press {
  uint64_t at = 0;     // when it was pressed (the made-up clock)
  uint64_t frame = 0;  // the board frame that took it (0: none yet)
};

struct Result {
  int presses = 0, taken = 0;
  double mean = 0, p95 = 0, most = 0, least = 0;  // milliseconds from the press to the refresh that shows it
  double read = 0, board = 0, drawn = 0, present = 0, shown = 0;  // the mean of each part
  double lead = 0;                                                // the lead learnt at the end
  int loops = 0, frames = 0, expected = 0, misses = 0, two_frame_loops = 0;
  double work50 = 0, work90 = 0, work_most = 0;  // a loop's work, read to handed: median, 90th percentile, most
  bool in_order = true, own_refresh = true;
  int ahead = 0;  // the frames run ahead (as this computer offers)
  // With the refreshes learnt: the loop that first planned for one (-1: none did), where the refresh learnt last falls
  // after one of the display's (ms), a present's usual time, and the pictures shown after the refresh planned.
  int learnt_loop = -1;
  double learnt_after = 0, present50 = 0;
  int learnt_late = 0;
  uint64_t waits = 0;  // the presents that waited for a picture before (the made-up swap chain's)
  uint64_t slow_work = 0, taken_spun = 0;  // the pacer's counts (Pacer::slow_work, Pacer::taken_spun)
};

struct Delay {
  bool driving = false;
  uint64_t play_from = 0;
  // A loop measured.
  int config = -1;
  std::unique_ptr<SimClock> clock;
  uint64_t config_from = 0;
  bool holding = false, awaiting = false;
  uint64_t next_press = 0, release_frame = 0, press_count = 0;
  std::vector<Press> presses;
  uint64_t busy_presents = 0;  // the presents of a row with slow ones
  Result results[kConfigCount];
  bool plain_with_ahead = true;  // the credit stayed plain through run-ahead's loops
  int ahead_used = 0;            // the most frames run ahead in a loop measured
  // The game's own frames: the first frame whose picture differs, without and with run-ahead 1 and 2.
  int react[3] = {-1, -1, -1};
  bool react_done = false;
  std::string react_note;
  // run-ahead-exact: the three runs of the stretch.
  int exact_run = -1;
  uint64_t exact_from = 0;
  std::vector<uint8_t> exact_state;
  struct Frame {
    uint32_t ram = 0, picture = 0, sound = 0, screen = 0;
    uint64_t writes = 0;  // the rank writes the rank story (its watch) saw in the frame
    bool seen = false;
  };
  std::map<uint64_t, Frame> frames[3];
  uint64_t story_last = 0;  // the rank story's writes after the frame before
  std::map<uint64_t, uint32_t> shown[3];               // after real frame f: the picture run ahead shown
  int not_ahead[3] = {0, 0, 0};                        // loops that showed their own frame (none run ahead)
  std::map<uint64_t, std::pair<uint32_t, int>> heard[3];  // the sound heard for frame f, and how many times
  int loop_frames = 0;                                 // real frames since the last loop's look
  uint64_t loop_last = 0;
  // run-ahead-setting
  bool setting_shot = false;
  std::string setting_note;
  // run-ahead-frame-advance
  int step_wanted = 0, steps = 0, steps_one = 0, steps_own = 0, steps_telling = 0;
  bool step_ahead_before = false, step_live = false;
  uint64_t step_from = 0;
  std::vector<uint32_t> step_old;
};
Delay g;

uint32_t crc_of(const std::vector<uint32_t> &v) {
  return ibara::crc32(0, reinterpret_cast<const uint8_t *>(v.data()), v.size() * sizeof(uint32_t));
}
uint32_t crc_of(const std::vector<int16_t> &v) {
  return ibara::crc32(0, reinterpret_cast<const uint8_t *>(v.data()), v.size() * sizeof(int16_t));
}

// run-ahead-exact's presses, by the frame from the stretch's start: the ship moved and fired in runs of a few frames,
// some of a frame or two, so run-ahead's guess is wrong now and then.
bool exact_held(B b, uint64_t k) {
  static constexpr uint32_t kRuns[] = {9, 2, 14, 1, 6, 21, 3, 1, 11, 5, 2, 17, 8, 1, 1, 12, 4, 19, 2, 7};
  uint64_t at = 0;
  int i = 0;
  for (;; i = (i + 1) % 20) {
    if (k < at + kRuns[i]) break;
    at += kRuns[i];
  }
  const int which = static_cast<int>((at * 7 + static_cast<uint64_t>(i)) % 6);
  switch (b) {
    case B::p1_left: return which == 0 || which == 3;
    case B::p1_right: return which == 1;
    case B::p1_up: return which == 2 || which == 3;
    case B::p1_down: return which == 4;
    case B::p1_b1: return which != 5 && i % 3 != 2;
    default: return false;
  }
}

// A name in quotes for OUT/input-delay.json (the configs' names hold nothing to escape).
std::string quoted(const char *s) { return std::string("\"") + s + "\""; }

Settings on_disk(const std::filesystem::path &data) {
  std::string warning;
  return load_settings(data, warning);
}

double ms(uint64_t ns) { return static_cast<double>(ns) / 1e6; }
// From `a` to `b`, which may come first.
double ms(uint64_t a, uint64_t b) { return static_cast<double>(static_cast<int64_t>(b - a)) / 1e6; }

std::string fixed(double v, int places = 1) {
  char b[32];
  std::snprintf(b, sizeof b, "%.*f", places, v);
  return b;
}

// The group's one start: a credit of Ibara on a data folder of its own, `first`'s art copied in.
void input_delay_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first) {
  const size_t before = log.steps.size();
  g = Delay{};
  std::error_code ec;
  const std::filesystem::path d = options.data / "selftest-input-delay";
  std::filesystem::remove_all(d, ec);
  std::filesystem::create_directories(game_dir(d, "ibara") / "cache", ec);
  for (const auto &f : std::filesystem::directory_iterator(game_dir(first, "ibara") / "cache", ec))
    std::filesystem::copy_file(f.path(), game_dir(d, "ibara") / "cache" / f.path().filename(), ec);
  Settings s;
  s.first_run_done = true;
  save_settings(d, s);
  Options o = options;
  o.selftest_phase = kInputDelaySelftestPhase;
  o.log = &log;
  o.data = d;
  {
    App app(std::move(o));
    app.run();
  }
  g.clock.reset();
  for (const char *name : kSteps) {
    bool seen = false;
    for (size_t i = before; i < log.steps.size(); ++i) seen = seen || log.steps[i].name == name;
    if (!seen) log.steps.push_back({name, false, "", "its start ended before this step"});
  }
}

}  // namespace

void App::input_delay_inputs() {
  if (opt_.selftest_phase != kInputDelaySelftestPhase || !machine_ || !g.driving || player_) return;
  if (g.play_from == 0) g.play_from = machine_->frame();
  const uint64_t f = machine_->frame() + 1, coin = g.play_from + kCoinAfter;
  for (const B b : kUsed) {
    bool down = false;
    if (g.exact_run >= 0)
      down = exact_held(b, f - g.exact_from);
    else if (f >= coin && f - coin < kInPlay)
      down = long_play_held(b, f - coin);
    input_.press(b, down);
  }
}

void App::input_delay_after_frame() {
  if (opt_.selftest_phase != kInputDelaySelftestPhase || !machine_ || !g.driving) return;
  const uint64_t f = machine_->frame();
  // The press measured: the first frame whose input has it took it.
  if (g.config >= 0 && g.awaiting && machine_->button(B::p1_b4)) {
    g.awaiting = false;
    g.presses.back().frame = f;
    g.release_frame = f + 2;
  }
  if (g.exact_run >= 0) {
    Delay::Frame &r = g.frames[g.exact_run][f];
    r.ram = machine_->ram_crc();
    r.picture = machine_->picture_crc();
    r.sound = crc_of(sound_);
    r.screen = crc_of(machine_->screen());
    r.writes = story_.writes() - g.story_last;  // the run-ahead after the frame before is in it, if the watch saw it
    g.story_last = story_.writes();
    r.seen = true;
    // Heard now, unless a run-ahead played it already (App::run_frame).
    if (frame_heard_) {
      auto &h = g.heard[g.exact_run][f];
      h.first = r.sound;
      ++h.second;
    }
    ++g.loop_frames;
    g.loop_last = f;
  }
}

void App::input_delay_tick() {
  if (opt_.selftest_phase != kInputDelaySelftestPhase || !machine_ || !g.driving) return;
  // run-ahead-exact: what the loop before showed and played after its frames.
  if (g.exact_run >= 0 && g.loop_frames > 0) {
    const int n = ahead_now_;
    if (n > 0 && ahead_shown_) {
      g.shown[g.exact_run][g.loop_last] = crc_of(ahead_.screen());
      for (int i = ahead_heard_from_; i < n; ++i) {
        auto &h = g.heard[g.exact_run][g.loop_last + 1 + static_cast<uint64_t>(i)];
        h.first = crc_of(ahead_.sound(i));
        ++h.second;
      }
    } else if (g.exact_run > 0) {
      ++g.not_ahead[g.exact_run];  // the loop as it turned on, before the paced loop's first
    }
    g.loop_frames = 0;
  }
  // input-delay-measured: player 1's button D pressed, as the key a player presses, at its time; let go two frames
  // after a frame took it.
  if (g.config < 0 || !g.clock) return;
  g.ahead_used = std::max(g.ahead_used, ahead_now_);
  const Binding &bind = settings_.controls.bind[static_cast<size_t>(bind_index(0, Act::kD))];
  const SDL_Scancode sc = bind.keys.empty() ? SDL_SCANCODE_UNKNOWN : SDL_GetScancodeFromName(bind.keys[0].c_str());
  if (sc == SDL_SCANCODE_UNKNOWN) return;
  const uint64_t now = g.clock->now();
  if (!g.holding && now >= g.next_press) {
    push_key(window_, sc, true);
    g.holding = g.awaiting = true;
    g.presses.push_back({g.next_press, 0});
  } else if (g.holding && !g.awaiting && machine_->frame() >= g.release_frame) {
    push_key(window_, sc, false);
    g.holding = false;
    // The next a little over three board frames on, its place in the refresh moved on by the golden ratio's part.
    ++g.press_count;
    const double board = 1e9 / kFrameRate;
    const double part = std::fmod(static_cast<double>(g.press_count) * 0.6180339887, 1.0);
    g.next_press = now + static_cast<uint64_t>(board * (2.0 + part));
  }
}

void App::input_delay_present() {
  // input-delay-learnt's slow presents: the thread kept at work inside the present (on the made-up clock, time passes
  // as it works), as a software renderer drawing what was queued, or a panel drawn again, keeps it.
  if (opt_.selftest_phase != kInputDelaySelftestPhase || g.config < 0 || !kConfigs[g.config].busy) return;
  const uint64_t k = ++g.busy_presents;
  const uint64_t ns = k % 13 == 6 ? 6'000'000 : k % 4 == 1 ? 2'500'000 : 0;
  for (const uint64_t t0 = thread_cpu_ns(); ns && thread_cpu_ns() - t0 < ns;) {
  }
}

void App::add_input_delay_steps() {
  auto &S_ = st_->script;
  auto step = [this](const std::string &name, bool ok, const std::string &shot, const std::string &note) {
    st_->log->steps.push_back({name, ok, shot, note});
  };
  auto wait = [this](uint64_t n) { return [this, n] { return st_->stage_frames >= n; }; };
  auto key = [this](SDL_Scancode sc) {
    return [this, sc] {
      push_key(window_, sc, true);
      push_key(window_, sc, false);
      return true;
    };
  };
  auto select_entry = [&](int want) {
    S_.push_back([this, want] {
      const int at = ui_->selection(ui_->page());
      if (at == want || st_->stage_frames > 120) return true;
      if (st_->stage_frames % 3 == 0) {
        push_key(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, true);
        push_key(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, false);
      }
      return false;
    });
    S_.push_back(wait(3));
  };
  auto release_all = [this] {
    for (const B b : kUsed) input_.press(b, false);
  };

  S_.push_back([this] {
    const bool done = art_.ok() || (art_job_.done() && !art_job_.running()) ||
                      SDL_GetTicksNS() - st_->started_ns > 150000000000ull;
    if (done) st_->waiting_for_art = false;
    return done;
  });
  S_.push_back(wait(30));
  S_.push_back([this] { return machine_ && machine_->frame() >= boot_hold_frame(); });
  select_entry(0);  // Play
  S_.push_back(key(SDL_SCANCODE_RETURN));
  S_.push_back([this] {
    if (mode_ != Mode::kGame) return false;
    g.driving = true;
    g.play_from = 0;
    return true;
  });
  // Into play.
  S_.push_back([this] { return g.play_from && machine_->frame() >= g.play_from + kCoinAfter + kInPlay; });

  // --- input-delay-game-frames: the game's own frames, from a state in play, before the loops measured ---
  S_.push_back([this, step] {
    const std::vector<uint8_t> state = machine_->save_state();
    // Every button let go, or the ship pushed one way, from the frame after the state on; with run-ahead `n`, the
    // picture shown after each frame.
    B way = B::p1_left;
    auto run = [&](bool push, int n, int frames) {
      std::vector<uint32_t> out;
      machine_->load_state(state);
      for (int k = 0; k < frames; ++k) {
        for (int b = 0; b < static_cast<int>(B::count); ++b) machine_->set_button(static_cast<B>(b), false);
        machine_->set_button(way, push);
        machine_->run_frame();
        if (n > 0 && ahead_.run(*machine_, n))
          out.push_back(crc_of(ahead_.screen()));
        else
          out.push_back(crc_of(machine_->screen()));
      }
      return out;
    };
    const std::vector<uint32_t> still = run(false, 0, kReactFrames + 2);
    // The first way the ship can go (it may stand at an edge).
    const char *way_name = "";
    for (const auto &[b, name] : {std::pair{B::p1_left, "left"}, std::pair{B::p1_right, "right"},
                                  std::pair{B::p1_up, "up"}, std::pair{B::p1_down, "down"}}) {
      way = b;
      way_name = name;
      g.react[0] = g.react[1] = g.react[2] = -1;
      for (int n = 0; n <= 2; ++n) {
        const std::vector<uint32_t> moved = run(true, n, kReactFrames);
        for (int k = 0; k < kReactFrames && g.react[n] < 0; ++k)
          if (moved[static_cast<size_t>(k)] != still[static_cast<size_t>(k + n)]) g.react[n] = k;
      }
      if (g.react[0] >= 0) break;
    }
    // The board back as it was, to the bit: the credit goes on as if this had not been looked at.
    machine_->load_state(state);
    machine_->drop_quick_state();
    const int own = g.react[0];
    const bool ok = own >= 0 && g.react[1] == std::max(0, own - 1) && g.react[2] == std::max(0, own - 2);
    step("input-delay-game-frames", ok, "",
         std::string("the ship pushed ") + way_name + ": the picture first differs " + std::to_string(own) +
             " frames after the frame that takes the press (that frame's own picture is 0); shown with run-ahead 1 " +
             std::to_string(g.react[1]) + ", with 2 " + std::to_string(g.react[2]) + " (wanted " +
             std::to_string(std::max(0, own - 1)) + " and " + std::to_string(std::max(0, own - 2)) + ")");
    return true;
  });

  // --- run-ahead-exact: the stretch three times, through the program's own loop ---
  for (int run = 0; run < 3; ++run) {
    S_.push_back([this, run] {
      if (run == 0) {
        g.exact_state = machine_->save_state();
        g.exact_from = machine_->frame();
      } else {
        machine_->load_state(g.exact_state);
        upright_.assign(upright_.size(), 0);
        game_tex_current_ = false;
      }
      g.clock = std::make_unique<SimClock>(16'666'667, true, true);
      clock_ = g.clock.get();
      clock_vsync_ = true;
      pacer_ = Pacer{};
      settings_.run_ahead = run;
      st_->run_ahead_any = true;  // 1 and 2 whatever this computer offers
      g.exact_run = run;
      g.loop_frames = 0;
      g.story_last = story_.writes();
      return true;
    });
    // The first run two frames further, for the frames the others show ahead.
    S_.push_back([this, run] {
      return mode_ != Mode::kGame || machine_->frame() >= g.exact_from + kExactFrames + (run == 0 ? 2 : 0);
    });
    S_.push_back([this, run] {
      input_delay_tick();  // the last loop's picture and sound
      // The credit plain with run-ahead on: nothing about it made it Casual.
      if (run > 0) g.plain_with_ahead = g.plain_with_ahead && rec_.credit && earns(rec_);
      g.exact_run = -1;
      st_->run_ahead_any = false;
      clock_ = &system_clock_;
      settings_.run_ahead = 0;
      pacer_ = Pacer{};
      return true;
    });
  }
  S_.push_back([this, step] {
    std::string note;
    bool ok = g.plain_with_ahead;
    if (!g.plain_with_ahead) note += "the credit with run-ahead on was NOT kept plain; ";
    for (int n = 1; n <= 2; ++n) {
      int same = 0, differ = 0, shown_checked = 0, shown_wrong = 0, heard_checked = 0, heard_wrong = 0;
      int missing = 0, twice = 0;
      uint64_t writes = 0, writes_ahead = 0;  // the rank writes the story saw over the stretch, without and with
      std::string first, first_shown;
      for (uint64_t f = g.exact_from + 1; f <= g.exact_from + kExactFrames; ++f) {
        const auto a = g.frames[0].find(f), b = g.frames[n].find(f);
        if (a == g.frames[0].end() || b == g.frames[n].end()) {
          ++differ;
          if (first.empty()) first = "frame " + std::to_string(f) + " NOT run";
          continue;
        }
        const Delay::Frame &x = a->second, &y = b->second;
        writes += x.writes;
        writes_ahead += y.writes;
        if (x.ram == y.ram && x.picture == y.picture && x.sound == y.sound && x.screen == y.screen &&
            x.writes == y.writes) {
          ++same;
        } else {
          ++differ;
          if (first.empty()) first = "frame " + std::to_string(f) + " DIFFERS";
        }
        // The buttons through the frames run ahead as at f: the picture shown is frame f + n's.
        auto held_as = [&](uint64_t from, uint64_t to) {
          for (uint64_t k = from + 1; k <= to; ++k)
            for (const B bb : kUsed)
              if (exact_held(bb, k - g.exact_from) != exact_held(bb, from - g.exact_from)) return false;
          return true;
        };
        if (const auto s = g.shown[n].find(f); s != g.shown[n].end() && held_as(f, f + n)) {
          ++shown_checked;
          const auto want = g.frames[0].find(f + static_cast<uint64_t>(n));
          if (want == g.frames[0].end() || want->second.screen != s->second) {
            ++shown_wrong;
            if (first_shown.empty()) first_shown = " (after frame +" + std::to_string(f - g.exact_from) + " NOT)";
          }
        }
      }
      // One frame's sound heard for each frame, from the first on (run-ahead turned on there), every one once.
      for (uint64_t f = g.exact_from + 1; f <= g.exact_from + kExactFrames; ++f) {
        const auto h = g.heard[n].find(f);
        if (h == g.heard[n].end()) {
          ++missing;
          continue;
        }
        if (h->second.second != 1) ++twice;
        // Heard from the run-ahead after frame f - n .. f - 1 (the loop's last real frame): right where the buttons
        // stayed from the frame it was guessed from (at most n back) to f.
        if (f < g.exact_from + 1 + static_cast<uint64_t>(n)) continue;
        bool steady = true;
        for (uint64_t k = f - static_cast<uint64_t>(n); k < f && steady; ++k)
          for (const B bb : kUsed)
            if (exact_held(bb, k + 1 - g.exact_from) != exact_held(bb, f - static_cast<uint64_t>(n) - g.exact_from))
              steady = false;
        if (!steady) continue;
        ++heard_checked;
        const auto want = g.frames[0].find(f);
        if (want == g.frames[0].end() || want->second.sound != h->second.first) ++heard_wrong;
      }
      const bool fine = differ == 0 && same == static_cast<int>(kExactFrames) && shown_wrong == 0 && writes > 0 &&
                        g.not_ahead[n] <= 2 &&
                        shown_checked * 3 >= static_cast<int>(kExactFrames) && heard_wrong == 0 && missing == 0 &&
                        twice == 0 && heard_checked * 3 >= static_cast<int>(kExactFrames);
      ok = ok && fine;
      note += "run-ahead " + std::to_string(n) + ": " + std::to_string(same) + "/" + std::to_string(kExactFrames) +
              " frames the same as without (work RAM, picture, sound, the rank writes the rank story saw: " +
              std::to_string(writes_ahead) + " against " + std::to_string(writes) + ")" +
              (first.empty() ? "" : " (" + first + ")") +
              "; the picture shown that of frame f+" + std::to_string(n) + " at " +
              std::to_string(shown_checked - shown_wrong) + "/" + std::to_string(shown_checked) + first_shown +
              " frames the buttons held (" + std::to_string(g.not_ahead[n]) + " loops ran none ahead); one frame's sound heard for each frame (" + std::to_string(missing) +
              " missing, " + std::to_string(twice) + " twice), that frame's at " +
              std::to_string(heard_checked - heard_wrong) + "/" + std::to_string(heard_checked) + "; ";
    }
    step("run-ahead-exact", ok, "", note + "a board frame " + fixed(frame_ns_avg_ / 1e6, 2) +
                                        " ms here lately, one run ahead " + fixed(ahead_frame_ns_avg_ / 1e6, 2) +
                                        " ms, a quick save and load " + fixed(quick_ns_avg_ / 1e6, 2) +
                                        " ms: up to " + std::to_string(run_ahead_most()) + " frames offered");
    return true;
  });

  // --- input-delay-measured and input-delay-no-drop: each loop on its made-up clock ---
  for (int c = 0; c < kConfigCount; ++c) {
    S_.push_back([this, c, release_all] {
      const Config &cfg = kConfigs[c];
      release_all();
      // With the refreshes learnt, the swap chain starts full (a picture waiting for the next refresh): the first
      // waits the pacer learns from come from the start, not by chance from how long the loop that made this clock and
      // the first one took (a computer whose presents took 7 ms learnt none for 141 loops: findings.md, "The delay it
      // first won").
      const bool full = !cfg.before && !cfg.clock && cfg.vsync;
      g.clock = std::make_unique<SimClock>(static_cast<uint64_t>(std::llround(1e9 / cfg.hz)), cfg.clock, cfg.vsync,
                                           full, cfg.spin);
      // A present that spins: the 60th picture (a second in) late, as when the graphics card is late with it once.
      // Every one after it waits behind the one before unless the pacer tells the wait.
      if (cfg.spin) g.clock->hold(60);
      clock_ = g.clock.get();
      clock_vsync_ = cfg.vsync;
      pacer_ = Pacer{};
      pacer_.old_style = cfg.before;
      pacer_.keep = true;
      settings_.run_ahead = cfg.ahead;  // as far as this computer offers (run_ahead_most)
      g.ahead_used = 0;
      g.config = c;
      g.config_from = machine_->frame();
      g.presses.clear();
      g.busy_presents = 0;
      g.holding = g.awaiting = false;
      // (Starting full, the pictures drain a refresh behind for the first few loops: the presses after them.)
      g.next_press = g.clock->now() + (full ? 100'000'000 : 50'000'000);
      return true;
    });
    S_.push_back([this] { return mode_ != Mode::kGame || machine_->frame() >= g.config_from + kConfigFrames; });
    S_.push_back([this, c] {
      const Config &cfg = kConfigs[c];
      Result &r = g.results[c];
      if (g.holding) {
        const Binding &bind = settings_.controls.bind[static_cast<size_t>(bind_index(0, Act::kD))];
        if (!bind.keys.empty()) push_key(window_, SDL_GetScancodeFromName(bind.keys[0].c_str()), false);
        g.holding = false;
      }
      // Each press: the loop that ran the frame that took it, and the refresh it is shown at.
      std::vector<double> delays;
      double read = 0, board = 0, drawn = 0, present = 0, shown = 0;
      for (const Press &p : g.presses) {
        ++r.presses;
        if (!p.frame) continue;
        for (const Pacer::Loop &l : pacer_.kept) {
          if (p.frame < l.first_frame || p.frame >= l.first_frame + static_cast<uint64_t>(l.plan.frames)) continue;
          if (l.shown < p.at || l.read < p.at) break;
          ++r.taken;
          delays.push_back(ms(l.shown - p.at));
          read += ms(p.at, l.read);
          board += ms(l.read, l.frames_done);
          drawn += ms(l.frames_done, l.handed);
          present += ms(l.handed, l.presented);
          shown += ms(l.presented, l.shown);
          break;
        }
      }
      if (!delays.empty()) {
        std::sort(delays.begin(), delays.end());
        double sum = 0;
        for (const double v : delays) sum += v;
        const double n = static_cast<double>(delays.size());
        r.mean = sum / n;
        r.p95 = delays[std::min(delays.size() - 1, static_cast<size_t>(n * 0.95))];
        r.most = delays.back();
        r.least = delays.front();
        r.read = read / n, r.board = board / n, r.drawn = drawn / n, r.present = present / n, r.shown = shown / n;
      }
      r.lead = ms(pacer_.lead(1));
      // Every board frame once, in order; each loop's picture at a refresh of its own; as many frames as the rate
      // gives for the time.
      std::vector<double> work;
      for (const Pacer::Loop &l : pacer_.kept) work.push_back(ms(l.read, l.handed));
      if (!work.empty()) {
        std::sort(work.begin(), work.end());
        r.work50 = work[work.size() / 2];
        r.work90 = work[work.size() * 9 / 10];
        r.work_most = work.back();
      }
      const Pacer::Loop *prev = nullptr;
      for (const Pacer::Loop &l : pacer_.kept) {
        ++r.loops;
        r.frames += l.plan.frames;
        r.two_frame_loops += l.plan.frames > 1;
        if (prev) {
          if (l.first_frame != prev->first_frame + static_cast<uint64_t>(prev->plan.frames)) r.in_order = false;
          if (cfg.vsync && l.shown <= prev->shown) r.own_refresh = false;
        }
        if (!cfg.before && cfg.clock && cfg.vsync && l.plan.target && l.shown > l.plan.target) ++r.misses;
        prev = &l;
      }
      if (pacer_.kept.size() >= 2) {
        const Pacer::Loop &a = pacer_.kept.front(), &b = pacer_.kept.back();
        r.expected = static_cast<int>(std::llround(static_cast<double>(b.read - a.read) / 1e9 * kFrameRate)) +
                     a.plan.frames;
      }
      r.ahead = g.ahead_used;
      r.waits = g.clock->waits();
      r.slow_work = pacer_.slow_work;
      r.taken_spun = pacer_.taken_spun;
      if (!cfg.before && !cfg.clock && cfg.vsync) {
        // The refreshes learnt: from which loop, where (the made-up display refreshes every period from 0; the pacer
        // learns a refresh where a present that waited for it returned, less the present's own work), and the
        // pictures shown after the refresh planned.
        // (A refresh learnt is a moment the clock read, within a microsecond of the display's: a picture late for it
        // is a refresh late.)
        const uint64_t period = g.clock->period();
        std::vector<uint64_t> presents;
        int i = 0;
        for (const Pacer::Loop &l : pacer_.kept) {
          if (l.plan.target && r.learnt_loop < 0) r.learnt_loop = i;
          if (l.plan.target && l.shown > l.plan.target + period / 2) ++r.learnt_late;
          presents.push_back(l.presented - l.handed);
          ++i;
        }
        if (!presents.empty()) {
          std::nth_element(presents.begin(), presents.begin() + static_cast<std::ptrdiff_t>(presents.size() / 2),
                           presents.end());
          r.present50 = ms(presents[presents.size() / 2]);
        }
        const uint64_t at = pacer_.learnt() % period;
        // Just before a refresh counts as at it (a negative distance).
        r.learnt_after = at > period - period / 8 ? -ms(period - at) : ms(at);
      }
      g.config = -1;
      clock_ = &system_clock_;
      settings_.run_ahead = 0;
      pacer_ = Pacer{};
      return true;
    });
  }
  S_.push_back([this, step] {
    // The numbers, for docs/notes/findings.md.
    std::string json = "{\"configs\": [\n";
    std::string note, drop_note, learnt_note, spin_note;
    bool ok = true, drop_ok = true, learnt_ok = true, spin_ok = true;
    const Result *before60 = nullptr, *now60 = nullptr;
    for (int c = 0; c < kConfigCount; ++c) {
      const Config &cfg = kConfigs[c];
      const Result &r = g.results[c];
      const double refresh = 1000.0 / cfg.hz;
      if (cfg.before && cfg.hz == 60 && cfg.vsync) before60 = &r;
      bool fine = r.taken >= r.presses * 9 / 10 && r.taken >= 20;
      if (!cfg.before) fine = fine && r.mean <= cfg.mean_ms && r.p95 <= cfg.p95_ms;
      // Sooner than before by half a refresh at least (here more: on a computer whose loop takes nearly a refresh,
      // what is saved comes down to the refresh the picture waited behind the one before).
      if (!cfg.before && cfg.hz == 60 && cfg.vsync && cfg.clock && !cfg.ahead && before60)
        fine = fine && r.mean <= before60->mean - refresh / 2;
      if (!cfg.before && cfg.hz == 60 && cfg.vsync && cfg.clock && !cfg.ahead) now60 = &r;
      // Run-ahead: its picture is `ahead` board frames on, so the game's answer is that much sooner; with the loop's
      // longer work, still sooner than without.
      std::string sooner;
      if (cfg.ahead && r.ahead == 0) sooner = ", NOT OFFERED on this computer (none run ahead)";
      if (cfg.ahead && r.ahead > 0 && now60) {
        const double answer = r.mean - r.ahead * 1000.0 / kFrameRate;
        fine = fine && answer < now60->mean;
        sooner = ", " + std::to_string(r.ahead) + " frames (as this computer offers), the game's answer " +
                 fixed(answer) + " ms against " + fixed(now60->mean) + " without";
      }
      const std::string said =
          std::string(cfg.name) + ": " + std::to_string(r.taken) + "/" + std::to_string(r.presses) +
          " presses, to the picture " + fixed(r.mean) + " ms mean (" + fixed(r.mean / refresh, 2) +
          " refreshes), p95 " + fixed(r.p95) + ", " + fixed(r.least) + " to " + fixed(r.most) + " ms" +
          (cfg.before ? "" : " (limits " + fixed(cfg.mean_ms) + ", " + fixed(cfg.p95_ms) + ")") + sooner +
          (fine ? "" : " TOO LONG") + "; read " + fixed(r.read) + ", board " + fixed(r.board) + ", drawn " +
          fixed(r.drawn) + ", presented " + fixed(r.present) + ", shown " + fixed(r.shown) + " ms after" +
          (cfg.before ? "" : "; lead " + fixed(r.lead)) + ". ";
      const bool counted = std::abs(r.frames - r.expected) <= 2;
      // Late pictures (a refresh shown twice) a few in a hundred at most: a computer in use stalls the loop now and
      // then; a fault in the plan makes them many.
      const bool drops = r.in_order && r.own_refresh && counted && r.loops > 0 && r.misses * 20 <= r.loops;
      const std::string drop_said =
          std::string(cfg.name) + ": " + std::to_string(r.frames) + " frames in " + std::to_string(r.loops) +
          " loops (" + std::to_string(r.expected) + " by the rate), " + std::to_string(r.two_frame_loops) + " of two" +
          (r.in_order ? "" : ", NOT in order") + (r.own_refresh ? "" : ", two on ONE refresh") +
          (cfg.before || !cfg.clock ? "" : ", " + std::to_string(r.misses) + " late") + "; a loop's work " +
          fixed(r.work50) + " ms, 90% " + fixed(r.work90) + ", most " + fixed(r.work_most) + (drops ? "" : " WRONG") +
          ". ";
      if (cfg.busy) {
        // input-delay-learnt's row: told and held there. A present slow by its own work taken for a picture shown a
        // refresh late puts the next loop a refresh further on, with two frames: one loop in ten at most (light-frame's
        // rule, any slow present taken as a wait, made a third of them two; findings.md, "The delay it first won").
        const bool few_two = r.loops > 0 && r.two_frame_loops * 10 <= r.loops;
        learnt_ok = learnt_ok && fine && drops && few_two;
        learnt_note += said + drop_said + std::to_string(r.slow_work) +
                       " presents slower than usual by their own work, taken as shown where handed over" +
                       (few_two ? "" : "; TOO MANY loops of two frames (a slow present taken for a late picture)") +
                       ". ";
      } else if (cfg.spin) {
        // input-delay-spin's row: after the picture held late, the next waits behind it in the swap chain, on the
        // processor, so the present shows no time asleep; within the 60 Hz row's limits, its pictures at the refresh
        // planned but one in twenty (taken as shown where it was handed over, each picture would wait behind the one
        // before, a refresh late for good: findings.md, "The delay it first won").
        const bool spun = r.waits > 0;
        spin_ok = spin_ok && fine && drops && spun;
        spin_note += said + drop_said + std::to_string(r.waits) + " presents waited on the processor" +
                     (spun ? "" : " (NONE: nothing measured)") + ", " + std::to_string(r.taken_spun) +
                     " taken for waits. ";
      } else {
        ok = ok && fine;
        note += said;
        drop_ok = drop_ok && drops;
        drop_note += drop_said;
      }
      if (!cfg.before && !cfg.clock && cfg.vsync) {
        // The refreshes learnt from the presents that waited (input-delay-learnt): by the 30th loop (half a second);
        // where the display's are (within half a millisecond: a slow present taken for a wait would put it anywhere);
        // each loop's picture at the refresh planned but one in twenty (a refresh learnt wrong costs one for every
        // picture until it is put right).
        const bool place = r.learnt_loop >= 0 && r.learnt_after >= -0.5 && r.learnt_after <= 0.5;
        const bool good = r.learnt_loop >= 0 && r.learnt_loop <= 30 && place && r.learnt_late * 20 <= r.loops;
        learnt_ok = learnt_ok && good;
        const std::string learnt_said =
            r.learnt_loop < 0
                ? std::string("NO refresh learnt")
                : "a refresh learnt by loop " + std::to_string(r.learnt_loop) + ", " + fixed(r.learnt_after, 2) +
                      " ms after one of the display's (" + (place ? "at it" : "NOT at it") + "; a present " +
                      fixed(r.present50, 2) + " ms), " + std::to_string(r.learnt_late) + " of " +
                      std::to_string(r.loops) + " pictures after the refresh planned";
        learnt_note += std::string(cfg.name) + ": " + learnt_said + (good ? "" : " WRONG") + ". ";
      }
      json += std::string("  {\"name\": ") + quoted(cfg.name) + ", \"hz\": " + fixed(cfg.hz, 0) +
              ", \"before\": " + (cfg.before ? "true" : "false") + ", \"vsync\": " + (cfg.vsync ? "true" : "false") +
              ", \"display_clock\": " + (cfg.clock ? "true" : "false") + ", \"run_ahead\": " +
              std::to_string(r.ahead) + ", \"presses\": " + std::to_string(r.presses) + ", \"taken\": " +
              std::to_string(r.taken) + ", \"mean_ms\": " + fixed(r.mean, 2) + ", \"p95_ms\": " + fixed(r.p95, 2) +
              ", \"least_ms\": " + fixed(r.least, 2) + ", \"most_ms\": " + fixed(r.most, 2) + ", \"read_ms\": " +
              fixed(r.read, 2) + ", \"board_ms\": " + fixed(r.board, 2) + ", \"drawn_ms\": " + fixed(r.drawn, 2) +
              ", \"present_ms\": " + fixed(r.present, 2) + ", \"shown_ms\": " + fixed(r.shown, 2) +
              ", \"lead_ms\": " + fixed(r.lead, 2) + ", \"work_p50_ms\": " + fixed(r.work50, 2) +
              ", \"work_p90_ms\": " + fixed(r.work90, 2) + ", \"work_most_ms\": " + fixed(r.work_most, 2) + ", \"loops\": " + std::to_string(r.loops) + ", \"frames\": " +
              std::to_string(r.frames) + ", \"expected\": " + std::to_string(r.expected) + ", \"late\": " +
              std::to_string(r.misses) + ", \"slow_presents\": " + (cfg.busy ? "true" : "false") +
              ", \"spins\": " + (cfg.spin ? "true" : "false") + ", \"waits\": " + std::to_string(r.waits) +
              ", \"slow_work\": " + std::to_string(r.slow_work) + ", \"taken_spun\": " +
              std::to_string(r.taken_spun) +
              ", \"learnt_loop\": " + std::to_string(r.learnt_loop) + ", \"learnt_after_ms\": " +
              fixed(r.learnt_after, 2) + ", \"learnt_late\": " + std::to_string(r.learnt_late) + "}" +
              (c + 1 < kConfigCount ? ",\n" : "\n");
    }
    json += "], \"frame_ms\": " + fixed(frame_ns_avg_ / 1e6, 3) + ", \"quick_ms\": " + fixed(quick_ns_avg_ / 1e6, 3) +
            ", \"ahead_frame_ms\": " + fixed(ahead_frame_ns_avg_ / 1e6, 3) +
            ", \"run_ahead_most\": " + std::to_string(run_ahead_most()) + ", \"sound_queue_ms\": " +
            std::to_string(settings_.latency_ms) + "}\n";
    std::ofstream(st_->out / "input-delay.json", std::ios::binary) << json;
    step("input-delay-measured", ok, "", note + "Sound: " + std::to_string(settings_.latency_ms) +
                                            " ms kept queued (Settings > Sound), the device's own buffer on top.");
    step("input-delay-no-drop", drop_ok, "", drop_note);
    step("input-delay-learnt", learnt_ok, "", learnt_note);
    step("input-delay-spin", spin_ok, "", spin_note);
    return true;
  });

  // --- run-ahead-setting: Settings > Game from the pause menu ---
  S_.push_back(key(SDL_SCANCODE_ESCAPE));
  S_.push_back([this] { return mode_ == Mode::kMenu && ui_->page() == Page::kPause; });
  S_.push_back(wait(10));
  select_entry(4);  // Settings
  S_.push_back(key(SDL_SCANCODE_RETURN));
  S_.push_back([this] { return ui_->page() == Page::kSettings; });
  S_.push_back([this] {
    ui_->set_tab(3);  // Game
    return true;
  });
  S_.push_back(wait(10));
  select_entry(2);  // Run-ahead
  S_.push_back(key(SDL_SCANCODE_RIGHT));
  S_.push_back(wait(6));
  S_.push_back(key(SDL_SCANCODE_RIGHT));
  S_.push_back(wait(70));  // the page settled, the toast of a refusal (if any) gone
  S_.push_back([this, step] {
    std::string note;
    InkLog &log = ink_log();
    log.boxes.clear();
    log.regions.clear();
    log.on = true;
    render();
    log.on = false;
    auto said = [&](const std::string &t) {
      return std::any_of(log.boxes.begin(), log.boxes.end(), [&](const InkBox &b) { return b.text == t; });
    };
    const bool row = said(tr(S::kRunAhead)), two = said(tr(S::kRunAheadTwo));
    const int most = run_ahead_most();
    const bool note_right = said(tr(most >= 2 ? S::kRunAheadNote : most == 1 ? S::kRunAheadSlow : S::kRunAheadSlowAll));
    log.boxes.clear();
    const bool shot = shoot("run-ahead-setting.png", note);
    const Settings disk = on_disk(opt_.data);
    const int want = std::min(2, most);
    const bool ok = row && note_right && (most < 2 || two) && settings_.run_ahead == want &&
                    disk.run_ahead == want && shot;
    step("run-ahead-setting", ok, "run-ahead-setting.png",
         std::string("the Game page's Run-ahead row ") + (row ? "shown" : "NOT shown") + ", set to " +
             std::to_string(settings_.run_ahead) + " frames (" + (two || most < 2 ? "shown" : "NOT shown") +
             "), its note " + (note_right ? "right" : "NOT right") + " for this computer (up to " +
             std::to_string(most) + "); settings.toml holds " + std::to_string(disk.run_ahead) + note);
    return true;
  });

  // --- run-ahead-frame-advance: back in play with run-ahead on, End stops the board and each press after runs one
  // frame, whose own picture is shown, not the one run ahead before the board stopped. The loop paced on a made-up
  // display clock, as run-ahead runs only in the paced loop ---
  S_.push_back([this] {
    g.clock = std::make_unique<SimClock>(16'666'667, true, true);
    clock_ = g.clock.get();
    clock_vsync_ = true;
    pacer_ = Pacer{};
    // Run-ahead at 2 whatever this computer offers, so that the step looks at it on any computer.
    st_->run_ahead_any = true;
    settings_.run_ahead = 2;
    return true;
  });
  S_.push_back([this] {
    if (mode_ == Mode::kGame || st_->stage_frames > 150) return true;
    if (st_->stage_frames % 15 == 14) {
      push_key(window_, SDL_SCANCODE_ESCAPE, true);
      push_key(window_, SDL_SCANCODE_ESCAPE, false);
    }
    return false;
  });
  // From the state in play run-ahead-exact started from: by now the credit may be on the continue screen, whose
  // picture stands still, and a step's own picture could not be told from one run ahead.
  S_.push_back([this] {
    if (!g.exact_state.empty()) machine_->load_state(g.exact_state);
    return true;
  });
  S_.push_back(wait(30));
  S_.push_back([this] {
    g.step_wanted = run_ahead_wanted();
    g.step_ahead_before = ahead_shown_;
    g.step_live = mode_ == Mode::kGame;
    push_key(window_, SDL_SCANCODE_END, true);
    push_key(window_, SDL_SCANCODE_END, false);
    return true;
  });
  S_.push_back(wait(4));
  for (int i = 0; i < kSteppedFrames; ++i) {
    S_.push_back([this] {
      g.step_from = machine_->frame();
      g.step_old = ahead_.screen();  // the picture last run ahead, which a step must not show
      push_key(window_, SDL_SCANCODE_END, true);
      push_key(window_, SDL_SCANCODE_END, false);
      return true;
    });
    S_.push_back(wait(4));
    S_.push_back([this] {
      constexpr int SW = ibara::Machine::kScreenWidth;
      const std::vector<uint32_t> &own = machine_->screen();
      bool same = true, old_differs = false;
      for (int y = 0; y < kGameHeight; ++y)
        for (int x = 0; x < kGameWidth; ++x) {
          const size_t at = static_cast<size_t>(x) * SW + (SW - 1 - y);
          same = same && upright_[static_cast<size_t>(y) * kGameWidth + x] == own[at];
          old_differs = old_differs || (at < g.step_old.size() && g.step_old[at] != own[at]);
        }
      ++g.steps;
      g.steps_one += stepping_ && machine_->frame() == g.step_from + 1;
      g.steps_own += same && !ahead_shown_;
      g.steps_telling += old_differs;
      return true;
    });
  }
  S_.push_back([this, step] {
    std::string note;
    const bool shot = shoot("run-ahead-frame-advance.png", note);
    // The picture run ahead must have been shown before the board stopped, and must differ from a step's own in one
    // step at least, else this step could not tell the two apart.
    const bool ahead = g.step_wanted == 2 && g.step_ahead_before && g.steps_telling > 0;
    const bool ok = g.step_live && g.steps == kSteppedFrames && g.steps_one == kSteppedFrames &&
                    g.steps_own == kSteppedFrames && ahead && shot;
    step("run-ahead-frame-advance", ok, "run-ahead-frame-advance.png",
         std::string("with run-ahead at ") + std::to_string(g.step_wanted) + " frames" +
             (g.step_live ? "" : ", NOT back in play") + ", the picture run ahead " +
             (g.step_ahead_before ? "shown" : "NOT shown") + " before End; " + std::to_string(g.steps_one) +
             " of " + std::to_string(kSteppedFrames) + " presses ran one frame, " + std::to_string(g.steps_own) +
             " showed that frame's own picture (want all); in " + std::to_string(g.steps_telling) +
             " the picture run ahead before differed from it" + note);
    return true;
  });
  S_.push_back([this] {
    clock_ = &system_clock_;
    pacer_ = Pacer{};
    st_->run_ahead_any = false;
    settings_.run_ahead = 0;
    quit_ = true;
    return true;
  });
}

// Its group and its start's steps, registered for run_selftest (selftest_groups.h).
namespace {
struct InputDelaySteps;
}  // namespace

template <>
void App::group_steps<InputDelaySteps>() {
  add_input_delay_steps();
}

namespace {

[[maybe_unused]] const bool kGroupSteps =
    selftest_steps([](int p) { return p == kInputDelaySelftestPhase; }, &App::group_steps<InputDelaySteps>);
[[maybe_unused]] const bool kInputDelayGroup = selftest_group("input-delay", 450, [](SelftestRun &r) {
  input_delay_selftests(r.log, r.options, r.art);
});

}  // namespace

}  // namespace rg
