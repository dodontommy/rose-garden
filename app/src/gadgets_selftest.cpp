// The self-test's fifth start (app_selftest.cpp): the gadgets. From a fresh data folder with a factory-fresh EEPROM,
// a credit is played with the inputs pressed by the program (scenarios/long-play.toml's, from its coin into stage 1),
// and:
//   speed-gadget-tracks  over 1480 frames of the stage, frame by frame: the game's frame counter stands still exactly
//                        where the board's drawing repeats the one before (slowdown), and the speed meter's
//                        percentage equals the share of new drawings in the last 60 frames, counted from the
//                        pictures themselves; some slowdown must be seen;
//   pace-by-clock        ten seconds by the clock with the board paced as for a player (the clips' board in the
//                        background first brought into step, as a player's is): 600 frames, give or take 3,
//                        and the speed gadget's pace within half a frame a second of 60 in the middle of its readings;
//   gadgets-full,        the play screen with the gadgets against the same screen without them: the game's pixels
//   gadgets-compact      untouched, the panels drawn where planned, the input display's button 1 lit as the game's
//                        input port says;
//   gadgets-off-rotated  a turned screen (and a stretched one): nothing drawn beside the game, and the Gadgets page
//                        saying why;
//   gadgets-page         the Gadgets page: its rows change and write the settings, the preview shows the gadgets;
//   cpu-timing-replay    the credit (CPU timing on), then a second one with CPU timing turned off on the Game page:
//                        each replay records its timing and plays back exact with it, the gadgets shown meanwhile.
#include <algorithm>
#include <cmath>
#include <deque>
#include <fstream>
#include <iterator>
#include <vector>

#include "app.h"
#include "crc32.h"
#include "selftest_groups.h"
#include "selftest_state.h"

