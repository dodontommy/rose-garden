// The program around the board, light (the group `light-frame`, step `light-frame`; findings.md, "The program around
// the board"). A start of each game (Black Label's and Pink Sweets' where ROSEGARDEN_SELFTEST_ROMS holds their sets),
// the gadgets full and the side panels' art, as a player has them by default:
//   - a played stretch at 1920 x 1080: the calls to the renderer, the textures made, the pictures uploaded and the
//     heap allocations of each frame counted (counts, not times: a busy computer cannot fail it), each held to a limit
//     set from the measurement;
//   - the window hidden in play: nothing drawn while the board plays on; shown again, drawn at once;
//   - the pause menu at rest: nothing drawn; a key answered at once.
// With ROSEGARDEN_MEASURE_FRAME set (the measure behind findings.md, not the gate's), each game's play also at
// 1280 x 800 and 3840 x 2160 with the filter off and on, the play thread's time in each part of a frame, and then for a
// few seconds each by the wall clock, the loop paced as a player's: play, play with the window hidden, the pause menu at
// rest and the title menu at rest; written to OUT/light-frame-<game>.txt.
#include <algorithm>
#include <cmath>
#include <array>
#include <cstdio>
#include <fstream>
#include <functional>
#include <memory>
#include <set>

#include "app.h"
#include "cpu_time.h"
#include "selftest_groups.h"
#include "selftest_state.h"
#include "selftest_util.h"

