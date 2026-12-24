// The CPU engines' self-test (runner/recomp/machine_engine.h; findings.md, "The games on the recompiler"), two groups:
//
// `engine-same`: no start of the program, the machine alone, as the program runs it. For each game whose set is at
//   hand (Ibara's is the self-test's; the others' zips are looked for in ROSEGARDEN_SELFTEST_ROMS), a credit from power-on
//   with scenarios/long-play.toml's presses (the coin at 1500, as the scenarios' coin) to 3,000 frames after its coin,
//   in the cache timing players play with, on the interpreter and on the recompiler side by side (a thread each, the
//   three games at once). Every frame's work RAM, picture and sound are the same on both (their CRCs), and so is the
//   score the game keeps at the end (as the gadgets read it: it must be above 0, so the credit was played). At the
//   credit's middle each engine saves a state; once both are at the end, each loads the state the other saved and plays
//   the second half again: every frame the same as before. A picture: each game's last frame, interpreter then
//   recompiler.
//   Then, on the group's own thread, `engine-two-boards` (findings.md, "Two boards on one thread"): Ibara on the
//   recompiler alone from power-on (the credit's presses, the coin at 1500), saving a state at kTwoStart and one at
//   kTwoState, to kTwoFrames; then three boards of the same game on that one thread, each starting from the first
//   state, in turns: A runs, B is made, both run, C is made, B loads the alone board's second state (its code
//   forgotten: ExecMemory::reset) between turns, and the three go on in turns to kTwoFrames. Every frame of each (work
//   RAM, picture, sound) is the alone board's at that frame. Without the MAP_JIT correction in exec_memory.cpp this
//   step stops the program with SIGBUS on an Apple Silicon Mac.
// `engine-fallback`: three starts of the program. (1) executable memory refused by the recompiler's test switch
//   (ibara::recomp::refuse_exec_memory): the board runs on the interpreter, a credit begun with the same presses plays
//   (the board's frames go on, the picture changes, the game counts a score), and System > About, reached from the
//   pause menu, says the system gave no executable memory; (2) the same start without the switch: the recompiler, and
//   About says so; (3) settings.toml with cpu_engine = "interpreter": the interpreter, and About says it was asked
//   for. The switch alone makes the difference between (1) and (2).
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <functional>
#include <future>
#include <memory>
#include <string>
#include <vector>

#include "app.h"
#include "crc32.h"
#include "gadgets.h"
#include "ink_log.h"
#include "machine_engine.h"
#include "png.h"
#include "selftest_groups.h"
#include "selftest_state.h"
#include "selftest_util.h"
#include "utf8.h"