namespace rg {

struct GadgetProbe {
  int credit = 0;            // credits begun in this start
  uint64_t play_from = 0;    // the board's frame when the credit's play began
  // speed-gadget-tracks
  // After play_from: the coin, and the stretch tracked (long-play's slowdowns come 906-983 and 2229-2297 frames
  // after its coin).
  static constexpr uint64_t kCoinAfter = 10, kTrackFrom = kCoinAfter + 850, kTrackTo = kCoinAfter + 2330;
  bool have_last = false;
  uint32_t last_counter = 0, last_crc = 0;
  std::deque<uint8_t> window;  // new drawings, the last 60 frames
  int frames = 0, still = 0, repeats = 0, mismatches = 0, checked = 0, equal = 0, min_pct = 100, min_meter = 100;
  std::string first_mismatch;
  bool tracked = false;
  // pace-by-clock
  uint64_t pace_t0 = 0, pace_f0 = 0;
  uint64_t pace_wait0 = 0;    // the board paced by the clock from here, the clip's board in the background catching up
  int64_t pace_lag0 = -1;     // how far behind that board was as the measure began (-1: none running)
  int64_t pace_lag_max = -1;  // the most it was behind while the board was paced (before and during the measure)
  int pace_q0 = -1;  // sound samples queued as the measure began
  std::vector<double> paces;  // the speed gadget's pace, read each turn of the loop once it has two seconds behind it
  // Each loop's gap on the wall clock against the main thread's CPU in it: a loop that comes late enough to cost the
  // board a frame, while the thread was mostly off the processor, is a loop the computer did not give it.
  uint64_t pace_last_ns = 0;
  double pace_last_cpu = 0;
  int pace_try = 0, pace_starved = 0;
  double pace_worst_ms = 0;
  std::string pace_tries;  // the tries before the last, as they went
  // cpu-timing-replay
  std::filesystem::path replay[2];
  ibara::Machine::CpuTiming credit_timing[2]{};
  bool replay_exact[2]{}, replay_timing_ok[2]{}, replay_gadgets[2]{};
  uint64_t replay_frames[2]{};
  int watching = -1;
  bool replay_shot = false;
  std::string replay_note;
  // gadgets-off-rotated and gadgets-page
  bool off_ok = false;
  std::string off_note, layout_after_left;
  GadgetPlace rank_after_left = GadgetPlace::kLeft, rank_after_right = GadgetPlace::kOff;
};

namespace {

void key_event(SDL_Window *window, SDL_Scancode sc, bool down) {
  SDL_Event e{};
  e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
  e.key.timestamp = SDL_GetTicksNS();
  e.key.windowID = SDL_GetWindowID(window);
  e.key.scancode = sc;
  e.key.key = SDL_GetKeyFromScancode(sc, SDL_KMOD_NONE, false);
  e.key.down = down;
  SDL_PushEvent(&e);
}

Settings disk_settings(const std::filesystem::path &data) {
  std::string warning;
  return load_settings(data, warning);
}

std::string layout_on_disk(const std::filesystem::path &data) {
  const char *names[] = {"off", "compact", "full"};
  return names[static_cast<int>(disk_settings(data).gadget_layout)];
}

std::string fixed(double v, int places) {
  char b[32];
  std::snprintf(b, sizeof b, "%.*f", places, v);
  return b;
}

// How much two pictures differ inside `r`: the mean absolute difference of their channels.
double diff_in(const std::vector<uint8_t> &a, const std::vector<uint8_t> &b, int w, const SDL_FRect &r) {
  double sum = 0;
  size_t n = 0;
  for (int y = static_cast<int>(r.y); y < static_cast<int>(r.y + r.h); ++y)
    for (int x = static_cast<int>(r.x); x < static_cast<int>(r.x + r.w); ++x)
      for (int c = 0; c < 3; ++c, ++n) {
        const size_t i = (static_cast<size_t>(y) * w + x) * 3 + c;
        sum += std::abs(static_cast<int>(a[i]) - static_cast<int>(b[i]));
      }
  return n ? sum / static_cast<double>(n) : 0;
}

// Pixels that differ inside `r`.
size_t changed_in(const std::vector<uint8_t> &a, const std::vector<uint8_t> &b, int w, const SDL_FRect &r) {
  size_t n = 0;
  for (int y = static_cast<int>(r.y); y < static_cast<int>(r.y + r.h); ++y)
    for (int x = static_cast<int>(r.x); x < static_cast<int>(r.x + r.w); ++x) {
      const size_t i = (static_cast<size_t>(y) * w + x) * 3;
      n += a[i] != b[i] || a[i + 1] != b[i + 1] || a[i + 2] != b[i + 2];
    }
  return n;
}

}  // namespace

bool long_play_held(ibara::Button b, uint64_t since_coin) {
  // scenarios/long-play.toml's own presses (coin, start, the ship chosen, fire in bursts and the ship
  // moved about), from its coin on, to frame 3820 of it: the board slows down twice on the way (findings.md,
  // "The game's frame counter"). Frames from the coin, the button, frames held.
  using B = ibara::Button;
  struct Press {
    uint32_t at;
    B button;
    uint32_t hold;
  };
  static constexpr Press kPresses[] = {
      {0, B::coin1, 6}, {60, B::start1, 6}, {200, B::p1_b1, 6}, {300, B::p1_b1, 6}, {400, B::p1_b1, 50},
      {410, B::p1_b2, 4}, {411, B::p1_left, 38}, {460, B::p1_b1, 50}, {467, B::p1_right, 8}, {520, B::p1_b1, 50},
      {531, B::p1_up, 35}, {580, B::p1_b1, 50}, {597, B::p1_right, 11}, {640, B::p1_b1, 50}, {646, B::p1_up, 31},
      {700, B::p1_b1, 50}, {705, B::p1_right, 9}, {760, B::p1_b1, 50}, {764, B::p1_right, 13}, {770, B::p1_b2, 4},
      {820, B::p1_b1, 50}, {826, B::p1_up, 18}, {880, B::p1_b1, 50}, {885, B::p1_down, 23}, {940, B::p1_b1, 50},
      {957, B::p1_down, 18}, {1000, B::p1_b1, 50}, {1010, B::p1_b2, 4}, {1012, B::p1_down, 24}, {1060, B::p1_b1, 50},
      {1065, B::p1_right, 14}, {1120, B::p1_b1, 50}, {1129, B::p1_left, 5}, {1180, B::p1_b1, 50},
      {1182, B::p1_left, 24}, {1240, B::p1_b1, 50}, {1255, B::p1_left, 25}, {1300, B::p1_b1, 50},
      {1305, B::p1_right, 8}, {1360, B::p1_b1, 50}, {1370, B::p1_b2, 4}, {1371, B::p1_up, 30}, {1420, B::p1_b1, 50},
      {1431, B::p1_right, 29}, {1480, B::p1_b1, 50}, {1494, B::p1_up, 7}, {1540, B::p1_b1, 50}, {1543, B::p1_down, 20},
      {1600, B::p1_b1, 50}, {1611, B::p1_right, 37}, {1660, B::p1_b1, 50}, {1674, B::p1_left, 11},
      {1720, B::p1_b1, 50}, {1729, B::p1_left, 7}, {1780, B::p1_b1, 50}, {1786, B::p1_up, 26}, {1840, B::p1_b1, 50},
      {1844, B::p1_left, 26}, {1900, B::p1_b1, 50}, {1909, B::p1_up, 25}, {1960, B::p1_b1, 50}, {1964, B::p1_up, 24},
      {2020, B::p1_b1, 50}, {2021, B::p1_down, 10}, {2080, B::p1_b1, 50}, {2081, B::p1_right, 20},
      {2140, B::p1_b1, 50}, {2148, B::p1_left, 34}, {2200, B::p1_b1, 50}, {2201, B::p1_down, 7}, {2260, B::p1_b1, 50},
      {2266, B::p1_left, 13}, {2320, B::p1_b1, 50},
  };
  for (const Press &e : kPresses)
    if (e.button == b && since_coin >= e.at && since_coin < e.at + e.hold) return true;
  return false;
}

void App::gadget_tick() {
  if (!st_->gadget_probe) return;
  GadgetProbe &g = *st_->gadget_probe;
  if (!machine_ || mode_ != Mode::kGame || player_ || g.credit == 0) return;
  // The credit's inputs, pressed by the program, by the board's frame (the next one to run).
  if (g.play_from == 0) g.play_from = machine_->frame();
  const uint64_t f = machine_->frame() + 1;
  if (g.credit != 1) {
    // The second credit: coin and start only (its replay is what counts).
    const uint64_t p = g.play_from;
    input_.press(ibara::Button::coin1, f >= p + 10 && f < p + 16);
    input_.press(ibara::Button::start1, f >= p + 70 && f < p + 76);
    return;
  }
  // The first: long-play's presses (long_play_held).
  using B = ibara::Button;
  constexpr B kUsed[] = {B::coin1, B::start1, B::p1_b1, B::p1_b2, B::p1_up, B::p1_down, B::p1_left, B::p1_right};
  const uint64_t coin = g.play_from + GadgetProbe::kCoinAfter;
  for (const B b : kUsed) {
    // Past the stretch tracked: fire held and the stick up and left, for the input display's pictures.
    bool down = g.tracked && (b == B::p1_b1 || b == B::p1_up || b == B::p1_left);
    down = down || (f >= coin && long_play_held(b, f - coin));
    input_.press(b, down);
  }
}

void App::gadget_after_frame(uint64_t frame) {
  if (!st_->gadget_probe) return;
  GadgetProbe &g = *st_->gadget_probe;
  if (player_) {
    // A replay playing: the gadgets follow it as they follow play.
    // Once a loop, three frames a loop while fast-forwarded: from 30 frames before its end.
    if (g.watching >= 0 && frame + 30 >= player_->frames() && !replay_done_ && !g.replay_gadgets[g.watching]) {
      render();
      const bool shown = gadgets_.last_plan().shown() && gadgets_.speed().frames() == SpeedMeter::kWindow &&
                         gadgets_.reads_memory();
      g.replay_gadgets[g.watching] = shown;
      if (g.watching == 0 && !g.replay_shot) {
        std::vector<uint8_t> rgb;
        int w = 0, h = 0;
        g.replay_shot = read_canvas(rgb, w, h) && write_png(st_->out / "cpu-timing-replay.png", rgb, w, h);
      }
      present();
    }
    return;
  }
  if (g.credit != 1 || g.play_from == 0 || g.tracked) return;
  if (frame < g.play_from + GadgetProbe::kTrackFrom) return;
  // The drawing of this frame against the one before, and the game's frame counter as the gadget read it.
  const std::vector<uint32_t> &s = machine_->screen();
  const uint32_t crc = ibara::crc32(0, s.data(), s.size() * 4);
  const uint32_t counter = gadgets_.counter();
  if (g.have_last) {
    const bool advanced = counter != g.last_counter, fresh = crc != g.last_crc;
    ++g.frames;
    g.still += !advanced;
    g.repeats += !fresh;
    if (advanced != fresh) {
      if (!g.mismatches)
        g.first_mismatch = "frame " + std::to_string(frame) + ": counter " + (advanced ? "advanced" : "stood") +
                           ", drawing " + (fresh ? "new" : "repeated");
      ++g.mismatches;
    }
    g.window.push_back(fresh ? 1 : 0);
    if (g.window.size() > SpeedMeter::kWindow) g.window.pop_front();
    if (g.window.size() == SpeedMeter::kWindow) {
      int n = 0;
      for (const uint8_t v : g.window) n += v;
      const int counted = static_cast<int>(std::lround(100.0 * n / SpeedMeter::kWindow));
      const int meter = gadgets_.speed().percent();
      ++g.checked;
      g.equal += meter == counted;
      g.min_pct = std::min(g.min_pct, counted);
      g.min_meter = std::min(g.min_meter, meter);
    }
  }
  g.have_last = true;
  g.last_counter = counter;
  g.last_crc = crc;
  if (frame >= g.play_from + GadgetProbe::kTrackTo) {
    g.tracked = true;
    const bool ok = gadgets_.reads_memory() && g.frames > 0 && g.mismatches == 0 && g.still > 0 &&
                    g.checked > 0 && g.equal == g.checked && g.min_meter < 100;
    st_->log->steps.push_back(
        {"speed-gadget-tracks", ok, "",
         "frames " + std::to_string(g.play_from + GadgetProbe::kTrackFrom) + "-" + std::to_string(frame) +
             " of stage 1 (CPU timing on): the game's frame counter (work RAM 0x0C286298) stood still in " +
             std::to_string(g.still) + " frames and the drawing repeated in " + std::to_string(g.repeats) + " of " +
             std::to_string(g.frames) + "; " +
             (g.mismatches ? std::to_string(g.mismatches) + " frames DISAGREE, the first " + g.first_mismatch
                           : "they agree frame by frame") +
             "; the meter's percentage equals the share of new drawings in the last 60 frames in " +
             std::to_string(g.equal) + " of " + std::to_string(g.checked) + " frames; lowest " +
             std::to_string(g.min_meter) + "% (counted " + std::to_string(g.min_pct) + "%)" +
             (g.min_meter < 100 ? "" : "; NO slowdown seen")});
  }
}

void App::add_gadget_steps() {
  st_->gadget_probe = std::make_shared<GadgetProbe>();
  shadow_in_test_ = true;  // pace-by-clock: the board paced beside the clip's board in the background, as a player's
  auto &S_ = st_->script;
  auto step = [this](const std::string &name, bool ok, const std::string &shot, const std::string &note) {
    st_->log->steps.push_back({name, ok, shot, note});
  };
  auto wait = [this](uint64_t n) { return [this, n] { return st_->stage_frames >= n; }; };
  auto key = [this](SDL_Scancode sc) {
    return [this, sc] {
      key_event(window_, sc, true);
      key_event(window_, sc, false);
      return true;
    };
  };
  auto press = [&](SDL_Scancode sc, uint64_t settle = 4) {
    S_.push_back(key(sc));
    S_.push_back(wait(settle));
  };
  auto select_entry = [&](int want) {
    S_.push_back([this, want] {
      const int at = ui_->selection(ui_->page());
      if (at == want) return true;
      if (st_->stage_frames % 3 == 0) {
        key_event(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, true);
        key_event(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, false);
      }
      return false;
    });
    S_.push_back(wait(3));
  };
  auto to_tab = [&](int want) {
    S_.push_back([this, want] {
      if (ui_->page() != Page::kSettings) return false;
      if (ui_->tab() == want) return true;
      if (st_->stage_frames % 3 == 0) {
        key_event(window_, ui_->tab() > want ? SDL_SCANCODE_Q : SDL_SCANCODE_E, true);
        key_event(window_, ui_->tab() > want ? SDL_SCANCODE_Q : SDL_SCANCODE_E, false);
      }
      return false;
    });
    S_.push_back(wait(48));
  };
  auto play = [&] {
    S_.push_back([this] {
      ++st_->gadget_probe->credit;
      st_->gadget_probe->play_from = 0;
      return true;
    });
    // The board behind the menus boots to where it takes a coin and waits there: Play from there.
    S_.push_back([this] { return machine_ && machine_->frame() >= boot_hold_frame(); });
    select_entry(0);  // Play
    S_.push_back(key(SDL_SCANCODE_RETURN));
    S_.push_back([this] { return mode_ == Mode::kGame; });
  };
  // The screen in play drawn as `change` sets the settings, read back; the settings as they were after.
  auto picture_with = [this](const std::function<void(Settings &)> &change, std::vector<uint8_t> &rgb, int &w,
                             int &h) {
    const Settings keep = settings_;
    change(settings_);
    render();
    if (screen_.art_pending()) {
      screen_.finish_art(renderer_);
      render();
    }
    const bool ok = read_canvas(rgb, w, h);
    const GadgetPlan plan = gadgets_.last_plan();
    settings_ = keep;
    present();
    return ok ? plan : GadgetPlan{};
  };

  // --- The credit, CPU timing on (the default) ---
  play();
  // speed-gadget-tracks reports from gadget_after_frame as the stretch ends.
  S_.push_back([this] { return st_->gadget_probe->tracked; });
  // pace-by-clock: the board at its own rate by the clock for ten seconds. Real time is the point, so a computer busy
  // with other work can take it from the program: a loop that comes late enough to cost the board a frame (App::
  // frames_due runs at most 4 a loop) while the main thread was mostly off the processor is one the computer did not
  // give it. A count that is wrong with such loops in it is measured again, up to five times in all; a count that is
  // wrong without them, or wrong every time, fails.
  S_.push_back([=, this] {
    GadgetProbe &g = *st_->gadget_probe;
    constexpr int kTries = 5;
    constexpr uint64_t kLateNs = 50'000'000;  // later than this, a loop may lose the board a frame
    const uint64_t now = SDL_GetTicksNS();
    const double cpu = thread_cpu_seconds();
    if (!real_timing_) {
      real_timing_ = true;
      last_tick_ns_ = now;
      frame_credit_ = 0;
      g.pace_wait0 = now;
      g.pace_t0 = 0;
      // The clip's board in the background (clip_shadow.h): run faster than the clock until now, the self-test has
      // left it thousands of frames behind, and it would go flat out on a core of its own through the measure to catch
      // up (on the Mac, at its low priority, it never did); beside a player's board, paced from its first frame, it
      // keeps step. So it starts again here from a state of this board, as after a state loaded (App::load_state),
      // and the measure begins once it has caught up (30 s at most).
      if (clip_shadow_.running()) {
        forget_clip_states();
        shadow_from_frame_ = machine_->frame();
        shadow_from_ = std::make_shared<const std::vector<uint8_t>>(machine_->save_state());
      }
      return false;
    }
    // How far the clip's board in the background is behind this one, or -1 with none running.
    const int64_t lag = clip_shadow_.running() && !clip_shadow_.lost()
                            ? static_cast<int64_t>(machine_->frame()) - static_cast<int64_t>(clip_shadow_.frame())
                            : -1;
    if (g.pace_t0 == 0) {
      if ((lag > 3 || shadow_pending_) && now - g.pace_wait0 < 30'000'000'000ull)
        return false;
      // The sound queue as a player's sits: at its target. The self-test has queued seconds of sound ahead, which
      // App::frames_due would drain by holding the board 0.5% slow throughout.
      if (audio_.ok()) {
        audio_.clear();
        audio_.push(std::vector<int16_t>(static_cast<size_t>(queue_target_), 0));
      }
      last_tick_ns_ = now;
      frame_credit_ = 0;
      queued_avg_ = queue_target_;
      g.pace_q0 = audio_.ok() ? audio_.queued() : -1;
      g.pace_t0 = g.pace_last_ns = now;
      g.pace_last_cpu = cpu;
      g.pace_f0 = machine_->frame();
      g.pace_lag0 = lag;
      g.pace_lag_max = lag;
      g.paces.clear();
      g.pace_starved = 0;
      g.pace_worst_ms = 0;
      ++g.pace_try;
      return false;
    }
    const uint64_t gap = now - g.pace_last_ns;
    const double off = static_cast<double>(gap) / 1e9 - (cpu - g.pace_last_cpu);  // seconds off the processor
    if (gap > kLateNs && off > static_cast<double>(gap) / 2e9) {
      ++g.pace_starved;
      g.pace_worst_ms = std::max(g.pace_worst_ms, static_cast<double>(gap) / 1e6);
    }
    g.pace_last_ns = now;
    g.pace_last_cpu = cpu;
    g.pace_lag_max = std::max(g.pace_lag_max, lag);
    if (now - g.pace_t0 < 10'000'000'000ull) {
      const double p = gadgets_.speed().pace(now);
      if (now - g.pace_t0 >= 2'000'000'000ull && p > 0) g.paces.push_back(p);
      return false;
    }
    const uint64_t ran = machine_->frame() - g.pace_f0;
    const double secs = static_cast<double>(now - g.pace_t0) / 1e9, pace = gadgets_.speed().pace(now);
    real_timing_ = false;
    const double want = secs * kFrameRate;
    // The gadget's pace is the last two seconds': after a stall of this PC's (the self-test runs its groups side by
    // side) the board makes the frames up and one reading lies a little over 60 (60.53 once in the gate, 601 frames in
    // 10.001 s). What it reads most of the time, the middle of its readings, must be the board's rate.
    std::vector<double> sorted = g.paces;
    std::sort(sorted.begin(), sorted.end());
    const double middle = sorted.empty() ? -1 : sorted[sorted.size() / 2];
    const bool ok = std::abs(static_cast<double>(ran) - 600.0) <= 3.0 && middle > 59.5 && middle < 60.5 && pace > 0;
    const std::string starved =
        g.pace_starved ? std::to_string(g.pace_starved) + " loop(s) held off the processor, the longest " +
                             fixed(g.pace_worst_ms, 0) + " ms"
                       : "the program had the processor throughout";
    if (!ok && g.pace_starved && g.pace_try < kTries) {
      g.pace_tries += "try " + std::to_string(g.pace_try) + ": " + std::to_string(ran) + " frames, pace " +
                      fixed(middle, 2) + ", " + starved + ", so measured again; ";
      return false;  // real_timing_ off: the next loop begins the next try
    }
    step("pace-by-clock", ok, "",
         "in play with the board paced by the clock as for a player: " + g.pace_tries + "try " +
             std::to_string(g.pace_try) + " of at most " + std::to_string(kTries) + ": " + std::to_string(ran) +
             " frames in " + fixed(secs, 3) + " s (the board's 60.024 Hz makes " + fixed(want, 1) +
             "; 600 +- 3 wanted); the speed gadget's pace read " + fixed(middle, 2) + " frames a second in the middle of " +
             std::to_string(sorted.size()) + " readings over the last eight seconds (" +
             (sorted.empty() ? std::string("none") : fixed(sorted.front(), 2) + " to " + fixed(sorted.back(), 2)) + "), " +
             fixed(pace, 2) + " at the end; " + starved + "; sound queued " +
             std::to_string(g.pace_q0) + " samples at the start, " + std::to_string(audio_.ok() ? audio_.queued() : -1) +
             " at the end (target " + std::to_string(static_cast<int>(queue_target_)) + "); " +
             (g.pace_lag0 < 0 ? std::string("no clip board in the background")
                              : "the clip's board in the background " + std::to_string(g.pace_lag0) +
                                    " frames behind as it began, after " +
                                    fixed(static_cast<double>(g.pace_t0 - g.pace_wait0) / 1e9, 2) +
                                    " s by the clock, at most " + std::to_string(g.pace_lag_max) + " during it") +
             (!ok && g.pace_starved ? "; the computer did not give the program the processor in any try" : ""));
    return true;
  });
  // gadgets-full and gadgets-compact: the screen with them against the screen without.
  for (const GadgetLayout lay : {GadgetLayout::kFull, GadgetLayout::kCompact}) {
    S_.push_back([=, this] {
      const char *name = lay == GadgetLayout::kFull ? "gadgets-full" : "gadgets-compact";
      std::vector<uint8_t> off, on;
      int w = 0, h = 0, w2 = 0, h2 = 0;
      picture_with([](Settings &s) { s.gadget_layout = GadgetLayout::kOff; }, off, w, h);
      const GadgetPlan plan = picture_with(
          [lay](Settings &s) {
            s.gadget_layout = lay;
            s.gadget_speed = s.gadget_inputs = true;
            s.gadget_speed_side = 0;
            s.gadget_inputs_side = 1;
          },
          on, w2, h2);
      const bool read = !off.empty() && off.size() == on.size() && w == w2 && h == h2;
      const ScreenLayout l = layout_screen(settings_, w, h);
      size_t game_changed = 1;
      double speed_diff = 0, inputs_diff = 0;
      if (read) {
        game_changed = changed_in(off, on, w, l.footprint);
        speed_diff = diff_in(off, on, w, plan.speed);
        inputs_diff = diff_in(off, on, w, plan.inputs);
      }
      // Button 1 as the game received it, and as the input display drew it: lit, its colour whole (crimson).
      const bool fire = !(gadgets_.ports()[1] & 0x10);
      float bx = 0, by = 0, br = 0;
      bool lit = false, found = read && gadgets_.button_at(0, 0, bx, by, br);
      if (found) {
        // Left of its letter, inside the circle.
        const size_t i = (static_cast<size_t>(by) * w + static_cast<size_t>(bx - br * 0.6f)) * 3;
        const SDL_FColor c = rgb(palette::kCrimson);
        lit = std::abs(on[i] - c.r * 255) < 14 && std::abs(on[i + 1] - c.g * 255) < 14 && std::abs(on[i + 2] - c.b * 255) < 14;
      }
      const bool wrote = read && write_png(st_->out / (std::string(name) + ".png"), on, w, h);
      const bool ok = read && plan.layout == lay && plan.speed.w > 0 && plan.inputs.w > 0 && game_changed == 0 &&
                      speed_diff > 8 && inputs_diff > 8 && found && lit == fire && wrote &&
                      plan.speed.x + plan.speed.w <= l.footprint.x && plan.inputs.x >= l.footprint.x + l.footprint.w;
      const double pace = gadgets_.speed().pace(SDL_GetTicksNS());
      step(name, ok, std::string(name) + ".png",
           std::string(plan.layout == lay ? (lay == GadgetLayout::kFull ? "full" : "compact") : "NOT the layout asked") +
               " gadgets in play at frame " + std::to_string(machine_->frame()) + ": speed " +
               std::to_string(static_cast<int>(plan.speed.w)) + "x" + std::to_string(static_cast<int>(plan.speed.h)) +
               " left of the game, inputs " + std::to_string(static_cast<int>(plan.inputs.w)) + "x" +
               std::to_string(static_cast<int>(plan.inputs.h)) + " right of it; " +
               (game_changed ? std::to_string(game_changed) + " of the game's pixels CHANGED by them"
                             : "the game's pixels untouched") +
               "; the panels differ from the screen without them by " + fixed(speed_diff, 1) + " and " +
               fixed(inputs_diff, 1) + "; the game read button 1 " + (fire ? "down" : "up") + ", the display shows it " +
               (found ? (lit ? "lit" : "unlit") : "NOWHERE") + "; speed " + std::to_string(gadgets_.speed().percent()) +
               "%, pace " + fixed(pace, 2));
      return true;
    });
  }
  // gadgets-off-rotated: turned a quarter (and stretched), nothing is drawn beside the game.
  S_.push_back([=, this] {
    GadgetProbe &g = *st_->gadget_probe;
    g.off_ok = true;
    for (int k = 0; k < 2; ++k) {
      auto change = [k](GadgetLayout lay) {
        return [k, lay](Settings &s) {
          s.gadget_layout = lay;
          if (k == 0) s.rotation = 90;
          if (k == 1) s.scaling = Scaling::kStretch;
        };
      };
      std::vector<uint8_t> off, on;
      int w = 0, h = 0, w2 = 0, h2 = 0;
      picture_with(change(GadgetLayout::kOff), off, w, h);
      const GadgetPlan plan = picture_with(change(GadgetLayout::kFull), on, w2, h2);
      const bool same = !off.empty() && off == on;
      const bool why = plan.off == (k == 0 ? GadgetPlan::Off::kRotated : GadgetPlan::Off::kNoRoom);
      g.off_ok = g.off_ok && same && why && !plan.shown();
      g.off_note += std::string(k == 0 ? "turned 90 degrees" : "stretched") + ": " +
                    (why ? (k == 0 ? "off as turned" : "off for want of room") : "NOT off for the right reason") +
                    ", the screen in play " +
                    (same ? "the same as with them off" : "DIFFERS from the one with them off") + "; ";
    }
    settings_.rotation = 90;  // for the page's picture: it says why
    ui_->settings_changed = true;
    return true;
  });
  S_.push_back(key(SDL_SCANCODE_ESCAPE));  // the pause menu
  S_.push_back(wait(6));
  select_entry(4);  // Settings
  S_.push_back(key(SDL_SCANCODE_RETURN));
  S_.push_back(wait(6));
  to_tab(5);
  S_.push_back([=, this] {
    GadgetProbe &g = *st_->gadget_probe;
    const GadgetPlan plan = plan_gadgets(settings_, canvas_w_, canvas_h_);
    const bool page = ui_->page() == Page::kSettings && ui_->tab() == 5 && plan.off == GadgetPlan::Off::kRotated;
    std::string note = g.off_note + "on the Gadgets page, turned: " +
                       (page ? "the status says \"" + std::string(tr(S::kGadgetsOffRotated)) + "\""
                             : "NOT shown as off for the turn");
    // Every row but Layout and More (which only leads on) is dimmed: none of the gadgets does anything on a turned screen.
    const int rows = ui_->entries(Page::kSettings), in_use = ui_->rows_in_use();
    const bool dimmed = rows > 2 && in_use == 2;
    note += "; " + std::to_string(rows - in_use) + " of the " + std::to_string(rows) + " rows dimmed" +
            (dimmed ? " (all but Layout and More)" : ", NOT all but Layout and More");
    const bool wrote = shoot("gadgets-off-rotated.png", note);
    step("gadgets-off-rotated", g.off_ok && page && dimmed && wrote, "gadgets-off-rotated.png", note);
    settings_.rotation = 0;
    ui_->settings_changed = true;
    return true;
  });
  S_.push_back(wait(48));
  // gadgets-page: Left and Right on Layout write it; the page with them shown.
  select_entry(0);
  press(SDL_SCANCODE_LEFT, 8);
  S_.push_back([this] {
    st_->gadget_probe->layout_after_left = layout_on_disk(opt_.data);
    return true;
  });
  press(SDL_SCANCODE_RIGHT, 8);
  // The rank gadget's row (the first of the play gadgets): Left turns it off, Right puts it back on the left.
  select_entry(3);  // More
  press(SDL_SCANCODE_RETURN, 8);
  select_entry(2);  // after the two sides
  press(SDL_SCANCODE_LEFT, 8);
  S_.push_back([this] {
    st_->gadget_probe->rank_after_left = disk_settings(opt_.data).gadget_rank;
    return true;
  });
  press(SDL_SCANCODE_RIGHT, 48);
  S_.push_back([this] {
    st_->gadget_probe->rank_after_right = disk_settings(opt_.data).gadget_rank;
    std::string unused;
    shoot("gadgets-page-more.png", unused);  // looked at, not a step of its own
    return true;
  });
  press(SDL_SCANCODE_ESCAPE, 48);  // the page's everyday rows
  S_.push_back([=, this] {
    const std::string after_left = st_->gadget_probe->layout_after_left;
    const std::string after_right = layout_on_disk(opt_.data);
    const GadgetPlan plan = plan_gadgets(settings_, canvas_w_, canvas_h_);
    const std::string shown = ui_->row_value(S::kGadgetLayout);
    const GadgetProbe &g = *st_->gadget_probe;
    const bool rank_ok = g.rank_after_left == GadgetPlace::kOff && g.rank_after_right == GadgetPlace::kLeft &&
                         ui_->row_value(S::kGadgetRank) == tr(S::kSideLeft) && plan.rank.w > 0 &&
                         plan.rank.x + plan.rank.w <= layout_screen(settings_, canvas_w_, canvas_h_).footprint.x;
    // All six play gadgets on the left with the speed meter: too tall even compact. Those that fit show, in order;
    // the right side keeps its own; nothing runs off the screen.
    Settings crowd = settings_;
    crowd.gadget_medal = crowd.gadget_items = crowd.gadget_boss = crowd.gadget_pace = GadgetPlace::kLeft;
    const GadgetPlan cp = plan_gadgets(crowd, canvas_w_, canvas_h_);
    bool inside = true;
    int placed_left = 0;
    for (const SDL_FRect &b : cp.boxes()) {
      inside = inside && (b.w <= 0 || b.y + b.h <= static_cast<float>(canvas_h_));
      placed_left += b.w > 0 && b.x < static_cast<float>(canvas_w_) / 2;
    }
    const bool crowd_ok = cp.off == GadgetPlan::Off::kNone && cp.crowded && cp.layout == GadgetLayout::kCompact &&
                          cp.speed.w > 0 && cp.inputs.w > 0 && cp.rank.w > 0 && placed_left < 7 && inside;
    const bool ok = ui_->page() == Page::kSettings && ui_->tab() == 5 && after_left == "compact" &&
                    after_right == "full" && shown == tr(S::kGadgetFull) && plan.shown() &&
                    plan.layout == GadgetLayout::kFull && rank_ok && crowd_ok;
    std::string note = std::string(ui_->tab() == 5 ? "the Gadgets page" : "NOT the Gadgets page") +
                       "; Left set Layout to " + after_left + " in settings.toml, Right back to " + after_right +
                       " (shown " + shown + "); the preview " + (plan.shown() ? "shows them full" : "shows NONE") +
                       "; Left on Rank wrote " + (g.rank_after_left == GadgetPlace::kOff ? "off" : "NOT off") +
                       ", Right " + (g.rank_after_right == GadgetPlace::kLeft ? "left" : "NOT left") +
                       (plan.rank.w > 0 ? ", the rank gadget planned left of the game" : ", the rank gadget NOT planned") +
                       "; with all seven on the left: " +
                       (crowd_ok ? std::to_string(placed_left) + " of 7 placed there compact, the input display kept on the right, "
                                   "the plan marked crowded (the page then says so)"
                                 : "NOT placed as they fit");
    const bool wrote = shoot("gadgets-page.png", note);
    step("gadgets-page", ok && wrote, "gadgets-page.png", note);
    return true;
  });
  S_.push_back(key(SDL_SCANCODE_ESCAPE));  // the pause menu
  S_.push_back(wait(6));
  select_entry(6);  // Quit to menu: the credit is kept as a replay
  S_.push_back(key(SDL_SCANCODE_RETURN));
  S_.push_back(wait(20));
  S_.push_back([this] {
    GadgetProbe &g = *st_->gadget_probe;
    g.replay[0] = last_replay_;
    g.credit_timing[0] = ibara::Machine::CpuTiming::cache;
    return true;
  });

  // --- CPU timing off on the Game page, and a second credit ---
  select_entry(4);  // Settings
  S_.push_back(key(SDL_SCANCODE_RETURN));
  S_.push_back(wait(6));
  to_tab(3);
  select_entry(3);  // More
  press(SDL_SCANCODE_RETURN, 8);
  select_entry(0);  // CPU timing
  press(SDL_SCANCODE_RIGHT, 20);
  S_.push_back([=, this] {
    // The board behind the menus had no credit: it started again with the new timing.
    GadgetProbe &g = *st_->gadget_probe;
    g.credit_timing[1] = machine_ ? machine_->cpu_timing() : ibara::Machine::CpuTiming::cache;
    g.replay_note = std::string("CPU timing ") + (settings_.cpu_cache_timing ? "STILL on" : "turned off") +
                    " on the Game page (settings.toml: " + (disk_settings(opt_.data).cpu_cache_timing ? "cache" : "interpreter") +
                    "), the board behind the menus " +
                    (g.credit_timing[1] == ibara::Machine::CpuTiming::interpreter ? "restarted with MAME's interpreter timing"
                                                                                   : "did NOT take it") + "; ";
    std::string unused;
    shoot("settings-game-cpu-timing.png", unused);  // looked at, not a step of its own
    return true;
  });
  press(SDL_SCANCODE_ESCAPE, 8);  // the page's everyday rows
  S_.push_back(key(SDL_SCANCODE_ESCAPE));
  S_.push_back(wait(6));
  play();
  S_.push_back([this] { return machine_->frame() > st_->gadget_probe->play_from + 300; });
  S_.push_back(key(SDL_SCANCODE_ESCAPE));
  S_.push_back(wait(6));
  select_entry(6);  // Quit to menu
  S_.push_back(key(SDL_SCANCODE_RETURN));
  S_.push_back(wait(20));
  S_.push_back([this] {
    st_->gadget_probe->replay[1] = last_replay_;
    return true;
  });
  // Each replay watched to its end, fast-forwarded (the key held), with the timing it records.
  for (int i = 0; i < 2; ++i) {
    S_.push_back([=, this] {
      GadgetProbe &g = *st_->gadget_probe;
      if (g.replay[i].empty() || !watch_replay(g.replay[i])) return true;
      g.watching = i;
      g.replay_timing_ok[i] = machine_->cpu_timing() == g.credit_timing[i];
      const Binding &b = settings_.controls.bind[bind_index(Sys::kFastForward)];
      if (!b.keys.empty()) key_event(window_, SDL_GetScancodeFromName(b.keys[0].c_str()), true);
      return true;
    });
    S_.push_back([=, this] {
      GadgetProbe &g = *st_->gadget_probe;
      if (g.watching != i) return true;
      if (!replay_done_) return st_->stage_frames > 20000;  // given up on (reported below)
      const Binding &b = settings_.controls.bind[bind_index(Sys::kFastForward)];
      if (!b.keys.empty()) key_event(window_, SDL_GetScancodeFromName(b.keys[0].c_str()), false);
      g.replay_exact[i] = replay_exact_;
      g.replay_frames[i] = machine_->frame();
      g.watching = -1;
      return true;
    });
    S_.push_back(wait(10));
    S_.push_back(key(SDL_SCANCODE_ESCAPE));  // the replay's end: back to the Replays page
    S_.push_back(wait(10));
  }
  S_.push_back([=, this] {
    GadgetProbe &g = *st_->gadget_probe;
    std::string note = g.replay_note;
    bool ok = true;
    for (int i = 0; i < 2; ++i) {
      Replay r;
      const bool read = !g.replay[i].empty() && load_replay(g.replay[i], r).empty();
      const bool recorded = read && r.cpu_timing == g.credit_timing[i];
      const char *name = g.credit_timing[i] == ibara::Machine::CpuTiming::cache ? "cache" : "interpreter";
      ok = ok && recorded && g.replay_timing_ok[i] && g.replay_exact[i] && g.replay_gadgets[i];
      note += std::string(i == 0 ? "the first credit (" : "the second (") + name + " timing): " +
              (read ? "its replay records " + std::string(r.cpu_timing == ibara::Machine::CpuTiming::cache ? "cache" : "interpreter")
                    : "NO replay") +
              ", played back with " + (g.replay_timing_ok[i] ? "the same" : "ANOTHER") + " timing to frame " +
              std::to_string(g.replay_frames[i]) + ", " + (g.replay_exact[i] ? "exact" : "NOT exact") +
              ", the gadgets " + (g.replay_gadgets[i] ? "shown meanwhile" : "NOT shown") + "; ";
    }
    // Back to the default for whoever uses this folder next.
    settings_.cpu_cache_timing = true;
    save_settings_now();
    step("cpu-timing-replay", ok && g.replay_shot, g.replay_shot ? "cpu-timing-replay.png" : "", note);
    return true;
  });
  S_.push_back([this] {
    quit_ = true;
    return true;
  });
}

// Its groups and its starts' steps, registered for run_selftest (selftest_groups.h).
namespace {

[[maybe_unused]] const bool kGadgetsGroup = selftest_group("gadgets", 30, [](SelftestRun &r) {
  r.guided_start(kGadgetSelftestPhase, "selftest-gadgets");
});

}  // namespace

}  // namespace rg