namespace rg {
namespace {

using selftest::push_key;

constexpr int kLightIbaraPhase = 76, kLightBlkPhase = 77, kLightPinkPhase = 78;  // the gadget screen's 73..75, the museum's 80..83
constexpr int kSettle = 48;
// The stretch counted: from this many board frames into play, this many frames.
constexpr uint64_t kCountFrom = 360, kCountFrames = 300;

// The limits, per frame drawn in play (findings.md, "The program around the board": the counts measured, with room for
// a busier moment of the game than the stretch measured shows). The calls to the renderer, a frame on average, by
// game: measured 322 (Ibara), 116 (Black Label), 323 (Pink Sweets); each screen drawn whole, as before, took 611, 439
// and 565, which each limit fails.
double most_calls_mean(int phase) {
  return phase == kLightBlkPhase ? 200 : 450;
}
// The most in one frame (the frame the ground is drawn again, every panel with it): measured 427 at most; the whole
// screen drawn before took 679 at most.
constexpr uint64_t kMostCallsOne = 800;
constexpr uint64_t kMostMadeInStretch = 0;   // textures made over the whole stretch: none, all kept
constexpr double kMostUploadsMean = 1.0;     // the board's picture, once a frame at most
// Heap allocations on the loop's thread, a frame on average. Outside the board (and run-ahead and the self-test's own
// probes): what the program around it takes, measured 0 to 1 once the plan, the reading, the lettering and the panels'
// words were kept (about 6 before; 300 to 500 with the screen drawn whole); held to 2, the program's own in every part
// (on a Mac less what SDL's Metal driver and the system make inside the renderer's calls: kRendererAllocs). All of the thread's, the
// board's own included (the recompiled game's, under runner/, which this does not change; about 275 a frame) and the
// renderer's own C++ where it is counted (as on a Mac): measured 240 to 337; held to 500.
constexpr double kMostAllocsOutside = 2;
constexpr double kMostAllocsMean = 500;

struct LightProbe {
  std::set<int> ran;
  std::vector<std::string> checks;  // each "ok: ..." or "FAILED ...: ..."
  bool ok = true;
  void check(const std::string &what, bool good, const std::string &detail) {
    ok = ok && good;
    checks.push_back(std::string(good ? "" : "FAILED ") + what + ": " + detail);
  }
};
LightProbe g_light;

const char *game_of(int phase) {
  return phase == kLightBlkPhase ? "ibarablk" : phase == kLightPinkPhase ? "pinkswts" : "ibara";
}

std::string num(double v, int places = 2) {
  char b[48];
  std::snprintf(b, sizeof b, "%.*f", places, v);
  return b;
}

bool measuring() {
  const char *m = SDL_getenv("ROSEGARDEN_MEASURE_FRAME");
  return m && *m;
}

// The program's own heap allocations of a stretch outside the board, run-ahead and the self-test's probes: in each other
// part and between the parts, less what the renderer made inside its calls where that is its own (kRendererAllocs).
bool left_out_of_program(LoopCost::Part p) {
  return p == LoopCost::kBoard || p == LoopCost::kAhead || p == LoopCost::kSelftest;
}
uint64_t allocs_outside(const LoopCost::Sum &s) {
  uint64_t in = 0;
  for (int p = 0; p < LoopCost::kCount; ++p)
    if (left_out_of_program(static_cast<LoopCost::Part>(p))) in += s.part_counts[static_cast<size_t>(p)].program_allocs();
  const uint64_t all = s.all.program_allocs();
  return all > in ? all - in : 0;
}
// The renderer's own allocations left out of those (none where kRendererAllocs is false).
uint64_t renderer_allocs_outside(const LoopCost::Sum &s) {
  if (!kRendererAllocs) return 0;
  uint64_t in = 0;
  for (int p = 0; p < LoopCost::kCount; ++p)
    if (left_out_of_program(static_cast<LoopCost::Part>(p))) in += s.part_counts[static_cast<size_t>(p)].renderer_allocs;
  return s.all.renderer_allocs > in ? s.all.renderer_allocs - in : 0;
}
// The part with the most of the program's own allocations outside the board, "name n.nn"; empty when none has any.
std::string most_allocating_part(const LoopCost::Sum &s, double frames) {
  int most = -1;
  uint64_t n = 0;
  for (int p = 0; p < LoopCost::kCount; ++p) {
    const auto part = static_cast<LoopCost::Part>(p);
    const uint64_t a = s.part_counts[static_cast<size_t>(p)].program_allocs();
    if (!left_out_of_program(part) && a > n) most = p, n = a;
  }
  if (most < 0) return "";
  return std::string(LoopCost::name(static_cast<LoopCost::Part>(most))) + " " +
         num(static_cast<double>(n) / frames, 2);
}

// The play thread's time outside the board, run-ahead, the self-test's probes and the waits, per frame drawn (ms).
double outside_ms(const LoopCost::Sum &s) {
  const uint64_t in = s.ns[LoopCost::kBoard] + s.ns[LoopCost::kSelftest] + s.ns[LoopCost::kWait] + s.ns[LoopCost::kAhead];
  return static_cast<double>(s.loop_ns - std::min(s.loop_ns, in)) / 1e6 / static_cast<double>(std::max<uint64_t>(1, s.draws));
}

// A fixed piece of work (a chain of multiplications that cannot be shortened), timed on the thread's clock: what it
// takes tells how fast the processor runs the thread at that moment, whatever the program does around it.
volatile uint32_t g_fixed_sink = 0;
uint64_t fixed_work_ns() {
  const uint64_t t0 = thread_cpu_ns();
  uint32_t x = g_fixed_sink | 1u;
  for (int i = 0; i < 20000; ++i) x = x * 1664525u + 1013904223u;
  g_fixed_sink = x;
  return thread_cpu_ns() - t0;
}
// Its median over a stretch, in microseconds.
struct FixedWork {
  std::vector<uint64_t> ns;
  void take() { ns.push_back(fixed_work_ns()); }
  double median_us() {
    if (ns.empty()) return 0;
    std::sort(ns.begin(), ns.end());
    return static_cast<double>(ns[ns.size() / 2]) / 1e3;
  }
};

// A measured stretch of play, a frame each loop: each part's time and the counts, per frame drawn.
std::string per_frame_row(const std::string &what, const LoopCost::Sum &s) {
  const double n = static_cast<double>(std::max<uint64_t>(1, s.draws));
  auto ms = [&](uint64_t ns) { return static_cast<double>(ns) / 1e6 / n; };
  uint64_t parts = 0;
  for (int p = 0; p < LoopCost::kCount; ++p) parts += s.ns[static_cast<size_t>(p)];
  const uint64_t other = s.loop_ns > parts ? s.loop_ns - parts : 0;
  const uint64_t outside = s.loop_ns - std::min(s.loop_ns, s.ns[LoopCost::kBoard] + s.ns[LoopCost::kSelftest] +
                                                               s.ns[LoopCost::kWait] + s.ns[LoopCost::kAhead]);
  std::string r = what + ": " + std::to_string(s.draws) + " frames drawn of " + std::to_string(s.loops) +
                  " loops; per frame: board " + num(ms(s.ns[LoopCost::kBoard])) + " ms, OUTSIDE THE BOARD " +
                  num(ms(outside)) + " ms (";
  for (int p = 0; p < LoopCost::kCount; ++p) {
    const auto part = static_cast<LoopCost::Part>(p);
    if (part == LoopCost::kBoard || part == LoopCost::kSelftest || part == LoopCost::kWait || part == LoopCost::kAhead)
      continue;
    const uint64_t ns = s.ns[static_cast<size_t>(p)];
    const LoopCost::Counts &c = s.part_counts[static_cast<size_t>(p)];
    if (ns == 0 && c.calls == 0) continue;
    r += std::string(LoopCost::name(part)) + " " + num(ms(ns), 3);
    if (c.calls) r += " [" + num(static_cast<double>(c.calls) / n, 1) + " calls]";
    if (c.allocs)
      r += " [" + num(static_cast<double>(c.allocs) / n, 1) + " allocs" +
           (c.renderer_allocs ? ", " + num(static_cast<double>(c.renderer_allocs) / n, 1) + " in the renderer's calls"
                              : std::string()) +
           "]";
    r += ", ";
  }
  r += "the rest " + num(ms(other), 3) + "); heap allocations a frame in the board " +
       num(static_cast<double>(s.part_counts[LoopCost::kBoard].allocs) / n, 1) + ", run-ahead " +
       num(static_cast<double>(s.part_counts[LoopCost::kAhead].allocs) / n, 1) + ", the self-test's probes " +
       num(static_cast<double>(s.part_counts[LoopCost::kSelftest].allocs) / n, 1) + "; renderer calls " + num(static_cast<double>(s.all.calls) / n, 1) +
       " (most " + std::to_string(s.most_calls) + "), textures made " + std::to_string(s.all.made) + ", uploads " +
       num(static_cast<double>(s.all.uploads) / n, 2) + ", targets set " + num(static_cast<double>(s.all.targets) / n, 1) +
       ", heap allocations " + num(static_cast<double>(s.all.allocs) / n, 1) + " (most " + std::to_string(s.most_allocs) +
       ")";
  return r;
}

// A measured stretch by the wall clock: the share of a core the loop's thread and the whole process took.
std::string per_second_row(const std::string &what, const LoopCost::Sum &s, double wall, double process_cpu) {
  const double w = std::max(1e-6, wall);
  uint64_t board = s.ns[LoopCost::kBoard] + s.ns[LoopCost::kAhead];
  std::string r = what + ": " + num(wall, 1) + " s; the loop's thread " + num(static_cast<double>(s.loop_ns) / 1e9 / w * 100, 1) +
                  "% of a core (the board " + num(static_cast<double>(board) / 1e9 / w * 100, 1) + "%, waiting " +
                  num(static_cast<double>(s.ns[LoopCost::kWait]) / 1e9 / w * 100, 2) + "%), the whole process " +
                  num(process_cpu / w * 100, 1) + "%; " + num(static_cast<double>(s.loops) / w, 1) + " loops, " +
                  num(static_cast<double>(s.draws) / w, 1) + " pictures and " + num(static_cast<double>(s.frames) / w, 1) +
                  " board frames a second; renderer calls " + num(static_cast<double>(s.all.calls) / w, 0) + " a second";
  if (s.draws) {
    const uint64_t outside = s.loop_ns - std::min(s.loop_ns, board + s.ns[LoopCost::kSelftest] + s.ns[LoopCost::kWait]);
    r += ", outside the board " + num(static_cast<double>(outside) / 1e6 / static_cast<double>(s.draws), 3) +
         " ms a picture";
  }
  return r;
}

}  // namespace

static void light_frame_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first) {
  SelftestLog::Step step{"light-frame", false, "", ""};
  if (!options.game) {
    step.note = "no ROM set given";
    log.steps.push_back(step);
    return;
  }
  g_light = LightProbe{};
  std::string skipped;
  for (const int phase : {kLightIbaraPhase, kLightBlkPhase, kLightPinkPhase}) {
    const char *id = game_of(phase);
    std::error_code ec;
    Options o = options;
    std::filesystem::path art_from = first;
    if (phase != kLightIbaraPhase) {
      const char *roms = SDL_getenv("ROSEGARDEN_SELFTEST_ROMS");
      const std::filesystem::path zip = roms && *roms ? path_from_utf8(roms) / (std::string(game_by_id(id)->mame_set) + ".zip")
                                                      : std::filesystem::path();
      if (zip.empty() || !std::filesystem::is_regular_file(zip, ec)) {
        skipped += std::string(skipped.empty() ? "" : "; ") + id + " skipped: " +
                   (zip.empty() ? "ROSEGARDEN_SELFTEST_ROMS is not set" : "no " + path_to_utf8(zip.filename()));
        continue;
      }
      o.game.reset();
      o.play = id;
      o.roms = {{id, zip}};
      art_from = options.data / (phase == kLightBlkPhase ? "selftest-blk" : "selftest-pink");
    }
    const std::filesystem::path d = options.data / (std::string("selftest-light-frame-") + id);
    std::filesystem::remove_all(d, ec);
    std::filesystem::create_directories(game_dir(d, id) / "cache", ec);
    for (const auto &f : std::filesystem::directory_iterator(game_dir(art_from, id) / "cache", ec))
      std::filesystem::copy_file(f.path(), game_dir(d, id) / "cache" / f.path().filename(), ec);
    Settings s;
    s.first_run_done = true;  // and the gadgets full, the side panels' art: the defaults
    save_settings(d, s);
    o.selftest_phase = phase;
    o.log = &log;
    o.data = d;
    {
      App app(std::move(o));
      app.run();
    }
    if (!g_light.ran.count(phase)) g_light.check(std::string(id) + "'s start", false, "it did NOT reach its end");
  }
  std::string note;
  for (const std::string &c : g_light.checks) note += (note.empty() ? "" : "; ") + c;
  if (!skipped.empty()) note += "; " + skipped;
  step.ok = g_light.ok && g_light.ran.count(kLightIbaraPhase) > 0;
  step.note = note;
  log.steps.push_back(step);
}