namespace rg {
namespace {

using namespace selftest;

constexpr uint64_t kCoinAt = 1500;           // the scenarios' coin
constexpr uint64_t kCredit = 3000;           // frames of the credit from it
constexpr uint64_t kMiddle = kCoinAt + kCredit / 2;
constexpr uint64_t kEnd = kCoinAt + kCredit;
constexpr uint64_t kFallbackPlay = 600;      // board frames the fallback's credit is played from its coin
constexpr int kSettle = 48;                  // loops for a page's motion to settle before its picture
constexpr uint64_t kTwoStart = kCoinAt - 100;  // engine-two-boards: the frame its boards start from (a state)
constexpr uint64_t kTwoFrames = kTwoStart + 600;  // and the frame they run to (the coin at kCoinAt, as the credits')
constexpr uint64_t kTwoState = kTwoStart + 300;   // the alone board's state B loads
constexpr uint64_t kTwoLoadAt = kTwoStart + 225;  // B's frame when it loads it (so it skips to kTwoState)
constexpr uint64_t kTwoTurn = 75;                 // frames a turn

// One frame as the step compares it.
struct Seen {
  uint32_t ram = 0, picture = 0, sound = 0;
  bool operator==(const Seen &) const = default;
};

// One engine's run of one game's credit.
struct Run {
  std::unique_ptr<ibara::Machine> machine;
  bool recomp = false;
  std::string engine;           // the engine that ran it, by its own name
  std::vector<Seen> frames;     // frame 1 first
  std::vector<Seen> again;      // the second half again, from the other engine's state (kMiddle + 1 first)
  std::vector<uint8_t> middle;  // the state saved at kMiddle
  uint32_t score = 0, score_again = 0;
  std::vector<uint32_t> last_picture;
  double seconds = 0, seconds_again = 0;
  std::string problem;
};

// What the game's own memory says of the credit (gadgets.h).
uint32_t score_of(const ibara::Machine &m, const std::string &game_id) {
  return read_play(m, gadget_memory(game_id)).score;
}

// Frames to `last` with the credit's presses, each frame's CRCs kept in `out`.
void play(ibara::Machine &m, uint64_t last, std::vector<Seen> &out) {
  std::vector<int16_t> sound;
  while (m.frame() < last) {
    const uint64_t f = m.frame() + 1;
    for (size_t b = 0; b < static_cast<size_t>(ibara::Button::count); ++b) {
      const auto button = static_cast<ibara::Button>(b);
      m.set_button(button, f >= kCoinAt && long_play_held(button, f - kCoinAt));
    }
    m.run_frame();
    sound.clear();
    m.take_sound(sound);
    out.push_back({m.ram_crc(), m.picture_crc(), ibara::crc32(0, sound.data(), sound.size() * sizeof(int16_t))});
  }
}

double since(std::chrono::steady_clock::time_point t) {
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count();
}

// The first frame (1-based, from `first`) where two runs differ, and in what; empty when they do not.
std::string differ(const std::vector<Seen> &a, const std::vector<Seen> &b, uint64_t first) {
  if (a.size() != b.size()) return "frames run " + std::to_string(a.size()) + " and " + std::to_string(b.size());
  for (size_t i = 0; i < a.size(); ++i) {
    if (a[i] == b[i]) continue;
    std::string what;
    if (a[i].ram != b[i].ram) what += "work RAM";
    if (a[i].picture != b[i].picture) what += std::string(what.empty() ? "" : ", ") + "picture";
    if (a[i].sound != b[i].sound) what += std::string(what.empty() ? "" : ", ") + "sound";
    return "frame " + std::to_string(first + i) + " (" + what + ")";
  }
  return {};
}

struct GameRuns {
  const GameDesc *game = nullptr;
  std::string problem;  // the set could not be read
  Run runs[2];          // the interpreter's, the recompiler's
};

// The game's set read into the machine's ROMs; false, with why in `problem`, when it cannot be.
bool read_roms(const GameDesc *game, const std::filesystem::path &set, ibara::Roms &roms, std::string &problem) {
  RomSetResult r = read_rom_set(set, game);
  if (!r.problems.empty()) {
    problem = "its set could not be read: " + describe(r.problems);
    return false;
  }
  const ibara::Game *machine_game = ibara::find_game(game->mame_set);
  if (!machine_game) {
    problem = "the machine does not know it";
    return false;
  }
  try {
    roms = ibara::Roms::from_files(std::move(r.files.data[0]), std::move(r.files.data[1]), std::move(r.files.data[2]),
                                   r.files.data[3], *machine_game);
  } catch (const ibara::RomError &e) {
    problem = e.what();
    return false;
  }
  return true;
}

void same_game(GameRuns &g, const std::filesystem::path &set) {
  ibara::Roms roms;
  if (!read_roms(g.game, set, roms, g.problem)) return;
  const ibara::RtcTime clock = {2026, 12, 18, 6, 12, 0, 0};  // the self-test's, so a run repeats
  for (int e = 0; e < 2; ++e) {
    Run &run = g.runs[e];
    run.recomp = e == 1;
    run.machine = std::make_unique<ibara::Machine>(e == 0 ? roms : std::move(roms), clock);
    run.machine->set_sound_recording(true);
    run.machine->set_cpu_timing(ibara::Machine::CpuTiming::cache);
    if (run.recomp && !ibara::recomp::use_recompiler(*run.machine))
      run.problem = "the recompiler was refused executable memory";
    run.engine = run.machine->cpu_engine_name();
  }
  // Both credits side by side, each saving a state at its middle.
  auto straight = [&g](Run &run) {
    const auto t = std::chrono::steady_clock::now();
    play(*run.machine, kMiddle, run.frames);
    run.middle = run.machine->save_state();
    play(*run.machine, kEnd, run.frames);
    run.seconds = since(t);
    run.score = score_of(*run.machine, g.game->id);
    run.last_picture = run.machine->screen();
  };
  {
    auto other = std::async(std::launch::async, straight, std::ref(g.runs[1]));
    straight(g.runs[0]);
    other.get();
  }
  // Then each from the other's state, the second half again.
  auto crossed = [&g](Run &run, const std::vector<uint8_t> &state) {
    const auto t = std::chrono::steady_clock::now();
    try {
      run.machine->load_state(state);
    } catch (const ibara::StateError &e) {
      run.problem = std::string("the other engine's state would not load: ") + e.what();
      return;
    }
    play(*run.machine, kEnd, run.again);
    run.seconds_again = since(t);
    run.score_again = score_of(*run.machine, g.game->id);
  };
  {
    auto other = std::async(std::launch::async, crossed, std::ref(g.runs[1]), std::cref(g.runs[0].middle));
    crossed(g.runs[0], g.runs[1].middle);
    other.get();
  }
  for (Run &run : g.runs) run.machine.reset();  // a game's boards go as soon as they are done
}

// The fallback's three starts, as they saw them.
struct FallbackStart {
  bool ran = false;
  CpuEngineUse use = CpuEngineUse::kNone;
  std::string machine_engine;  // the board's, by its own name
  bool about_page = false, about_says = false, about_other = false, picture = false;
  // The refused start's credit.
  uint64_t coin_frame = 0, end_frame = 0;
  bool picture_moved = false, ram_moved = false;
  uint32_t score = 0;
  std::string note;
};
struct Fallback {
  FallbackStart starts[3];  // refused, auto, chosen
  int now = 0;
};
Fallback g_fallback;

constexpr int kEngineRefusedPhase = 51, kEngineAutoPhase = 52, kEngineChosenPhase = 53;

const char *use_name(CpuEngineUse u) {
  switch (u) {
    case CpuEngineUse::kRecompiler: return "the recompiler";
    case CpuEngineUse::kInterpreterChosen: return "the interpreter, as settings.toml asks";
    case CpuEngineUse::kInterpreterNoMemory: return "the interpreter, for want of executable memory";
    default: return "nothing";
  }
}

// engine-two-boards (the head of this file): boards of one game on the recompiler, in turns on one thread.
struct TwoBoard {
  const char *name;
  std::unique_ptr<ibara::Machine> machine;
  std::vector<Seen> seen;  // each frame it ran from kTwoStart, in order
  bool loaded = false;     // the alone board's state loaded at kTwoLoadAt (frames kTwoLoadAt + 1 to kTwoState skipped)
};

void engine_two_boards(SelftestLog &log, const Options &options) {
  SelftestLog::Step step{"engine-two-boards", false, "", ""};
  ibara::Roms roms;
  std::string problem;
  if (!options.game) {
    step.note = "no ROM set given";
  } else if (!read_roms(&default_game(), *options.game, roms, problem)) {
    step.note = std::string(default_game().title_en) + ": " + problem;
  }
  if (!step.note.empty()) {
    log.steps.push_back(step);
    return;
  }
  const auto started = std::chrono::steady_clock::now();
  std::string wrong;
  auto add = [&wrong](const std::string &s) { wrong += (wrong.empty() ? "" : "; ") + s; };
  auto make = [&](const char *name) {
    auto m = std::make_unique<ibara::Machine>(roms, ibara::RtcTime{2026, 12, 18, 6, 12, 0, 0});
    m->set_sound_recording(true);
    m->set_cpu_timing(ibara::Machine::CpuTiming::cache);
    if (!ibara::recomp::use_recompiler(*m)) add(std::string("board ") + name + ": the recompiler was refused");
    if (std::string(m->cpu_engine_name()) != "recompiler")
      add(std::string("board ") + name + " runs on the " + m->cpu_engine_name());
    return m;
  };
  // Alone: from power-on, the state the boards start from, then the frames every board must show (frame kTwoStart + 1
  // first) and the state B loads.
  std::vector<Seen> boot, alone;
  std::vector<uint8_t> start, state;
  {
    auto m = make("alone");
    play(*m, kTwoStart, boot);
    start = m->save_state();
    play(*m, kTwoState, alone);
    state = m->save_state();
    play(*m, kTwoFrames, alone);
  }
  const double alone_s = since(started);
  // Then in turns on this thread. Each board made, and each board's code forgotten (a state loaded), while the
  // others' code is there to run on.
  TwoBoard boards[3] = {{"A"}, {"B"}, {"C"}};
  TwoBoard &a = boards[0], &b = boards[1], &c = boards[2];
  auto load = [&](TwoBoard &x, const std::vector<uint8_t> &s, uint64_t frame) {
    try {
      x.machine->load_state(s);
    } catch (const ibara::StateError &e) {
      add(std::string("a state would not load into ") + x.name + ": " + e.what());
      return false;
    }
    if (x.machine->frame() != frame)
      add(std::string(x.name) + " is at frame " + std::to_string(x.machine->frame()) + " after a state, not " +
          std::to_string(frame));
    return true;
  };
  auto turn = [](TwoBoard &x, uint64_t to) {
    if (x.machine) play(*x.machine, std::min(to, kTwoFrames), x.seen);
  };
  const auto turns_started = std::chrono::steady_clock::now();
  a.machine = make("A");
  load(a, start, kTwoStart);
  turn(a, kTwoStart + 100);
  b.machine = make("B");  // a second board's memory made: A's code must still run
  turn(a, kTwoStart + 150);
  load(b, start, kTwoStart);
  turn(b, kTwoStart + 150);
  c.machine = make("C");  // a third, both others having run: theirs must still run
  turn(a, kTwoLoadAt);
  turn(b, kTwoLoadAt);
  load(c, start, kTwoStart);
  turn(c, kTwoStart + kTwoTurn);
  b.loaded = load(b, state, kTwoState);  // B's code forgotten: A's and C's must still run
  for (bool more = true; more;) {
    for (TwoBoard *x : {&a, &c, &b}) turn(*x, x->machine->frame() + kTwoTurn);
    more = false;
    for (const TwoBoard &x : boards) more = more || x.machine->frame() < kTwoFrames;
  }
  const double turns_s = since(turns_started);
  // Each the same as alone.
  constexpr uint64_t kRun = kTwoFrames - kTwoStart, kSkipFrom = kTwoLoadAt - kTwoStart, kSkipTo = kTwoState - kTwoStart;
  auto part = [](const std::vector<Seen> &v, uint64_t from, uint64_t to) {  // v[from, to), within what ran
    from = std::min<uint64_t>(from, v.size());
    to = std::min<uint64_t>(to, v.size());
    return std::vector<Seen>(v.begin() + static_cast<std::ptrdiff_t>(from), v.begin() + static_cast<std::ptrdiff_t>(to));
  };
  if (alone.size() != kRun) add("the alone board ran " + std::to_string(alone.size()) + " frames, not " + std::to_string(kRun));
  size_t pictures = 0, sounds = 0;  // frames whose picture, or sound, is not the frame before's
  for (size_t i = 1; i < alone.size(); ++i) {
    pictures += alone[i].picture != alone[i - 1].picture;
    sounds += alone[i].sound != alone[i - 1].sound;
  }
  if (pictures < kRun / 4) add("the alone board's picture changed at only " + std::to_string(pictures) + " frames");
  for (const TwoBoard &x : boards) {
    std::string d;
    if (!x.loaded) {
      d = differ(alone, x.seen, kTwoStart + 1);
    } else {
      const uint64_t want = kSkipFrom + (kRun - kSkipTo);
      if (x.seen.size() != want) d = "frames run " + std::to_string(x.seen.size()) + ", not " + std::to_string(want);
      if (d.empty()) d = differ(part(alone, 0, kSkipFrom), part(x.seen, 0, kSkipFrom), kTwoStart + 1);
      if (d.empty()) d = differ(part(alone, kSkipTo, kRun), part(x.seen, kSkipFrom, x.seen.size()), kTwoState + 1);
    }
    if (!d.empty()) add(std::string("board ") + x.name + " parts from the alone board at " + d);
  }
  char took[200];
  std::snprintf(took, sizeof took, "; the alone board %.1f s, the three in turns %.1f s", alone_s, turns_s);
  auto f = [](uint64_t n) { return std::to_string(n); };
  step.ok = wrong.empty();
  step.note = std::string(default_game().title_en) + ", the recompiler, cache timing: " +
              (wrong.empty() ? "" : "DIFFERENT: " + wrong + ". ") + "alone from power-on, a state at frame " +
              f(kTwoStart) + ", then frames " + f(kTwoStart + 1) + "-" + f(kTwoFrames) + " (the coin at " + f(kCoinAt) +
              "; the picture changed at " + f(pictures) + " of them, the sound at " + f(sounds) +
              "); on one thread, each board from that state: A to " + f(kTwoStart + 100) + ", B made, A to " +
              f(kTwoStart + 150) + ", B to " + f(kTwoStart + 150) + ", C made, A and B to " + f(kTwoLoadAt) + ", C to " +
              f(kTwoStart + kTwoTurn) + ", B loaded the alone board's state of frame " + f(kTwoState) +
              ", then the three in turns of " + f(kTwoTurn) + " frames to " + f(kTwoFrames) +
              (wrong.empty() ? ": every frame of each (work RAM, picture, sound) the alone board's" : "") + took;
  log.steps.push_back(step);
}

}  // namespace

void engine_same_selftests(SelftestLog &log, const Options &options) {
  SelftestLog::Step step{"engine-same", false, "", ""};
  if (!options.game) {
    step.note = "no ROM set given";
    log.steps.push_back(step);
    return;
  }
  std::error_code ec;
  const char *roms = SDL_getenv("ROSEGARDEN_SELFTEST_ROMS");
  std::vector<std::unique_ptr<GameRuns>> games_run;
  std::vector<std::filesystem::path> sets;
  std::string skipped;
  for (const GameDesc &g : games()) {
    const bool given = &g == &default_game();
    const std::filesystem::path set = given ? *options.game
                                      : roms && *roms ? path_from_utf8(roms) / (std::string(g.mame_set) + ".zip")
                                                      : std::filesystem::path();
    if (!g.playable) continue;
    if (set.empty() || (!given && !std::filesystem::is_regular_file(set, ec))) {
      skipped += std::string(skipped.empty() ? "" : ", ") + g.title_en;
      continue;
    }
    auto r = std::make_unique<GameRuns>();
    r->game = &g;
    games_run.push_back(std::move(r));
    sets.push_back(set);
  }
  // The games side by side, each its two engines side by side.
  const auto started = std::chrono::steady_clock::now();
  {
    std::vector<std::future<void>> all;
    for (size_t i = 0; i < games_run.size(); ++i)
      all.push_back(std::async(std::launch::async, same_game, std::ref(*games_run[i]), sets[i]));
    for (auto &f : all) f.get();
  }
  const double took = since(started);

  bool ok = !games_run.empty();
  std::string note;
  std::vector<uint32_t> sheet;  // each game's last pictures, upright, side by side
  constexpr int kW = ibara::Machine::kScreenHeight, kH = ibara::Machine::kScreenWidth, kGap = 8;
  const int sheet_w = static_cast<int>(games_run.size()) * (2 * kW + kGap) + kGap * static_cast<int>(games_run.size());
  sheet.assign(static_cast<size_t>(std::max(1, sheet_w)) * kH, 0x101018);
  int x0 = 0;
  for (const auto &gp : games_run) {
    const GameRuns &g = *gp;
    note += std::string(note.empty() ? "" : "; ") + g.game->title_en + ": ";
    if (!g.problem.empty()) {
      ok = false;
      note += g.problem;
      continue;
    }
    const Run &in = g.runs[0], &re = g.runs[1];
    std::string wrong;
    for (const Run *r : {&in, &re})
      if (!r->problem.empty()) wrong += (wrong.empty() ? "" : "; ") + r->problem;
    if (in.engine != "interpreter" || re.engine != "recompiler")
      wrong += std::string(wrong.empty() ? "" : "; ") + "the engines were " + in.engine + " and " + re.engine;
    const std::string straight = differ(in.frames, re.frames, 1);
    if (!straight.empty()) wrong += std::string(wrong.empty() ? "" : "; ") + "the credits part at " + straight;
    if (in.score != re.score) wrong += "; scores " + std::to_string(in.score) + " and " + std::to_string(re.score);
    if (in.score == 0) wrong += "; NO score (the credit was not played)";
    const std::vector<Seen> second(in.frames.begin() + static_cast<std::ptrdiff_t>(kMiddle), in.frames.end());
    const std::string in_again = differ(second, in.again, kMiddle + 1);
    const std::string re_again = differ(second, re.again, kMiddle + 1);
    if (!in_again.empty()) wrong += "; the interpreter from the recompiler's state parts at " + in_again;
    if (!re_again.empty()) wrong += "; the recompiler from the interpreter's state parts at " + re_again;
    if (in.score_again != in.score || re.score_again != in.score) wrong += "; the scores from the states differ";
    const double in_fps = in.seconds > 0 ? static_cast<double>(kEnd) / in.seconds : 0;
    const double re_fps = re.seconds > 0 ? static_cast<double>(kEnd) / re.seconds : 0;
    char speed[160];
    std::snprintf(speed, sizeof speed, " (cache timing; interpreter %.0f, recompiler %.0f frames a second, side by side)",
                  in_fps, re_fps);
    if (wrong.empty()) {
      note += std::to_string(kEnd) + " frames (a credit of " + std::to_string(kCredit) +
              " from its coin) alike on both engines in work RAM, picture and sound at every frame, score " +
              std::to_string(in.score) + " on both; each engine went on from the other's state at frame " +
              std::to_string(kMiddle) + " alike to the end" + speed;
    } else {
      ok = false;
      note += "DIFFERENT: " + wrong + speed;
    }
    // Interpreter, then recompiler, upright (the board's right edge at the top).
    for (int e = 0; e < 2; ++e) {
      const std::vector<uint32_t> &src = g.runs[e].last_picture;
      if (src.size() != static_cast<size_t>(kW) * kH) continue;
      const int left = x0 + e * (kW + kGap / 2);
      for (int y = 0; y < kH; ++y)
        for (int x = 0; x < kW; ++x)
          sheet[static_cast<size_t>(y) * sheet_w + left + x] =
              src[static_cast<size_t>(x) * ibara::Machine::kScreenWidth + (ibara::Machine::kScreenWidth - 1 - y)];
    }
    x0 += 2 * kW + 2 * kGap;
  }
  if (!skipped.empty()) note += "; not at hand (ROSEGARDEN_SELFTEST_ROMS): " + skipped;
  char total[64];
  std::snprintf(total, sizeof total, "; %.0f s in all", took);
  note += total;
  if (!games_run.empty() && ibara::write_png(log.out / "engine-same.png", sheet, sheet_w, kH))
    step.shot = "engine-same.png";
  else if (!games_run.empty())
    note += "; the picture could not be written";
  step.ok = ok;
  step.note = note;
  log.steps.push_back(step);
}

void engine_fallback_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first) {
  SelftestLog::Step step{"engine-fallback", false, "", ""};
  if (!options.game) {
    step.note = "no ROM set given";
    log.steps.push_back(step);
    return;
  }
  std::error_code ec;
  g_fallback = Fallback{};
  const int phases[3] = {kEngineRefusedPhase, kEngineAutoPhase, kEngineChosenPhase};
  const char *names[3] = {"selftest-engine-refused", "selftest-engine-auto", "selftest-engine-chosen"};
  for (int i = 0; i < 3; ++i) {
    g_fallback.now = i;
    const std::filesystem::path data = options.data / names[i];
    std::filesystem::remove_all(data, ec);
    // The art the group `base` cut, so it is not cut again.
    std::filesystem::create_directories(game_dir(data, "ibara") / "cache", ec);
    for (const auto &f : std::filesystem::directory_iterator(game_dir(first, "ibara") / "cache", ec))
      std::filesystem::copy_file(f.path(), game_dir(data, "ibara") / "cache" / f.path().filename(), ec);
    Settings s;
    s.first_run_done = true;
    s.gadget_layout = GadgetLayout::kOff;
    s.cpu_engine_auto = phases[i] != kEngineChosenPhase;
    save_settings(data, s);
    Options o = options;
    o.selftest_phase = phases[i];
    o.log = &log;
    o.data = data;
    ibara::recomp::refuse_exec_memory(phases[i] == kEngineRefusedPhase);
    {
      App app(std::move(o));
      app.run();
    }
    ibara::recomp::refuse_exec_memory(false);
  }
  const FallbackStart &refused = g_fallback.starts[0], &automatic = g_fallback.starts[1],
                      &chosen = g_fallback.starts[2];
  const bool refused_ok = refused.ran && refused.use == CpuEngineUse::kInterpreterNoMemory &&
                          refused.machine_engine == "interpreter" && refused.end_frame >= refused.coin_frame + kFallbackPlay &&
                          refused.picture_moved && refused.ram_moved && refused.score > 0 && refused.about_page &&
                          refused.about_says && !refused.about_other && refused.picture;
  const bool auto_ok = automatic.ran && automatic.use == CpuEngineUse::kRecompiler &&
                       automatic.machine_engine == "recompiler" && automatic.about_page && automatic.about_says &&
                       !automatic.about_other && automatic.picture;
  const bool chosen_ok = chosen.ran && chosen.use == CpuEngineUse::kInterpreterChosen &&
                         chosen.machine_engine == "interpreter" && chosen.about_page && chosen.about_says &&
                         !chosen.about_other && chosen.picture;
  auto said = [](const char *what, const FallbackStart &s) {
    if (!s.ran) return std::string(what) + ": the start did NOT reach its checks";
    return std::string(what) + ": " + use_name(s.use) + " (the board's engine: " + s.machine_engine + ")" + s.note +
           "; About " + (s.about_page ? "" : "NOT REACHED, ") +
           (s.about_says ? "says so" : "does NOT say so") + (s.about_other ? " but ALSO names another engine" : "") +
           (s.picture ? "" : "; its picture could not be written");
  };
  step.ok = refused_ok && auto_ok && chosen_ok;
  step.shot = "engine-fallback-about.png";
  step.note = said("executable memory refused", refused) + ". " + said("the same start, not refused", automatic) +
              ". " + said("cpu_engine = \"interpreter\"", chosen);
  log.steps.push_back(step);
}

void App::add_engine_steps() {
  auto &S_ = st_->script;
  FallbackStart &me = g_fallback.starts[g_fallback.now];
  const int phase = opt_.selftest_phase;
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
  // About, as drawn: its picture, and whether its words name the engine this start runs on (and no other).
  auto about = [this, &me, phase](const char *file) {
    return [this, &me, phase, file] {
      me.about_page = ui_->page() == Page::kAbout;
      InkLog &ink = ink_log();
      ink.boxes.clear();
      ink.regions.clear();
      ink.on = true;
      render();
      ink.on = false;
      std::string words;
      for (const InkBox &b : ink.boxes) words += b.text + " ";
      ink.boxes.clear();
      std::vector<uint8_t> rgb;
      int w = 0, h = 0;
      me.picture = read_canvas(rgb, w, h) && write_png(st_->out / file, rgb, w, h);
      present();
      const S want = phase == kEngineAutoPhase    ? S::kAboutCpuRecompiler
                     : phase == kEngineChosenPhase ? S::kAboutCpuInterpreter
                                                   : S::kAboutCpuNoMemory;
      // The beginning of each line as drawn (wrapped to the column): its first 30 characters.
      auto shows = [&words](S s) { return words.find(std::string(tr(s)).substr(0, 30)) != std::string::npos; };
      me.about_says = shows(want);
      for (const S other : {S::kAboutCpuRecompiler, S::kAboutCpuInterpreter, S::kAboutCpuNoMemory})
        if (other != want && shows(other)) me.about_other = true;
      return true;
    };
  };
  S_.push_back([this] {
    const bool done = art_.ok() || (art_job_.done() && !art_job_.running()) ||
                      SDL_GetTicksNS() - st_->started_ns > 150000000000ull;
    if (done) st_->waiting_for_art = false;
    return done;
  });
  S_.push_back([this, &me] {
    if (!machine_) return false;
    me.ran = true;
    me.use = engine_use_;
    me.machine_engine = machine_->cpu_engine_name();
    return true;
  });
  if (phase != kEngineRefusedPhase) {
    // About from the title menu: Settings, System, About and licences.
    S_.push_back([this] {
      ui_->open(Page::kSettings);
      ui_->set_tab(4);
      ui_->push(Page::kAbout);
      return true;
    });
    S_.push_back(wait(kSettle));
    S_.push_back(about(phase == kEngineAutoPhase ? "engine-recompiler-about.png" : "engine-chosen-about.png"));
    S_.push_back([this] {
      quit_ = true;
      return true;
    });
    return;
  }
  // Executable memory refused: a credit on the interpreter, then About from the pause menu.
  S_.push_back([this] { return machine_ && machine_->frame() >= boot_hold_frame(); });
  select_entry(0);  // Play
  S_.push_back(key(SDL_SCANCODE_RETURN));
  S_.push_back([this] { return mode_ == Mode::kGame; });
  struct Credit {
    std::vector<uint32_t> picture;
    uint32_t ram = 0;
  };
  auto credit = std::make_shared<Credit>();
  S_.push_back([this, &me, credit] {
    me.coin_frame = machine_->frame() + 1;
    credit->picture = upright_;
    credit->ram = machine_->ram_crc();
    return true;
  });
  // One board frame a loop here: the presses are set for the frame each loop runs.
  S_.push_back([this, &me] {
    if (mode_ != Mode::kGame || !machine_) return true;
    const uint64_t since_coin = machine_->frame() + 1 - me.coin_frame;
    for (size_t b = 0; b < static_cast<size_t>(ibara::Button::count); ++b) {
      const auto button = static_cast<ibara::Button>(b);
      input_.press(button, long_play_held(button, since_coin));
    }
    if (since_coin <= kFallbackPlay) return false;
    input_.release_forced();
    return true;
  });
  S_.push_back([this, &me, credit] {
    me.end_frame = machine_ ? machine_->frame() : 0;
    me.picture_moved = upright_ != credit->picture;
    me.ram_moved = machine_ && machine_->ram_crc() != credit->ram;
    me.score = machine_ ? read_play(*machine_, gadget_memory(game_id())).score : 0;
    me.note = "; a credit played from frame " + std::to_string(me.coin_frame) + " to " + std::to_string(me.end_frame) +
              ": the picture " + (me.picture_moved ? "changed" : "did NOT change") + ", work RAM " +
              (me.ram_moved ? "changed" : "did NOT change") + ", score " + std::to_string(me.score);
    return true;
  });
  S_.push_back(key(SDL_SCANCODE_ESCAPE));  // the pause menu
  S_.push_back(wait(30));
  select_entry(4);  // Settings
  S_.push_back(key(SDL_SCANCODE_RETURN));
  S_.push_back(wait(4));
  S_.push_back([this] {  // to the System page, whichever page it opened on
    if (ui_->page() != Page::kSettings) return st_->stage_frames > 120;
    if (ui_->tab() == 4) return true;
    if (st_->stage_frames % 4 == 0) {
      push_key(window_, ui_->tab() > 4 ? SDL_SCANCODE_Q : SDL_SCANCODE_E, true);
      push_key(window_, ui_->tab() > 4 ? SDL_SCANCODE_Q : SDL_SCANCODE_E, false);
    }
    return st_->stage_frames > 120;
  });
  S_.push_back(wait(8));
  select_entry(5);  // About and licences
  S_.push_back(key(SDL_SCANCODE_RETURN));
  S_.push_back(wait(kSettle + 12));
  S_.push_back(about("engine-fallback-about.png"));
  S_.push_back([this] {
    quit_ = true;
    return true;
  });
}

// Its groups and its starts' steps, registered for run_selftest (selftest_groups.h).
namespace {
struct EngineSteps;
}  // namespace

template <>
void App::group_steps<EngineSteps>() {
  add_engine_steps();
}

namespace {

[[maybe_unused]] const bool kGroupSteps = selftest_steps(
    [](int p) { return p >= 51 && p <= 53; }, &App::group_steps<EngineSteps>);
[[maybe_unused]] const bool kEngineSameGroup = selftest_group("engine-same", 360, [](SelftestRun &r) {
  engine_same_selftests(r.log, r.options);
  engine_two_boards(r.log, r.options);  // on the group's own thread
});
[[maybe_unused]] const bool kEngineFallbackGroup = selftest_group("engine-fallback", 370, [](SelftestRun &r) {
  engine_fallback_selftests(r.log, r.options, r.art);
});

}  // namespace

}  // namespace rg