namespace {
struct LightFrameSteps;
}  // namespace

template <>
void App::group_steps<LightFrameSteps>() {
  auto &S_ = st_->script;
  LightProbe &P = g_light;
  const int phase = opt_.selftest_phase;
  const std::string id = game_of(phase);
  const bool measure = measuring();
  shadow_in_test_ = true;  // the frames handed to the clip's board in the background counted with the rest, as a player's

  auto wait = [this](uint64_t n) { return [this, n] { return st_->stage_frames >= n; }; };
  auto run = [&S_](std::function<void()> f) {
    S_.push_back([f] {
      f();
      return true;
    });
  };
  auto key = [this](SDL_Scancode sc) {
    return [this, sc] {
      push_key(window_, sc, true);
      push_key(window_, sc, false);
      return true;
    };
  };
  auto window_event = [this](SDL_EventType type) {
    SDL_Event e{};
    e.type = type;
    e.window.timestamp = SDL_GetTicksNS();
    e.window.windowID = SDL_GetWindowID(window_);
    SDL_PushEvent(&e);
  };
  // Play: scenarios/long-play.toml's presses by the frame since play began (frame0), until `until` frames in.
  auto frame0 = std::make_shared<uint64_t>(0);
  auto play_to = [this, frame0](uint64_t until) {
    return [this, frame0, until] {
      if (mode_ != Mode::kGame || !machine_) return st_->stage_frames > 600;
      const uint64_t since = machine_->frame() + 1 - *frame0;
      for (size_t b = 0; b < static_cast<size_t>(ibara::Button::count); ++b) {
        const auto button = static_cast<ibara::Button>(b);
        input_.press(button, long_play_held(button, since));
      }
      return since >= until;
    };
  };
  auto since = [this, frame0] { return machine_ ? machine_->frame() + 1 - *frame0 : 0; };

  S_.push_back([this] {
    const bool done = art_.ok() || (art_job_.done() && !art_job_.running()) ||
                      SDL_GetTicksNS() - st_->started_ns > 150000000000ull;
    if (done) st_->waiting_for_art = false;
    return done;
  });
  S_.push_back([this] { return machine_ && machine_->frame() >= boot_hold_frame(); });
  run([this, &P, phase] {
    P.ran.insert(phase);
    ui_->open(Page::kTitle);
    ui_->set_selection(Page::kTitle, 0);
  });
  S_.push_back(wait(kSettle));
  S_.push_back(key(SDL_SCANCODE_RETURN));
  S_.push_back([this] { return mode_ == Mode::kGame || st_->stage_frames > 600; });
  run([this, frame0] { *frame0 = machine_ ? machine_->frame() + 1 : 0; });

  // The stretch counted, at 1920 x 1080 (the side art made for it first: it is made once, on a worker thread).
  S_.push_back(play_to(kCountFrom - 30));
  run([this] { screen_.finish_art(renderer_); });
  S_.push_back(play_to(kCountFrom));
  // The counted stretch, flat out (the self-test's loop runs a frame each turn), against the same paced below.
  struct Flat {
    double outside_ms = 0, board_ms = 0, fixed_us = 0;
    FixedWork fixed;
  };
  auto flat = std::make_shared<Flat>();
  run([this, flat] {
    flat->fixed.ns.reserve(kCountFrames + 16);
    cost_.start();
  });
  S_.push_back([flat, play = play_to(kCountFrom + kCountFrames)] {
    flat->fixed.take();
    return play();
  });
  run([this, &P, id, phase, flat] {
    cost_.stop();
    const LoopCost::Sum &s = cost_.sum();
    const double n = static_cast<double>(std::max<uint64_t>(1, s.draws));
    const double calls = static_cast<double>(s.all.calls) / n, uploads = static_cast<double>(s.all.uploads) / n,
                 allocs = static_cast<double>(s.all.allocs) / n;
    const double outside_allocs = static_cast<double>(allocs_outside(s)) / n;
    const double renderer_outside = static_cast<double>(renderer_allocs_outside(s)) / n;
    const std::string most_part = most_allocating_part(s, n);
    flat->outside_ms = outside_ms(s);
    flat->board_ms = static_cast<double>(s.ns[LoopCost::kBoard]) / 1e6 / n;
    flat->fixed_us = flat->fixed.median_us();
    const bool full = gadgets_.last_plan().shown() && settings_.gadget_layout == GadgetLayout::kFull &&
                      screen_.shown_art() != nullptr;
    const double most_calls = most_calls_mean(phase);
    const bool held = calls <= most_calls && s.most_calls <= kMostCallsOne && s.all.made <= kMostMadeInStretch &&
                      uploads <= kMostUploadsMean && allocs <= kMostAllocsMean && outside_allocs <= kMostAllocsOutside;
    P.check(id + " in play", full && s.draws + 10 >= kCountFrames && held,
            std::string(full ? "full gadgets and the side art shown" : "NOT full gadgets with the side art") + ", " +
                std::to_string(s.draws) + " frames drawn: renderer calls " + num(calls, 1) + " a frame (most " +
                std::to_string(s.most_calls) + "; limit " + num(most_calls, 0) + ", most " +
                std::to_string(kMostCallsOne) + "), textures made " + std::to_string(s.all.made) + " (limit " +
                std::to_string(kMostMadeInStretch) + "), uploads " + num(uploads) + " a frame (limit " +
                num(kMostUploadsMean, 1) + "), heap allocations outside the board " + num(outside_allocs, 2) +
                " a frame (limit " + num(kMostAllocsOutside, 0) + "; most in a part: " +
                (most_part.empty() ? std::string("none") : most_part) +
                (kRendererAllocs ? "; the renderer's own inside its calls left out: " + num(renderer_outside, 2)
                                 : std::string("; the renderer's counted as the program's")) +
                "), the board's own " +
                num(static_cast<double>(s.part_counts[LoopCost::kBoard].allocs) / n, 1) + ", all of the thread's " +
                num(allocs, 1) + " a frame (most " + std::to_string(s.most_allocs) + "; limit " +
                num(kMostAllocsMean, 0) + ")");
    std::ofstream(st_->out / ("light-frame-" + id + ".txt"), std::ios::app)
        << per_frame_row("1920 x 1080, filter off (the counted stretch)", s) << "\n";
  });

  // The screen kept (play_canvas.h) against the screen drawn whole, as every frame was drawn before: pixel for pixel,
  // for the same moment, beside the game on a wide screen, on a small one with the arcade filter, and on an upright one
  // (the gadgets as tiles above and below). And the board's picture as turned upright square by square against the
  // plain turn.
  auto compared = std::make_shared<std::array<int, 3>>();  // pictures compared, those that differed, upright ones that did
  auto first_diff = std::make_shared<std::string>();
  auto compare = [this, compared, first_diff](const std::string &where) {
    test_now_ = SDL_GetTicksNS();
    std::vector<uint8_t> kept, plain;
    int w = 0, h = 0, w2 = 0, h2 = 0;
    render();
    const bool a = read_canvas(kept, w, h);
    plain_play_ = true;
    render();
    const bool b = read_canvas(plain, w2, h2);
    plain_play_ = false;
    test_now_ = 0;
    ++(*compared)[0];
    size_t diff = 0, at = 0;
    if (a && b && w == w2 && h == h2 && kept.size() == plain.size() && !kept.empty()) {
      for (size_t i = 0; i < kept.size(); ++i)
        if (kept[i] != plain[i] && diff++ == 0) at = i;
    } else {
      diff = 1;
    }
    if (diff) {
      ++(*compared)[1];
      if (first_diff->empty()) {
        const size_t px = w > 0 ? at / 3 : 0;
        *first_diff = where + ": " + std::to_string(diff) + " bytes differ, the first at " +
                      std::to_string(w > 0 ? px % static_cast<size_t>(w) : 0) + "," +
                      std::to_string(w > 0 ? px / static_cast<size_t>(w) : 0);
      }
    }
    const std::vector<uint32_t> &src = ahead_shown_ ? ahead_.screen() : machine_->screen();
    constexpr int SW = ibara::Machine::kScreenWidth;
    bool same = upright_.size() == static_cast<size_t>(kGameWidth) * kGameHeight;
    for (int y = 0; same && y < kGameHeight; ++y)
      for (int x = 0; x < kGameWidth; ++x)
        same = same && upright_[static_cast<size_t>(y) * kGameWidth + x] == src[static_cast<size_t>(x) * SW + (SW - 1 - y)];
    if (!same) ++(*compared)[2];
  };
  struct Shape {
    int w, h;
    Filter f;
  };
  for (const Shape c : {Shape{1920, 1080, Filter::kOff}, Shape{1280, 800, Filter::kCrt}, Shape{1080, 1920, Filter::kOff}}) {
    auto at = std::make_shared<uint64_t>(0);
    run([this, c, at, since] {
      test_canvas_ = {c.w, c.h};
      settings_.filter = c.f;
      *at = since();
    });
    S_.push_back([this, at, since, play = play_to(~0ull)] {
      play();
      if (since() == *at + 10) screen_.finish_art(renderer_);
      return since() >= *at + 20;
    });
    for (int i = 0; i < 3; ++i) {
      S_.push_back([this, at, since, i, play = play_to(~0ull)] {
        play();
        return since() >= *at + 20 + 12 * static_cast<uint64_t>(i + 1);
      });
      run([compare, c] { compare(std::to_string(c.w) + " x " + std::to_string(c.h)); });
    }
  }
  run([this, &P, id, compared, first_diff] {
    test_canvas_ = {1920, 1080};
    settings_.filter = Filter::kOff;
    const std::array<int, 3> &n = *compared;
    P.check(id + " the same picture", n[0] == 9 && n[1] == 0 && n[2] == 0,
            std::to_string(n[0]) + " pictures of play (1920 x 1080, 1280 x 800 with the arcade filter, 1080 x 1920) drawn "
            "kept and drawn whole for the same moment: " +
                (n[1] == 0 ? std::string("each the same, pixel for pixel") : std::to_string(n[1]) + " DIFFERED (" + *first_diff + ")") +
                "; the board's picture turned upright " +
                (n[2] == 0 ? std::string("the same as the plain turn") : "DIFFERED from the plain turn " + std::to_string(n[2]) + " times") +
                "; the ground drawn " + std::to_string(play_canvas_.grounds()) + " times, " +
                std::to_string(play_canvas_.panels()) + " panels drawn in the start");
  });
  S_.push_back([this, play = play_to(~0ull)] {
    play();
    return st_->stage_frames >= 30;
  });

  if (measure) {
    // Each size, the filter off and on: the parts' times per frame.
    struct Case {
      int w, h;
      Filter f;
    };
    for (const Case c : {Case{1280, 800, Filter::kOff}, Case{1280, 800, Filter::kCrt}, Case{1920, 1080, Filter::kOff},
                         Case{1920, 1080, Filter::kCrt}, Case{3840, 2160, Filter::kOff}, Case{3840, 2160, Filter::kCrt}}) {
      auto at = std::make_shared<uint64_t>(0);
      run([this, c, at, since] {
        test_canvas_ = {c.w, c.h};
        settings_.filter = c.f;
        *at = since();
      });
      S_.push_back([this, at, since, play = play_to(~0ull)] {
        play();
        if (since() == *at + 20) screen_.finish_art(renderer_);
        return since() >= *at + 40;
      });
      run([this] { cost_.start(); });
      S_.push_back([this, at, since, play = play_to(~0ull)] {
        play();
        return since() >= *at + 40 + 240;
      });
      run([this, c, id] {
        cost_.stop();
        std::ofstream(st_->out / ("light-frame-" + id + ".txt"), std::ios::app)
            << per_frame_row(std::to_string(c.w) + " x " + std::to_string(c.h) + ", filter " +
                                 (c.f == Filter::kOff ? "off" : "CRT"),
                             cost_.sum())
            << "\n";
      });
    }
    run([this] {
      test_canvas_ = {1920, 1080};
      settings_.filter = Filter::kOff;
    });
  }

  // By the wall clock, the loop as a player's: paced by the system's clock with vertical sync, resting when idle. Each
  // measure starts once the switch to it has settled (a change of vertical sync may bring an event, and an event a
  // moment of drawing).
  auto wall0 = std::make_shared<std::pair<uint64_t, double>>(0, 0.0);
  auto as_player = [this](bool on) {
    st_->as_player = on;
    st_->idle_test = on;
    real_timing_ = on;
    last_tick_ns_ = SDL_GetTicksNS();
    SDL_SetRenderVSync(renderer_, on ? 1 : 0);
    st_->wait_t0 = SDL_GetTicksNS();
  };
  auto start_wall = [this, wall0] {
    cost_.start();
    *wall0 = {SDL_GetTicksNS(), process_cpu_seconds()};
  };
  auto wall_row = [this, wall0, id](const std::string &what) {
    cost_.stop();
    const double wall = static_cast<double>(SDL_GetTicksNS() - wall0->first) / 1e9;
    const double cpu = process_cpu_seconds() - wall0->second;
    std::ofstream(st_->out / ("light-frame-" + id + ".txt"), std::ios::app)
        << per_second_row(what, cost_.sum(), wall, cpu) << "\n";
  };
  auto for_seconds = [this, wall0](double seconds, std::function<bool()> each = nullptr) {
    return [this, wall0, seconds, each] {
      if (each) each();
      return SDL_GetTicksNS() - wall0->first >= static_cast<uint64_t>(seconds * 1e9);
    };
  };
  // A second of play (or of the menu) after the switch.
  auto settle_second = [this](std::function<bool()> each = nullptr) {
    return [this, each] {
      if (each) each();
      return SDL_GetTicksNS() - st_->wait_t0 >= 1'000'000'000ull;
    };
  };
  // The menus at rest: no redraw left from the last input, nothing easing. Each use waits at most `give_up` by the clock
  // from its first look (a count of loops would not do: a loop at rest lasts a quarter of a second, one drawing far less).
  auto at_rest = [this](uint64_t give_up = 10'000'000'000ull) {
    return [this, give_up, t0 = std::make_shared<uint64_t>(0)] {
      const uint64_t now = SDL_GetTicksNS();
      if (*t0 == 0) *t0 = now;
      return (now > redraw_until_ns_ + 300'000'000ull && !ui_->animating(ui_now())) || now - *t0 >= give_up;
    };
  };
  if (measure) {
    run([as_player] { as_player(true); });
    S_.push_back(settle_second(play_to(~0ull)));
    run(start_wall);
    S_.push_back(for_seconds(5, play_to(~0ull)));
    run([this, id, wall_row, as_player] {
      wall_row("play, 1920 x 1080, paced as a player's");
      std::ofstream(st_->out / ("light-frame-" + id + ".txt"), std::ios::app)
          << per_frame_row("  the same, per picture", cost_.sum()) << "\n";
      as_player(false);
    });
  }

  // A second and a half of play paced as a player's, by the system's clock: its waits sleep (SystemClock::wait_until),
  // and the loop turns about once a refresh, not round and round while it waits (counted: a loop that spun through the
  // last of each wait, or looked each millisecond, would turn ten times a frame or more; a 240 Hz display, four). Where
  // the waits ended against the moment asked is told.
  // Its cost outside the board is measured too, per picture, beside the counted stretch's flat out, with the fixed piece
  // of work timed in each (the goal's 1 ms is for play as a player plays it, paced).
  // A stretch the computer held back (the board behind the clock by more than a twentieth: its loops came late, so they
  // had no wait left to sleep) is measured again, three tries at most; the note names the tries before. A loop that
  // spins, or never sleeps, fails each try.
  auto paced_frame0 = std::make_shared<std::pair<uint64_t, uint64_t>>(0, 0);  // the board's frame, the loop's turns
  auto paced_fixed = std::make_shared<FixedWork>();
  auto paced_tries = std::make_shared<std::string>();
  auto paced_begin = [this, paced_frame0] {
    system_clock_.reset_wakes();
    *paced_frame0 = {machine_ ? machine_->frame() : 0, ui_frames_};
    st_->wait_t0 = SDL_GetTicksNS();
    cost_.start();
  };
  run([as_player, paced_fixed, paced_begin] {
    as_player(true);
    paced_fixed->ns.reserve(256);
    paced_begin();
  });
  S_.push_back([this, paced_fixed, paced_frame0, paced_tries, paced_begin, play = play_to(~0ull), tries = 1]() mutable {
    paced_fixed->take();
    play();
    if (SDL_GetTicksNS() - st_->wait_t0 < 1'500'000'000ull) return false;
    const SystemClock::Wakes w = system_clock_.wakes();
    const uint64_t frames = (machine_ ? machine_->frame() : 0) - paced_frame0->first;
    const uint64_t loops = ui_frames_ - paced_frame0->second;
    const bool held_back = static_cast<double>(frames) < 0.95 * 1.5 * board_rate();
    if (tries >= 3 || !held_back || (w.waits >= 30 && loops <= 5 * frames + 10)) return true;
    *paced_tries += "try " + std::to_string(tries) + ": " + std::to_string(frames) + " board frames, " +
                    std::to_string(loops) + " loops, " + std::to_string(w.waits) + " waits slept, held back; ";
    ++tries;
    paced_begin();
    return false;
  });
  run([this, &P, id, as_player, paced_frame0, paced_fixed, paced_tries, flat] {
    cost_.stop();
    const LoopCost::Sum &cs = cost_.sum();
    const double paced_out = outside_ms(cs);
    const double paced_board = static_cast<double>(cs.ns[LoopCost::kBoard]) / 1e6 / static_cast<double>(std::max<uint64_t>(1, cs.draws));
    const double paced_fixed_us = paced_fixed->median_us();
    std::ofstream(st_->out / ("light-frame-" + id + ".txt"), std::ios::app)
        << per_frame_row("1920 x 1080, paced by the system's clock, 1.5 s", cs) << "\n";
    P.check(id + " paced cost", true,
            "outside the board " + num(paced_out, 3) + " ms a picture paced, " + num(flat->outside_ms, 3) +
                " ms flat out; the board " + num(paced_board, 2) + " ms a frame paced, " + num(flat->board_ms, 2) +
                " flat out; a fixed piece of work " + num(paced_fixed_us, 1) + " us paced, " + num(flat->fixed_us, 1) +
                " flat out (times of this computer, told, not held: the counts above are)");
    const SystemClock::Wakes w = system_clock_.wakes();
    const uint64_t frames = (machine_ ? machine_->frame() : 0) - paced_frame0->first;
    const uint64_t loops = ui_frames_ - paced_frame0->second;
    as_player(false);
    const double waits = static_cast<double>(std::max<uint64_t>(1, w.waits)), late = static_cast<double>(std::max<uint64_t>(1, w.late));
    const uint64_t early_waits = w.waits - w.late;
    P.check(id + " paced", w.waits >= 30 && frames >= 45 && loops <= 5 * frames + 10,
            *paced_tries + std::to_string(frames) + " board frames in 1.5 s paced by the system's clock, in " + std::to_string(loops) +
                " loops (at most five a frame, and 10), " + std::to_string(w.waits) + " waits slept (at least 30): " +
                std::to_string(early_waits) + " ended early, by " +
                num(early_waits ? static_cast<double>(w.early_ns) / 1e3 / static_cast<double>(early_waits) : 0, 0) +
                " us on average (" + num(static_cast<double>(w.early_ns) / 1e3 / waits, 0) + " over all waits); " +
                std::to_string(w.late) + " woke past the moment, by " +
                num(w.late ? static_cast<double>(w.late_ns) / 1e3 / late : 0, 0) + " us on average, " +
                num(static_cast<double>(w.late_most) / 1e3, 0) + " us at most");
  });

  // The system clock's wait against SDL_DelayPrecise (what it waited with before), on this thread, turn about, so that
  // whatever else the computer does weighs on both alike: 2 x kWaitPairs waits of 4 to 11 ms. Neither wakes past the
  // moment by more than the pacer allows (1 ms) more often than the other does, give or take what chance gives (twice the
  // square root of the two counts' sum, at least 4); and it reads
  // the controls no earlier on average (by more than 0.15 ms) than the moment, or than SDL_DelayPrecise where it is the
  // earlier. Once, in Ibara's start: it is the clock, not the game.
  if (phase == kLightIbaraPhase) {
    run([this, &P] {
      constexpr int kWaitPairs = 90;
      const int least_slack = std::max(2, kWaitPairs / 20);
      struct Side {
        int over = 0;  // woke more than 1 ms past the moment
        double sum_ms = 0, most_ms = 0;
      } now_side, old_side;
      auto note = [](Side &d, uint64_t t, uint64_t woke) {
        const double off = (static_cast<double>(woke) - static_cast<double>(t)) / 1e6;
        d.sum_ms += off;
        d.most_ms = std::max(d.most_ms, off);
        if (off > 1.0) ++d.over;
      };
      for (int i = 0; i < kWaitPairs; ++i) {
        const uint64_t span = 4'000'000 + static_cast<uint64_t>(i % 8) * 1'000'000 + static_cast<uint64_t>(i % 3) * 333'333;
        for (int which = 0; which < 2; ++which) {
          const bool ours = (which == 0) == (i % 2 == 0);
          const uint64_t t = SDL_GetTicksNS() + span;
          if (ours) {
            system_clock_.wait_until(t);
            note(now_side, t, SDL_GetTicksNS());
          } else {
            SDL_DelayPrecise(t - SDL_GetTicksNS());
            note(old_side, t, SDL_GetTicksNS());
          }
        }
      }
      const double mean_now = now_side.sum_ms / kWaitPairs, mean_old = old_side.sum_ms / kWaitPairs;
      // A computer too busy for SDL_DelayPrecise itself to keep 1 ms (late by more in a quarter of its waits) tells
      // nothing of the clock: the two are then told, not held (the step's limits are counts, so a busy PC cannot fail
      // it). Reading the controls early is held always: against the moment, or against SDL_DelayPrecise where it woke
      // early itself (where it woke late, as on a busy computer, waking on time is not reading early).
      const bool busy = old_side.over > kWaitPairs / 4;
      // Two counts of late wakes differ by chance about as much as the square root of their sum (18 and 29 of 90 on a
      // gate run with every group at once, SDL_DelayPrecise itself late in a fifth); the slack is twice that, at least
      // least_slack: so on a quiet computer (a few late each) it stays 4, and a wait_until late more often still fails.
      const int noise = static_cast<int>(std::ceil(2.0 * std::sqrt(static_cast<double>(now_side.over + old_side.over))));
      const int slack = std::max(least_slack, noise);
      const bool ok =
          (busy || now_side.over <= old_side.over + slack) && mean_now >= std::min(mean_old, 0.0) - 0.15;
      P.check(busy ? "the system's clock (this computer too busy to hold its lateness)" : "the system's clock", ok,
              std::to_string(kWaitPairs) + " waits each, turn about: wait_until woke " + num(mean_now * 1000, 0) +
                  " us from the moment on average (" + num(now_side.most_ms * 1000, 0) + " us late at most, " +
                  std::to_string(now_side.over) + " more than 1 ms late), SDL_DelayPrecise " + num(mean_old * 1000, 0) +
                  " us (" + num(old_side.most_ms * 1000, 0) + " at most, " + std::to_string(old_side.over) +
                  " more than 1 ms late); held: no more over 1 ms than it, give or take " + std::to_string(slack) +
                  ", and not earlier on average than the moment, or than it where it wakes early, by more than 150 us");
    });
  }

  // The window hidden in play: the board plays on, nothing is drawn; shown again, drawn at once.
  auto counts = std::make_shared<std::array<uint64_t, 4>>();  // draws, frames, then again
  run([this, window_event, counts, measure, as_player] {
    st_->window_events = true;
    window_event(SDL_EVENT_WINDOW_MINIMIZED);
    if (measure) as_player(true);
    (*counts)[0] = draws_;
    (*counts)[1] = machine_ ? machine_->frame() : 0;
  });
  if (measure) {
    S_.push_back(settle_second(play_to(~0ull)));
    run(start_wall);
    S_.push_back(for_seconds(5, play_to(~0ull)));
  } else {
    S_.push_back([this, play = play_to(~0ull)] {
      play();
      return st_->stage_frames >= 120;
    });
  }
  run([this, &P, id, window_event, counts, measure, wall_row, as_player] {
    if (measure) {
      wall_row("play with the window hidden (minimised), paced as a player's");
      as_player(false);
    }
    const uint64_t drawn = draws_ - (*counts)[0], frames = (machine_ ? machine_->frame() : 0) - (*counts)[1];
    P.check(id + " hidden", drawn == 0 && frames >= 100 && mode_ == Mode::kGame,
            "the window minimised in play: " + std::to_string(drawn) + " pictures drawn while the board ran " +
                std::to_string(frames) + " frames");
    window_event(SDL_EVENT_WINDOW_RESTORED);
    (*counts)[2] = draws_;
  });
  S_.push_back(wait(1));
  run([this, &P, id, counts] {
    const uint64_t drawn = draws_ - (*counts)[2];
    P.check(id + " shown again", drawn >= 1, std::to_string(drawn) + " pictures drawn in the loop after it was restored");
    st_->window_events = false;
  });

  // The pause menu at rest: nothing drawn, the board still; a key answered at once.
  S_.push_back(key(SDL_SCANCODE_ESCAPE));
  S_.push_back([this] { return (mode_ == Mode::kMenu && ui_->page() == Page::kPause) || st_->stage_frames > 60; });
  run([this] {
    st_->idle_test = true;
    poke();
  });
  S_.push_back(at_rest());
  auto sel0 = std::make_shared<int>(0);
  if (measure) {
    run([as_player] { as_player(true); });
    S_.push_back(settle_second());
    S_.push_back(at_rest());
    run(start_wall);
    S_.push_back(for_seconds(5));
    run([wall_row, as_player, this] {
      wall_row("the pause menu at rest, as a player's");
      as_player(false);
      st_->idle_test = true;
    });
    S_.push_back(at_rest());
  }
  // Two seconds at rest, counted. What woke the loop is noted (the events read, why each picture was drawn): a stretch
  // woken by events from outside (the computer's own devices or system; the test sends none meanwhile) is told and
  // counted again, up to three times; one woken by nothing from outside fails at once.
  struct Rest {
    bool on = false;
    int tries = 0;
    uint64_t since = 0, t0 = 0, draws0 = 0, frame0 = 0, loops0 = 0;
    uint64_t drawn = 0, frames = 0, loops = 0;
    std::string woke;  // what woke the loop in each stretch told
  };
  auto rest = std::make_shared<Rest>();
  auto wakes = [this] {
    static const char *const kWhy[] = {"not resting", "play, a restart or a screenshot", "an input or a change lately",
                                       "a note", "the live game on the page", "the page moving"};
    std::string s;
    for (const auto &[type, n] : st_->events_seen) {
      char b[48];
      std::snprintf(b, sizeof b, "%sevent 0x%x x%llu", s.empty() ? "" : ", ", static_cast<unsigned>(type),
                    static_cast<unsigned long long>(n));
      s += b;
    }
    if (s.empty()) s = "no event";
    for (const auto &[why, n] : st_->draws_why)
      s += std::string("; drawn for ") + (why >= 0 && why < 6 ? kWhy[why] : "?") + " x" + std::to_string(n);
    return s;
  };
  run([rest] { rest->since = SDL_GetTicksNS(); });
  S_.push_back([this, rest, wakes] {
    const uint64_t now = SDL_GetTicksNS();
    if (!rest->on) {
      if ((now <= redraw_until_ns_ + 300'000'000ull || ui_->animating(ui_now())) && now - rest->since < 10'000'000'000ull)
        return false;
      rest->on = true;
      rest->t0 = now;
      rest->draws0 = draws_;
      rest->frame0 = machine_ ? machine_->frame() : 0;
      rest->loops0 = ui_frames_;
      st_->events_seen.clear();
      st_->draws_why.clear();
      st_->note_wakes = true;
      return false;
    }
    if (now - rest->t0 < 2'000'000'000ull) return false;
    st_->note_wakes = false;
    rest->drawn = draws_ - rest->draws0;
    rest->frames = (machine_ ? machine_->frame() : 0) - rest->frame0;
    rest->loops = ui_frames_ - rest->loops0;
    // The loop rests a quarter of a second at a time (wait_idle): 8 loops in 2 s, a few more for the stage's own.
    const bool rested = rest->drawn <= 2 && rest->frames == 0 && rest->loops <= 20;
    rest->woke += "; stretch " + std::to_string(rest->tries + 1) + ": " + std::to_string(rest->drawn) + " drawn, " +
                  std::to_string(rest->loops) + " loops, " + wakes();
    if (!rested && !st_->events_seen.empty() && rest->tries < 2) {
      ++rest->tries;
      rest->on = false;
      rest->since = now;
      return false;
    }
    return true;
  });
  run([this, &P, id, counts, sel0, key, rest] {
    const uint64_t drawn = rest->drawn, frames = rest->frames, loops = rest->loops;
    P.check(id + " paused", drawn <= 2 && frames == 0 && loops <= 20 && ui_->page() == Page::kPause,
            std::to_string(drawn) + " pictures drawn in 2 s on the pause menu at rest (at most 2), " +
                std::to_string(loops) + " loops (at most 20: the loop rests), the board ran " + std::to_string(frames) +
                " frames (" + std::to_string(rest->tries + 1) + " stretch(es) counted" + rest->woke + ")");
    *sel0 = ui_->selection(Page::kPause);
    (*counts)[2] = draws_;
    key(SDL_SCANCODE_DOWN)();
  });
  S_.push_back(wait(1));
  run([this, &P, id, counts, sel0] {
    const int n = ui_->entries(Page::kPause);
    const bool moved = n > 0 && ui_->selection(Page::kPause) == (*sel0 + 1) % n;
    P.check(id + " answers", moved && draws_ > (*counts)[2],
            std::string(moved ? "Down moved the selection" : "Down did NOT move the selection") + " and " +
                std::to_string(draws_ - (*counts)[2]) + " pictures were drawn in the loop after");
    st_->idle_test = false;
  });

  if (measure) {
    // The title menu at rest, the board waiting behind it where it takes a coin.
    run([this] { ui_->actions.push_back(Action::kQuitToMenu); });
    S_.push_back([this] { return (mode_ == Mode::kMenu && ui_->page() == Page::kTitle) || st_->stage_frames > 600; });
    run([this] {
      st_->idle_test = true;
      poke();
    });
    // The board booted behind it to where it waits, the menu at rest; at most a minute by the clock.
    S_.push_back([this, rested = at_rest(60'000'000'000ull), t0 = std::make_shared<uint64_t>(0)] {
      const uint64_t now = SDL_GetTicksNS();
      if (*t0 == 0) *t0 = now;
      return (rested() && machine_ && machine_->frame() >= boot_hold_frame()) || now - *t0 >= 60'000'000'000ull;
    });
    run([as_player] { as_player(true); });
    S_.push_back(settle_second());
    S_.push_back(at_rest());
    run(start_wall);
    S_.push_back(for_seconds(5));
    run([wall_row, as_player] {
      wall_row("the title menu at rest, as a player's");
      as_player(false);
    });
  }
  run([this] { quit_ = true; });
}

namespace {

[[maybe_unused]] const bool kGroupSteps = selftest_steps([](int p) { return p >= kLightIbaraPhase && p <= kLightPinkPhase; },
                                                         &App::group_steps<LightFrameSteps>);
[[maybe_unused]] const bool kGroup = selftest_group("light-frame", 395, [](SelftestRun &r) {
  light_frame_selftests(r.log, r.options, r.art);
});

}  // namespace

}  // namespace rg
