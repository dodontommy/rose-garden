// The replay seek's self-test (replay_seek.h): no start of the program, the machine alone, as the program will run it.
// One group a game, so they run side by side: `replay-seek` (Ibara, the self-test's set), `replay-seek-blk` (Black
// Label) and `replay-seek-pink` (Pink Sweets); the last two look for their zips in ROSEGARDEN_SELFTEST_ROMS and report
// their steps skipped when the set is not there. Each step's name carries its group's tail (-blk, -pink). In a group:
//
// 1. A replay made here: a credit from power-on (factory-fresh EEPROM, the self-test's clock) with the achievements'
//    presses from the scenarios' coin, continued after each game over, to three seconds after its first boss's end, or
//    a give-up; recorded as the program records one (Replay::note), written as a file and read back (load_replay).
//    Ibara's and Black Label's in the cache timing, Pink Sweets' in the interpreter's, so both are played. As it is
//    recorded, the straight playback: each frame's work RAM, picture and sound (their CRCs), the game's own memory as
//    this file reads it, and the moments a MomentWatch finds.
// 2. The seek opened on it (its worker plays it on a board of its own), and a second with a small budget; a board
//    of the test's own is moved to the places.
//
// Steps:
//   replay-seek          frame 0 asked for of the second seek as soon as it is opened is "not yet" or there, never
//                        refused; before the worker has got there, a seek to the end says how far it has got and leaves
//                        the board as it was; the first seek on the default budget (default_budget); fifty places in random order (two in the game's start-up, whose frames cost
//                        the most, and the end last), each sought once the worker has passed it, a seek on the test's
//                        board: at that frame, work RAM and picture are the straight playback's, and frame by frame for
//                        a second from there work RAM, picture and sound; each seek's time (the calling thread's CPU)
//                        within half a second, or within 400 frames when the PC is slower than that (other groups run
//                        beside it): as the recording's took that thread, or the compared frames just after the seek
//                        (their last two thirds, the same thread's CPU); never more than 0.9 s. The states kept,
//                        what they take and the time they cost are in the note, and the worker's trials of the engines
//                        after a state (it must have made some): the seeks play their frames on the cheaper; the
//                        compared frames after each run on the board's recompiler made afresh. A picture: the board as
//                        seeks left it at its moments.
//   replay-seek-moments  the moments the worker found are those a board playing straight finds, each the game's memory
//                        says happened at that frame (the stage counter, player 1's state, lives, bombs, shield, the
//                        enemy slots' cores), every life lost, stage, game over, continue, bomb and extend that memory
//                        shows is among them, and the credit, a boss's coming and end and the end are there; the
//                        moments file beside the replay holds them, and the seek opened again has them at once.
//   replay-seek-close    the seek opened again is closed at once: its thread stops in well under a second, before the
//                        end, and its states go (a seek after it is refused); the first lets its states go as it closes.
//   replay-seek-thin     the states are thinned to the budget: a seek opened with a small one (96 MB) stays within it,
//                        has thinned (its spacing grew), keeps a state at each moment worth one and one at most `every`
//                        frames before it; a seek to each such moment and to the frame before it is exact, alike for
//                        half a second after, and within the replay-seek step's limit (its compared frames' load);
//                        three random places in it are exact (their time is in the note,
//                        not held: far from a moment a thinned store plays many frames).
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <memory>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "app.h"
#include "cpu_time.h"
#include "crc32.h"
#include "gadgets.h"
#include "machine_engine.h"
#include "png.h"
#include "replay_seek.h"
#include "selftest_groups.h"
#include "selftest_state.h"
#include "selftest_util.h"
#include "utf8.h"

namespace rg {
namespace {

using namespace selftest;
using Clock = std::chrono::steady_clock;

constexpr uint64_t kCoinAt = 1500;         // the scenarios' coin
constexpr uint64_t kGiveUp = 15000;        // frames after the coin: the first boss is long over
constexpr uint64_t kAfterBoss = 180;       // frames recorded after the first boss's end
constexpr uint64_t kOutBeforeCoin = 150;   // frames player 1 is out before a continue is bought
constexpr int kPlaces = 50;
constexpr double kWorkerLimit = 300;       // seconds the worker may take to play a replay
constexpr uint64_t kCompared = 60;         // frames compared after each place
// What a seek may take, its own thread's CPU: half a second, or, on a machine slowed by other work (the self-test's
// other groups), what 400 frames took that thread: as the recording's took, or as the compared frames just after the
// seek did (the same thread, the same moment: the groups beside it come and go, and a PC's cores shared by two threads
// make each thread's CPU dearer, so the recording's, minutes before, says little of the load at the seek). A quiet
// machine plays one in under 2 ms. Never more than 0.9 s, however slow the PC: well under a second.
constexpr double kSeekLimit = 0.5;
constexpr double kSeekFrames = 400;
constexpr double kSeekCap = 0.9;
// Of the compared frames after a seek, the first third is not timed for that: the board's recompiler is made afresh at
// the frame asked for, and its first frames make its blocks.
constexpr uint64_t kUntimedPart = 3;
constexpr double kCloseLimit = 0.5;        // seconds a close may take
// The thinned seek's: well under what the replay's states take (250-360 MB), above what its moments' own states and
// the last before each take with power-on's and the last `lead` frames' (some 40 states).
constexpr size_t kSmallBudget = size_t{96} << 20;
constexpr int kSmallPlaces = 3;
// Two of the places are in the game's start-up, whose frames cost the most to play (Options::dear).
constexpr uint64_t kStartUp[] = {30, 90};
constexpr uint8_t kHit = 0xE0, kBack = 0xA0;

double since(Clock::time_point t) { return std::chrono::duration<double>(Clock::now() - t).count(); }

struct Seen {
  uint32_t ram = 0, picture = 0, sound = 0;
};

// One enemy slot's core: worth a boss or mid-boss (BossWatch::kCoreScore), big, as this file reads the slots.
struct Core {
  uint32_t score = 0;
  int health = 0;
  bool come = false;  // it, or one of its kind, is in the fight in the playfield
};

// The game's memory after a frame, as this file reads it (gadget_memory's addresses, findings.md).
struct Mem {
  int counter = 0;  // the stage counter (Pink Sweets: its scene's stage + 2, 0 out of a stage's scene)
  int state = 0, lives = 0, bombs = 0, pieces = 0, charge = 0;
  uint32_t score = 0;
  std::vector<Core> cores;
};

Mem read_mem(const ibara::Machine &m, const GadgetMemory &g) {
  const std::vector<uint8_t> &ram = m.work_ram();
  auto u8 = [&](uint32_t a) { return static_cast<int>(ram[a - ibara::Machine::kWorkRamBase]); };
  auto u32 = [&](uint32_t a) {
    return static_cast<uint32_t>(u8(a)) << 24 | static_cast<uint32_t>(u8(a + 1)) << 16 |
           static_cast<uint32_t>(u8(a + 2)) << 8 | static_cast<uint32_t>(u8(a + 3));
  };
  Mem r;
  r.counter = g.stage_counter ? u8(g.stage_counter) : u8(g.scene) ? (u8(g.stage) + 2) & 0xFF : 0;
  r.state = u8(g.player);
  r.lives = u8(g.player + g.lives);
  r.score = u32(g.player + g.score);
  if (g.bombs) {
    r.bombs = u8(g.player + g.bombs);
    r.pieces = u8(g.player + g.pieces);
  }
  if (g.charge) r.charge = std::min(u8(g.player + g.charge), kFullCharge);
  const EnemyLayout &e = g.enemy;
  // A slot as read_enemies lays it out: +0 flags, +4 kind; health, place up and across 16-bit words.
  auto s16 = [&](uint32_t a) { return static_cast<int>(static_cast<int16_t>(u8(a) << 8 | u8(a + 1))); };
  for (uint32_t i = 0; i < EnemySlot::kSlots; ++i) {
    const uint32_t a = g.enemies + i * e.size;
    const uint32_t flags = u32(a);
    if (!(flags & 0x80000000u) || (flags & 0x4000u) || (e.big && !(flags & e.big))) continue;
    const uint32_t score = u32(a + e.score);
    if (score < BossWatch::kCoreScore) continue;
    Core c{score, s16(a + e.health), false};
    // In the fight inside the playfield: it or a part of its kind with health of its own.
    const uint32_t kind = u32(a + 4);
    for (uint32_t j = 0; j < EnemySlot::kSlots && !c.come; ++j) {
      const uint32_t b = g.enemies + j * e.size;
      const uint32_t fl = u32(b);
      const int up = s16(b + e.up), across = s16(b + e.across);
      c.come = (fl & 0x80000000u) && !(fl & 0x4000u) && (fl & 0x100u) && u32(b + 4) == kind && s16(b + e.health) > 0 &&
               up >= 0 && up < 320 && across >= 392 && across < 632;
    }
    r.cores.push_back(c);
  }
  return r;
}

struct GameSeek {
  const GameDesc *game = nullptr;
  std::filesystem::path set, dir;
  std::string problem;  // the set could not be read, or the replay not made
  Replay replay;
  bool exact = false;               // every place, the end among them, was the recording's
  std::vector<Seen> straight;       // frame 0 (power-on) first
  std::vector<Mem> mem;             // the same frames
  std::vector<Moment> straight_moments, found, from_file, reopened;
  bool early_refused = false, early_left = false;
  uint64_t early_reached = 0;
  std::string places_wrong;
  int places_ok = 0;
  double worst_cpu = 0, worst_clock = 0, sum_clock = 0;
  double start_cpu = 0;  // the start-up places' seeks, the most CPU
  double worst_unpack = 0, worst_load = 0, worst_play = 0;  // the slowest seek's parts
  uint64_t worst_from = 0;  // the frames the slowest seek played on
  // The frames after a load, by the clock: the seeks' own (on the engine the worker's trials chose), and the compared
  // frames after them (on a recompiler that has made no block yet, as one is after a load), with the CRCs.
  double seek_seconds = 0, cold_seconds = 0;
  uint64_t seek_frames = 0, cold_frames = 0;
  int interpreted = 0;  // seeks that played their frames on the interpreter
  std::string moments_wrong;
  bool file_written = false, reopen_from_file = false;
  double close_seconds = 0, first_close_seconds = 0;
  bool close_stopped = false, close_early = false, close_refused = false, states_gone = false;
  ReplaySeek::Stats stats;
  // The thinned seek's.
  ReplaySeek::Stats small;
  std::vector<uint64_t> small_kept;
  int small_ok = 0;
  std::string small_wrong;
  // Its seeks near the moments (to each moment worth a state of its own, and to the frame before it), timed.
  int near_ok = 0, near_count = 0;
  double near_worst = 0, random_worst = 0;  // the thread's CPU: the near ones' slowest, the random places' slowest
  std::string near_wrong;
  size_t budget = 0;  // the first seek's (the default)
  // The early seek to frame 0, on a seek just opened: "not yet" or done, never refused as closed.
  bool zero_early_fair = false;
  std::string zero_early;
  std::string engine;  // the straight board's (the seeks' board's) CPU engine
  double record_seconds = 0, worker_seconds = 0;
  double frame_cpu = 0;  // the recording's thread CPU a frame
  // What a seek might take here: the least and the most allowed of the seeks (each its own, seek_limit), and the
  // dearest compared frame after one (the thread's CPU, the timed part).
  double limit_least = 0, limit_most = 0, after_cpu_most = 0;
  double near_limit_least = 0, near_limit_most = 0;  // the thinned seek's near the moments'
  std::vector<std::vector<uint32_t>> pictures;  // the board as seeks left it at its moments
  std::vector<std::string> picture_names;
};

std::string seen_differ(const Seen &a, const Seen &b, bool sound) {
  std::string what;
  if (a.ram != b.ram) what += "work RAM";
  if (a.picture != b.picture) what += std::string(what.empty() ? "" : ", ") + "picture";
  if (sound && a.sound != b.sound) what += std::string(what.empty() ? "" : ", ") + "sound";
  return what;
}

// The board, just sought, played on `n` frames (fewer at the replay's end) against the straight playback: work RAM,
// picture and sound at each. Gives what went wrong (empty: nothing), and the thread's CPU a frame of the last two
// thirds of them in `cpu` (0 when there were too few to time).
std::string compare_after(ibara::Machine &m, ReplayPlayer &player, const std::vector<Seen> &straight, uint64_t last,
                          uint64_t n, std::vector<int16_t> &sound, double &cpu) {
  std::string wrong;
  cpu = 0;
  double timed_from = 0;
  uint64_t timed = 0;
  for (uint64_t k = 0; k < n && m.frame() < last && wrong.empty(); ++k) {
    if (k == n / kUntimedPart) timed_from = thread_cpu_seconds();
    player.apply(m);
    m.run_frame();
    sound.clear();
    m.take_sound(sound);
    if (k >= n / kUntimedPart) ++timed;
    const Seen now{m.ram_crc(), m.picture_crc(), ibara::crc32(0, sound.data(), sound.size() * sizeof(int16_t))};
    if (std::string d = seen_differ(now, straight[m.frame()], true); !d.empty())
      wrong = d + " differ at frame " + std::to_string(m.frame());
  }
  if (timed >= n / kUntimedPart) cpu = (thread_cpu_seconds() - timed_from) / static_cast<double>(timed);
  return wrong;
}

// What a seek may take (kSeekLimit): the recording's frames, or those just after it, `after_cpu` a frame.
double seek_limit(double frame_cpu, double after_cpu) {
  return std::min(kSeekCap, std::max(kSeekLimit, kSeekFrames * std::max(frame_cpu, after_cpu)));
}

bool load_roms(GameSeek &g, ibara::Roms &roms) {
  RomSetResult r = read_rom_set(g.set, g.game);
  if (!r.problems.empty()) {
    g.problem = "its set could not be read: " + describe(r.problems);
    return false;
  }
  const ibara::Game *machine_game = ibara::find_game(g.game->mame_set);
  if (!machine_game) {
    g.problem = "the machine does not know it";
    return false;
  }
  try {
    roms = ibara::Roms::from_files(std::move(r.files.data[0]), std::move(r.files.data[1]), std::move(r.files.data[2]),
                                   r.files.data[3], *machine_game);
  } catch (const ibara::RomError &e) {
    g.problem = e.what();
    return false;
  }
  return true;
}

// 1. The credit, recorded, and what it showed in each frame kept: the straight playback of its inputs (a replay plays
// back exactly: its file keeps this board's work RAM and picture CRCs at its end, and the worker's board, playing the
// file, must end on them).
void record(GameSeek &g, const ibara::Roms &roms, ibara::Machine::CpuTiming timing) {
  const auto t = Clock::now();
  double cpu_from = 0;
  const ibara::RtcTime clock = {2026, 12, 18, 6, 12, 0, 0};  // the self-test's, so a run repeats
  ibara::Machine m(roms, clock);
  m.set_sound_recording(true);
  m.set_cpu_timing(timing);
  ibara::recomp::use_recompiler(m);
  g.engine = m.cpu_engine_name();
  Replay &r = g.replay;
  r.begin(g.game->id, clock, m.eeprom());
  r.cpu_timing = m.cpu_timing();
  r.recorded = "2026-12-18T06:12:00";
  const GadgetMemory *gm = gadget_memory(g.game->id);
  MomentWatch watch;
  watch.reset(g.game->id);
  std::vector<int16_t> sound;
  g.straight.push_back({m.ram_crc(), m.picture_crc(), 0});
  g.mem.push_back(gm ? read_mem(m, *gm) : Mem{});
  uint64_t out_since = 0, continue_at = 0, stop_at = kCoinAt + kGiveUp;
  bool boss_over = false;
  while (m.frame() < stop_at) {
    const uint64_t f = m.frame() + 1;
    for (size_t b = 0; b < static_cast<size_t>(ibara::Button::count); ++b) {
      const auto button = static_cast<ibara::Button>(b);
      bool down = f >= kCoinAt && ach_play_held(button, f - kCoinAt);
      // A continue: a coin, then Start, once player 1 has been out a while.
      if (continue_at && f >= continue_at && f < continue_at + 6) down = down || button == ibara::Button::coin1;
      if (continue_at && f >= continue_at + 40 && f < continue_at + 46) down = down || button == ibara::Button::start1;
      m.set_button(button, down);
    }
    r.note(m);
    if (f == kCoinAt) cpu_from = thread_cpu_seconds();  // the credit's frames, the board's code all translated
    m.run_frame();
    sound.clear();
    m.take_sound(sound);
    g.straight.push_back({m.ram_crc(), m.picture_crc(), ibara::crc32(0, sound.data(), sound.size() * sizeof(int16_t))});
    g.mem.push_back(gm ? read_mem(m, *gm) : Mem{});
    const size_t before = g.straight_moments.size();
    watch.after_frame(m, g.straight_moments);
    for (size_t i = before; i < g.straight_moments.size(); ++i) {
      const Moment &x = g.straight_moments[i];
      if (!boss_over && (x.kind == MomentKind::kBossBeaten || x.kind == MomentKind::kBossGone) &&
          x.value >= 100000) {  // a stage's boss, not a mid-boss
        boss_over = true;
        stop_at = std::min(stop_at, m.frame() + kAfterBoss);
      }
    }
    const Mem &now = g.mem.back();
    out_since = now.counter >= 2 && now.state == 0 && f > kCoinAt + 300 ? (out_since ? out_since : f) : 0;
    if (out_since && f >= out_since + kOutBeforeCoin && (!continue_at || f > continue_at + 300)) continue_at = f + 1;
  }
  g.straight_moments.push_back({m.frame(), MomentKind::kEnd, 0});
  if (m.frame() > kCoinAt) g.frame_cpu = (thread_cpu_seconds() - cpu_from) / static_cast<double>(m.frame() - kCoinAt);
  r.end_ram = m.ram_crc();
  r.end_picture = m.picture_crc();
  g.record_seconds = since(t);
  // Written as the program writes one, and read back as it reads one.
  std::error_code ec;
  std::filesystem::create_directories(g.dir, ec);
  std::filesystem::path written;
  if (std::string e = save_replay(g.dir, r, {}, written); !e.empty()) {
    g.problem = "the replay could not be written: " + e;
    return;
  }
  Replay back;
  if (std::string e = load_replay(written, back); !e.empty()) {
    g.problem = "the replay could not be read back: " + e;
    return;
  }
  g.replay = back;
  g.set = written;  // from here: the replay's file
}

// Whether the game's memory says the moment happened at its frame; empty when it does, else why not.
std::string confirm(const GameSeek &g, const Moment &x) {
  const uint64_t f = x.frame;
  if (x.kind == MomentKind::kEnd) return f == g.replay.frames ? "" : "not at the replay's last frame";
  if (f == 0 || f >= g.mem.size()) return "outside the replay";
  const Mem &p = g.mem[f - 1], &r = g.mem[f];
  const int on = gadget_memory(g.game->id)->state_on;
  auto playing = [&](const Mem &m) { return m.state == on || m.state == kHit || m.state == kBack; };
  auto has = [](const Mem &m, uint32_t score, bool come) {
    return std::any_of(m.cores.begin(), m.cores.end(),
                       [&](const Core &c) { return c.score == score && c.health > 0 && (!come || c.come); });
  };
  const auto v = static_cast<uint32_t>(x.value);
  switch (x.kind) {
    case MomentKind::kCredit: return p.counter < 2 && r.counter == 2 ? "" : "the stage counter did not reach the first stage";
    case MomentKind::kStage:
      return r.counter == p.counter + 1 && x.value == r.counter - 1 ? "" : "the stage counter did not go on to it";
    case MomentKind::kBoss: return has(r, v, true) ? "" : "no core worth it in the fight";
    case MomentKind::kBossBeaten:
    case MomentKind::kBossGone:
      return has(p, v, false) && !has(r, v, false) ? "" : "its core did not end there";
    case MomentKind::kLifeLost: return r.state == kHit && p.state != kHit && r.lives == x.value ? "" : "no ship hit";
    case MomentKind::kBomb:
      return r.bombs < p.bombs || r.pieces < p.pieces || (p.charge >= kFullCharge && r.charge == 0) ? ""
                                                                                                    : "no bomb used";
    case MomentKind::kExtend: return r.lives == p.lives + 1 ? "" : "the stock did not go up";
    case MomentKind::kGameOver: return playing(p) && r.state == 0 ? "" : "player 1 did not leave play";
    case MomentKind::kContinue: return (p.state == 0 && playing(r)) || r.score < p.score ? "" : "no continue";
    case MomentKind::kCreditEnd: return p.counter >= 2 && (r.counter < 2 || r.counter > p.counter + 1) ? "" : "still in";
    default: return "an unknown kind";
  }
}

// Every frame the game's memory shows one of the plain ones happen: it must be in the list.
std::string missing(const GameSeek &g, const std::vector<Moment> &list) {
  const GadgetMemory *gm = gadget_memory(g.game->id);
  const int on = gm->state_on;
  auto playing = [&](const Mem &m) { return m.state == on || m.state == kHit || m.state == kBack; };
  const int top = g.game->id == std::string("pinkswts") ? 8 : 7;  // the stage counter of the last stage (ach_memory)
  auto in_credit = [&](const Mem &m) { return m.counter >= 2 && m.counter <= top; };
  auto listed = [&](uint64_t f, MomentKind k) {
    return std::any_of(list.begin(), list.end(), [&](const Moment &x) { return x.frame == f && x.kind == k; });
  };
  std::string out;
  int count = 0;
  for (uint64_t f = 2; f < g.mem.size(); ++f) {
    const Mem &p = g.mem[f - 1], &r = g.mem[f];
    if (!in_credit(p) || !in_credit(r)) continue;
    std::vector<MomentKind> want;
    if (r.counter == p.counter + 1) want.push_back(MomentKind::kStage);
    const bool cont = (p.state == 0 && playing(r)) || r.score < p.score;
    if (cont) want.push_back(MomentKind::kContinue);
    if (!cont && playing(p) && r.state == 0) want.push_back(MomentKind::kGameOver);
    if (!cont && playing(p) && playing(r) && r.state == kHit && p.state != kHit) want.push_back(MomentKind::kLifeLost);
    if (!cont && playing(p) && playing(r)) {
      const bool built = r.bombs > p.bombs && r.pieces < p.pieces;
      const bool steady = p.state == on && r.state == on;
      if (r.bombs < p.bombs || (r.pieces < p.pieces && !built) || (steady && p.charge >= kFullCharge && r.charge == 0))
        want.push_back(MomentKind::kBomb);
      if (steady && r.lives == p.lives + 1) want.push_back(MomentKind::kExtend);
    }
    for (MomentKind k : want)
      if (!listed(f, k) && count++ < 4) out += std::string(out.empty() ? "" : ", ") + moment_name(k) + " at " + std::to_string(f);
  }
  if (count > 4) out += " and " + std::to_string(count - 4) + " more";
  return out;
}

void upright(const std::vector<uint32_t> &src, std::vector<uint32_t> &out) {
  constexpr int kW = ibara::Machine::kScreenHeight, kH = ibara::Machine::kScreenWidth;
  out.assign(static_cast<size_t>(kW) * kH, 0);
  if (src.size() != out.size()) return;
  for (int y = 0; y < kH; ++y)
    for (int x = 0; x < kW; ++x)
      out[static_cast<size_t>(y) * kW + x] =
          src[static_cast<size_t>(x) * ibara::Machine::kScreenWidth + (ibara::Machine::kScreenWidth - 1 - y)];
}

std::string mb(size_t bytes) {
  char b[32];
  std::snprintf(b, sizeof b, "%.1f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
  return b;
}

void seek_game(GameSeek &g, const std::filesystem::path &data) {
  ibara::Roms roms;
  if (!load_roms(g, roms)) return;
  g.dir = data / g.game->id;
  const ibara::Machine::CpuTiming timing = g.game->id == std::string("pinkswts")
                                               ? ibara::Machine::CpuTiming::interpreter
                                               : ibara::Machine::CpuTiming::cache;
  record(g, roms, timing);
  if (!g.problem.empty()) return;
  const std::filesystem::path file = g.set;
  std::error_code ec;
  std::filesystem::remove(moments_file(file), ec);

  ReplaySeek::Options o;
  o.replay_file = file;
  o.background = false;
  auto seek = std::make_unique<ReplaySeek>(g.replay, roms, o);
  // Beside it, one with a small budget, which must thin its states (no file: the first writes it).
  ReplaySeek::Options small_o;
  small_o.budget = kSmallBudget;
  small_o.background = false;
  auto small = std::make_unique<ReplaySeek>(g.replay, roms, small_o);
  const auto opened = Clock::now();
  // The board the seeks go to, as the program's: one that played something else (it is at its power-on). It takes
  // the set itself; what needs it later copies it from there.
  ibara::Machine m(std::move(roms), g.replay.clock);
  m.set_sound_recording(true);
  m.set_cpu_timing(g.replay.cpu_timing);
  ibara::recomp::use_recompiler(m);
  g.budget = seek->budget();
  {
    // The start, asked for at once of the seek just opened (its worker is still making its board, or its power-on
    // state): not yet (not ok, no problem) or there, never refused as if the replay were closed.
    ReplayPlayer early(g.replay);
    const ReplaySeek::Seek s = small->seek(0, m, early);
    g.zero_early_fair = (s.ok && m.frame() == 0) || (!s.ok && s.problem.empty());
    g.zero_early = s.ok ? "there at once" : s.problem.empty() ? "not yet" : "refused: " + s.problem;
  }
  {
    // Before the worker has got there: refused, saying how far it has got, and the board left as it was.
    ReplayPlayer early(g.replay);
    const uint32_t ram = m.ram_crc();
    const ReplaySeek::Seek s = seek->seek(g.replay.frames, m, early);
    g.early_refused = !s.ok && s.problem.empty() && s.reached < g.replay.frames;
    g.early_reached = s.reached;
    g.early_left = m.frame() == 0 && m.ram_crc() == ram;
  }
  // The places: random frames, in random order (the last one the replay's end), each sought as soon as the worker has
  // passed it, while it plays on.
  std::mt19937_64 rng(0x5EEC0000u + static_cast<uint32_t>(g.game->id[0]));
  std::vector<uint64_t> places;
  for (uint64_t at : kStartUp) places.push_back(at);
  while (places.size() + 1 < static_cast<size_t>(kPlaces)) places.push_back(rng() % (g.replay.frames + 1));
  std::shuffle(places.begin(), places.end(), rng);
  places.push_back(g.replay.frames);
  ReplayPlayer player(g.replay);
  std::vector<int16_t> sound;
  // The load the last compared frames found: a place with too few after it (the end) is held to that.
  double after_cpu = 0;
  auto allowed = [&](double now) {
    if (now > 0) after_cpu = now;
    const double limit = seek_limit(g.frame_cpu, after_cpu);
    g.after_cpu_most = std::max(g.after_cpu_most, after_cpu);
    g.limit_least = g.limit_least > 0 ? std::min(g.limit_least, limit) : limit;
    g.limit_most = std::max(g.limit_most, limit);
    return limit;
  };
  for (uint64_t at : places) {
    while (seek->reached() < at && seek->problem().empty() && since(opened) < kWorkerLimit)
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    const double cpu = thread_cpu_seconds();
    const ReplaySeek::Seek s = seek->seek(at, m, player);
    const double cpu_took = thread_cpu_seconds() - cpu;
    std::string wrong;
    double now = 0;
    if (!s.ok) {
      wrong = "refused (" + (s.problem.empty() ? "reached " + std::to_string(s.reached) : s.problem) + ")";
    } else if (m.frame() != at) {
      wrong = "at frame " + std::to_string(m.frame());
    } else if (std::string d = seen_differ({m.ram_crc(), m.picture_crc(), 0}, g.straight[at], false); !d.empty()) {
      wrong = d + " differ there";
    } else {
      g.seek_seconds += s.play;
      g.seek_frames += at - s.from;
      if (s.interpreted) ++g.interpreted;
      const auto cold = Clock::now();
      const uint64_t cold_from = m.frame();
      wrong = compare_after(m, player, g.straight, g.replay.frames, kCompared, sound, now);
      g.cold_seconds += since(cold);
      g.cold_frames += m.frame() - cold_from;
    }
    const double limit = allowed(now);
    if (s.ok && cpu_took > limit && wrong.empty()) {
      char b[160];
      std::snprintf(b, sizeof b, "took %.2f s (%.2f s of its thread's CPU, %.2f s allowed: the frames after it %.2f ms)",
                    s.seconds, cpu_took, limit, 1000 * after_cpu);
      wrong = b;
    }
    if (s.ok && cpu_took > g.worst_cpu) {
      g.worst_cpu = cpu_took;
      g.worst_from = at - s.from;
      g.worst_unpack = s.unpack;
      g.worst_load = s.load;
      g.worst_play = s.play;
    }
    if (std::find(std::begin(kStartUp), std::end(kStartUp), at) != std::end(kStartUp))
      g.start_cpu = std::max(g.start_cpu, cpu_took);
    g.worst_clock = std::max(g.worst_clock, s.seconds);
    g.sum_clock += s.seconds;
    if (wrong.empty())
      ++g.places_ok;
    else if (g.places_wrong.size() < 300)
      g.places_wrong += std::string(g.places_wrong.empty() ? "" : "; ") + "frame " + std::to_string(at) + ": " + wrong;
  }
  while (!seek->done() && seek->problem().empty() && since(opened) < kWorkerLimit)
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  g.worker_seconds = since(opened);
  if (!seek->done()) {
    const ReplaySeek::Stats st = seek->stats();
    char b[300];
    std::snprintf(b, sizeof b,
                  "the worker did not finish in %.0f s: it reached frame %llu of %llu, made %llu states (%.1f s of "
                  "%.1f s keeping them, %.1f s in save_state), %s kept in %zu pieces; ",
                  g.worker_seconds, static_cast<unsigned long long>(seek->reached()),
                  static_cast<unsigned long long>(g.replay.frames), static_cast<unsigned long long>(st.saved),
                  st.save_seconds, st.play_seconds, st.state_seconds, mb(st.bytes).c_str(), st.pieces);
    g.problem = b + seek->problem();
    return;
  }
  g.exact = g.places_ok == kPlaces;
  while (!small->done() && small->problem().empty() && since(opened) < kWorkerLimit)
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  g.small = small->stats();
  g.small_kept = small->kept();
  if (!small->done()) g.small_wrong = "it did not finish: " + small->problem() + "; ";
  for (int i = 0; i < kSmallPlaces && small->done(); ++i) {
    const uint64_t at = rng() % (g.replay.frames + 1);
    const double cpu = thread_cpu_seconds();
    const ReplaySeek::Seek sk = small->seek(at, m, player);
    g.random_worst = std::max(g.random_worst, thread_cpu_seconds() - cpu);
    std::string wrong;
    if (!sk.ok || m.frame() != at)
      wrong = "not there";
    else if (std::string d = seen_differ({m.ram_crc(), m.picture_crc(), 0}, g.straight[at], false); !d.empty())
      wrong = d + " differ there";
    if (wrong.empty()) {
      double now = 0;
      wrong = compare_after(m, player, g.straight, g.replay.frames, kCompared / 2, sound, now);
      if (now > 0) after_cpu = now;
    }
    if (wrong.empty())
      ++g.small_ok;
    else
      g.small_wrong += "frame " + std::to_string(at) + ": " + wrong + "; ";
  }
  // Near what matters, however thin the rest: a seek to each moment worth a state of its own, and to the frame before
  // it (played on from the last state before the moment, the farthest such a seek goes), is exact and within the limit.
  if (small->done()) {
    for (const Moment &x : small->moments()) {
      if (x.kind == MomentKind::kLifeLost || x.kind == MomentKind::kBomb || x.kind == MomentKind::kExtend) continue;
      for (const uint64_t at : {x.frame > 0 ? x.frame - 1 : uint64_t{0}, x.frame}) {
        ++g.near_count;
        const double cpu = thread_cpu_seconds();
        const ReplaySeek::Seek sk = small->seek(at, m, player);
        const double took = thread_cpu_seconds() - cpu;
        g.near_worst = std::max(g.near_worst, took);
        std::string wrong;
        double now = 0;
        if (!sk.ok || m.frame() != at)
          wrong = "not there";
        else if (std::string d = seen_differ({m.ram_crc(), m.picture_crc(), 0}, g.straight[at], false); !d.empty())
          wrong = d + " differ there";
        else
          wrong = compare_after(m, player, g.straight, g.replay.frames, kCompared / 2, sound, now);
        if (now > 0) after_cpu = now;
        const double limit = seek_limit(g.frame_cpu, after_cpu);
        g.near_limit_least = g.near_limit_least > 0 ? std::min(g.near_limit_least, limit) : limit;
        g.near_limit_most = std::max(g.near_limit_most, limit);
        if (wrong.empty() && took > limit)
          wrong = "took " + std::to_string(took).substr(0, 5) + " s of its thread's CPU, " +
                  std::to_string(limit).substr(0, 5) + " s allowed";
        if (wrong.empty())
          ++g.near_ok;
        else if (g.near_wrong.size() < 300)
          g.near_wrong += std::string(moment_name(x.kind)) + " " + std::to_string(at) + ": " + wrong + "; ";
      }
    }
  }
  small.reset();
  // the last place is the end: the replay's CRCs there
  g.stats = seek->stats();
  g.found = seek->moments();

  // The pictures: the first of each kind worth showing.
  for (MomentKind k : {MomentKind::kCredit, MomentKind::kBoss, MomentKind::kBossBeaten, MomentKind::kEnd}) {
    const auto it = std::find_if(g.found.begin(), g.found.end(), [&](const Moment &x) {
      return x.kind == k && (k != MomentKind::kBoss && k != MomentKind::kBossBeaten ? true : x.value >= 100000);
    });
    if (it == g.found.end()) continue;
    if (!seek->seek(it->frame, m, player).ok) continue;
    g.pictures.emplace_back();
    upright(m.screen(), g.pictures.back());
    g.picture_names.push_back(moment_name(k));
  }

  // The moments file, and the seek opened again.
  {
    std::ifstream in(moments_file(file), std::ios::binary);
    const std::string text{std::istreambuf_iterator<char>(in), {}};
    g.file_written = parse_moments(text, g.replay.frames, g.from_file);
  }
  auto again = std::make_unique<ReplaySeek>(g.replay, m.roms(), o);
  g.reopen_from_file = again->moments_from_file() && again->moments_complete();
  g.reopened = again->moments();
  // Closed at once.
  std::this_thread::sleep_for(std::chrono::milliseconds(200));
  const auto closing = Clock::now();
  again->close();
  g.close_seconds = since(closing);
  g.close_stopped = !again->running();
  g.close_early = again->reached() < g.replay.frames && !again->done();
  {
    ReplayPlayer p(g.replay);
    const ReplaySeek::Seek s = again->seek(0, m, p);
    g.close_refused = !s.ok && !s.problem.empty();
  }
  again.reset();
  const auto first_closing = Clock::now();
  seek->close();
  g.first_close_seconds = since(first_closing);
  g.states_gone = seek->stats().states == 0 && !seek->running();
  seek.reset();
}

}  // namespace

void replay_seek_selftests(SelftestLog &log, const Options &options, const std::string &game_id) {
  // Ibara's steps have the plain names; the other games' end in their short name.
  const std::string tail_name = game_id == "ibara" ? "" : game_id == "ibarablk" ? "-blk" : "-pink";
  SelftestLog::Step places{"replay-seek" + tail_name, false, "", ""};
  SelftestLog::Step moments{"replay-seek-moments" + tail_name, false, "", ""};
  SelftestLog::Step closing{"replay-seek-close" + tail_name, false, "", ""};
  SelftestLog::Step thin{"replay-seek-thin" + tail_name, false, "", ""};
  if (!options.game) {
    for (auto *s : {&places, &moments, &closing, &thin}) {
      s->note = "no ROM set given";
      log.steps.push_back(*s);
    }
    return;
  }
  std::error_code ec;
  const std::filesystem::path data = options.data / ("selftest-replay-seek" + tail_name);
  std::filesystem::remove_all(data, ec);
  const char *roms = SDL_getenv("ROSEGARDEN_SELFTEST_ROMS");
  std::vector<std::unique_ptr<GameSeek>> run;
  std::string skipped;
  for (const GameDesc &g : games()) {
    if (!g.playable || g.id != game_id) continue;
    const bool given = &g == &default_game();
    const std::filesystem::path set = given ? *options.game
                                      : roms && *roms ? path_from_utf8(roms) / (std::string(g.mame_set) + ".zip")
                                                      : std::filesystem::path();
    if (set.empty() || (!given && !std::filesystem::is_regular_file(set, ec))) {
      skipped = set.empty() ? "skipped: ROSEGARDEN_SELFTEST_ROMS is not set, so no set of this game is known"
                            : "skipped: there is no " + path_to_utf8(set.filename()) + " in " + roms;
      continue;
    }
    auto r = std::make_unique<GameSeek>();
    r->game = &g;
    r->set = set;
    run.push_back(std::move(r));
  }
  if (run.empty()) {  // the game's set is not at hand
    for (auto *st : {&places, &moments, &closing, &thin}) {
      st->ok = true;
      st->note = skipped.empty() ? "skipped: no such game" : skipped;
      log.steps.push_back(*st);
    }
    return;
  }
  const auto started = Clock::now();
  for (auto &g : run) seek_game(*g, data);
  const double took = since(started);

  bool places_ok = !run.empty(), moments_ok = !run.empty(), closing_ok = !run.empty(), thin_ok = !run.empty();
  constexpr int kW = ibara::Machine::kScreenHeight, kH = ibara::Machine::kScreenWidth, kGap = 8;
  size_t across = 1;
  for (const auto &g : run) across = std::max(across, g->pictures.size());
  const int sheet_w = static_cast<int>(across) * (kW + kGap) + kGap;
  const int sheet_h = static_cast<int>(run.size()) * (kH + kGap) + kGap;
  std::vector<uint32_t> sheet(static_cast<size_t>(sheet_w) * std::max(1, sheet_h), 0x141020);
  int row = 0;
  for (const auto &gp : run) {
    const GameSeek &g = *gp;
    const std::string name = std::string(g.game->title_en) + ": ";
    if (!g.problem.empty()) {
      places_ok = moments_ok = closing_ok = thin_ok = false;
      for (auto *s : {&places, &moments, &closing, &thin}) s->note += (s->note.empty() ? "" : "; ") + name + g.problem;
      ++row;
      continue;
    }
    // replay-seek
    {
      std::string wrong;
      if (!g.early_refused) wrong += "a seek past the worker was not refused with how far it had got; ";
      if (!g.early_left) wrong += "that seek changed the board; ";
      if (!g.zero_early_fair) wrong += "frame 0 asked for at once on opening: " + g.zero_early + "; ";
      if (g.places_ok != kPlaces) wrong += std::to_string(kPlaces - g.places_ok) + " places wrong: " + g.places_wrong + "; ";
      const ReplaySeek::Stats &s = g.stats;
      if (!s.interp_frames || !s.cold_frames) wrong += "the worker tried neither engine after a state; ";
      auto ms = [](double seconds, uint64_t frames) {
        return frames ? 1000 * seconds / static_cast<double>(frames) : 0.0;
      };
      char trials[400];
      std::snprintf(trials, sizeof trials,
                    "the worker's trials: a frame after a state %.2f ms on the interpreter, %.2f ms on a recompiler "
                    "made afresh (%llu frames each, its thread's CPU), so %d of %d seeks played theirs on the "
                    "interpreter, %.2f ms a frame (by the clock), and the compared frames after them, on a fresh "
                    "recompiler with their CRCs, %.2f ms",
                    ms(s.interp_seconds, s.interp_frames), ms(s.cold_seconds, s.cold_frames),
                    static_cast<unsigned long long>(s.interp_frames), g.interpreted, kPlaces,
                    ms(g.seek_seconds, g.seek_frames), ms(g.cold_seconds, g.cold_frames));
      char b[1800];
      std::snprintf(b, sizeof b,
                    "%llu frames (%s timing, %s); before the worker had got there a seek to the end was refused at frame "
                    "%llu; %d of %d places alike for %llu frames from each; seeks %.3f s at most (%.3f s of the "
                    "thread's CPU: %.3f s putting the state together, %.3f s loading it, %.3f s playing %llu frames on), "
                    "%.3f s on average, %.3f to %.3f s allowed (400 frames: the recording's took %.2f ms each, the "
                    "compared ones after a seek up to %.2f ms; never over %.1f s), in the start-up %.3f "
                    "s of CPU at most; %s; %zu states kept of %llu made "
                    "(%llu early, for frames dearer than play), every %llu frames away from the moments, the widest gap "
                    "%llu, %s in %zu pieces for %s of states (each %s; new in each %s, %s compressed); the worker took "
                    "%.1f s (%.0f frames a second, %.0f%% of it keeping states, %.0f%% in save_state), the recording "
                    "%.1f s",
                    static_cast<unsigned long long>(g.replay.frames),
                    g.replay.cpu_timing == ibara::Machine::CpuTiming::cache ? "cache" : "interpreter", g.engine.c_str(),
                    static_cast<unsigned long long>(g.early_reached), g.places_ok, kPlaces,
                    static_cast<unsigned long long>(kCompared), g.worst_clock, g.worst_cpu, g.worst_unpack, g.worst_load,
                    g.worst_play, static_cast<unsigned long long>(g.worst_from), g.sum_clock / kPlaces, g.limit_least,
                    g.limit_most, 1000 * g.frame_cpu, 1000 * g.after_cpu_most, kSeekCap, g.start_cpu, trials, s.states,
                    static_cast<unsigned long long>(s.saved),
                    static_cast<unsigned long long>(s.dear), static_cast<unsigned long long>(s.spacing),
                    static_cast<unsigned long long>(s.widest), mb(s.bytes).c_str(), s.pieces, mb(s.raw).c_str(),
                    mb(s.state_size).c_str(), mb(s.saved ? s.fresh_raw / s.saved : 0).c_str(),
                    mb(s.saved ? s.fresh_bytes / s.saved : 0).c_str(), s.play_seconds,
                    s.play_seconds > 0 ? static_cast<double>(g.replay.frames) / s.play_seconds : 0.0,
                    s.play_seconds > 0 ? 100.0 * s.save_seconds / s.play_seconds : 0.0,
                    s.play_seconds > 0 ? 100.0 * s.state_seconds / s.play_seconds : 0.0, g.record_seconds);
      if (!wrong.empty()) places_ok = false;
      places.note += (places.note.empty() ? "" : "; ") + name + (wrong.empty() ? "" : "WRONG: " + wrong) + b +
                     "; the default budget here " + mb(g.budget) + "; frame 0 asked for at once on opening: " +
                     g.zero_early;
    }
    // replay-seek-thin
    {
      std::string wrong = g.small_wrong;
      const ReplaySeek::Stats &s = g.small;
      const ReplaySeek::Options d;
      if (s.bytes > kSmallBudget) wrong += "it kept " + mb(s.bytes) + ", over its budget; ";
      if (s.spacing <= d.every) wrong += "it did not thin; ";
      // Each moment worth a state of its own has it, and the last state before it is at most `every` frames back (as
      // the unthinned grid had it): both outrank every state of the grid, however far it has thinned.
      int dense = 0, own = 0, with_own = 0;
      uint64_t widest_before = 0;
      for (const Moment &x : g.found) {
        if (x.kind == MomentKind::kLifeLost || x.kind == MomentKind::kBomb || x.kind == MomentKind::kExtend) continue;
        ++own;
        const bool has = std::binary_search(g.small_kept.begin(), g.small_kept.end(), x.frame);
        if (has) ++with_own;
        const auto before = std::lower_bound(g.small_kept.begin(), g.small_kept.end(), x.frame);
        const uint64_t gap = before == g.small_kept.begin() ? x.frame : x.frame - *(before - 1);
        widest_before = std::max(widest_before, gap);
        if (has && gap <= d.every) ++dense;
        else if (wrong.size() < 400)
          wrong += std::string(moment_name(x.kind)) + " at " + std::to_string(x.frame) + ": " +
                   (has ? "" : "no state there, ") + "the state before it " + std::to_string(gap) + " frames back; ";
      }
      if (dense != own) thin_ok = false;
      if (g.small_ok != kSmallPlaces)
        wrong += std::to_string(kSmallPlaces - g.small_ok) + " of its places wrong; ";
      if (g.near_ok != g.near_count || g.near_count == 0)
        wrong += std::to_string(g.near_count - g.near_ok) + " of " + std::to_string(g.near_count) +
                 " seeks at and just before the moments wrong: " + g.near_wrong;
      char b[1200];
      std::snprintf(b, sizeof b,
                    "with a budget of %s: %s kept in %zu states of %llu made, every %llu frames away from the moments "
                    "(the widest gap %llu); %d of the %d moments worth a state have their own, the state before each "
                    "at most %llu frames back (%llu allowed); %d of %d seeks to them and to the frame before each "
                    "exact, alike for %llu frames after, and within %.3f to %.3f s as the replay-seek step allows (%.3f "
                    "s of the thread's CPU at most); %d of %d random places alike from it "
                    "for %llu frames, the slowest seek %.3f s (not held: far from a moment it plays from the thinned "
                    "grid)",
                    mb(kSmallBudget).c_str(), mb(s.bytes).c_str(), s.states, static_cast<unsigned long long>(s.saved),
                    static_cast<unsigned long long>(s.spacing), static_cast<unsigned long long>(s.widest), with_own,
                    own, static_cast<unsigned long long>(widest_before), static_cast<unsigned long long>(d.every),
                    g.near_ok, g.near_count, static_cast<unsigned long long>(kCompared / 2), g.near_limit_least,
                    g.near_limit_most, g.near_worst, g.small_ok, kSmallPlaces,
                    static_cast<unsigned long long>(kCompared / 2), g.random_worst);
      if (!wrong.empty()) thin_ok = false;
      thin.note += (thin.note.empty() ? "" : "; ") + name + (wrong.empty() ? "" : "WRONG: " + wrong) + b;
    }
    // replay-seek-moments
    {
      std::string wrong;
      if (g.found != g.straight_moments) {
        wrong += "the worker found " + std::to_string(g.found.size()) + " moments and the straight playback " +
                 std::to_string(g.straight_moments.size());
        for (size_t i = 0; i < std::min(g.found.size(), g.straight_moments.size()); ++i)
          if (!(g.found[i] == g.straight_moments[i])) {
            wrong += ", first apart at " + std::to_string(i);
            break;
          }
        wrong += "; ";
      }
      int unconfirmed = 0;
      for (const Moment &x : g.found)
        if (std::string why = confirm(g, x); !why.empty() && unconfirmed++ < 4)
          wrong += std::string(moment_name(x.kind)) + " at " + std::to_string(x.frame) + ": " + why + "; ";
      if (const std::string miss = missing(g, g.found); !miss.empty()) wrong += "not found: " + miss + "; ";
      int counts[static_cast<size_t>(MomentKind::kCount)] = {};
      for (const Moment &x : g.found) counts[static_cast<size_t>(x.kind)]++;
      for (MomentKind k : {MomentKind::kCredit, MomentKind::kBoss, MomentKind::kEnd})
        if (!counts[static_cast<size_t>(k)]) wrong += std::string("no ") + moment_name(k) + "; ";
      if (!counts[static_cast<size_t>(MomentKind::kBossBeaten)] && !counts[static_cast<size_t>(MomentKind::kBossGone)])
        wrong += "no boss's end; ";
      if (!g.file_written || g.from_file != g.found) wrong += "the moments file does not hold them; ";
      if (!g.reopen_from_file || g.reopened != g.found) wrong += "the seek opened again did not have them at once; ";
      std::string list;
      for (size_t k = 0; k < static_cast<size_t>(MomentKind::kCount); ++k)
        if (counts[k]) list += std::string(list.empty() ? "" : ", ") + std::to_string(counts[k]) + " " + moment_name(static_cast<MomentKind>(k));
      if (!wrong.empty()) moments_ok = false;
      moments.note += (moments.note.empty() ? "" : "; ") + name + (wrong.empty() ? "" : "WRONG: " + wrong) +
                      std::to_string(g.found.size()) + " moments (" + list +
                      "), each the game's memory shows, alike from the worker and the straight playback, in the "
                      "moments file, and at once on opening again";
    }
    // replay-seek-close
    {
      std::string wrong;
      if (g.close_seconds > kCloseLimit || !g.close_stopped) wrong += "the thread did not stop at once; ";
      if (!g.close_early) wrong += "it had already finished (nothing to stop); ";
      if (!g.close_refused) wrong += "a seek after closing was not refused; ";
      if (!g.states_gone || g.first_close_seconds > kCloseLimit) wrong += "the first seek's states did not go; ";
      char b[200];
      std::snprintf(b, sizeof b, "closed while playing in %.3f s, its states gone and a seek refused; the done one in %.3f s",
                    g.close_seconds, g.first_close_seconds);
      if (!wrong.empty()) closing_ok = false;
      closing.note += (closing.note.empty() ? "" : "; ") + name + (wrong.empty() ? "" : "WRONG: " + wrong) + b;
    }
    for (size_t i = 0; i < g.pictures.size(); ++i) {
      const int x0 = kGap + static_cast<int>(i) * (kW + kGap), y0 = kGap + row * (kH + kGap);
      for (int y = 0; y < kH; ++y)
        for (int x = 0; x < kW; ++x)
          sheet[static_cast<size_t>(y0 + y) * sheet_w + x0 + x] = g.pictures[i][static_cast<size_t>(y) * kW + x];
    }
    ++row;
  }
  char total[64];
  std::snprintf(total, sizeof total, "; %.0f s in all", took);
  places.note += total;
  const std::string shot = "replay-seek" + tail_name + ".png";
  if (ibara::write_png(log.out / shot, sheet, sheet_w, sheet_h)) places.shot = shot;
  places.ok = places_ok;
  moments.ok = moments_ok;
  closing.ok = closing_ok;
  thin.ok = thin_ok;
  log.steps.push_back(places);
  log.steps.push_back(moments);
  log.steps.push_back(closing);
  log.steps.push_back(thin);
}

// Its groups, registered for run_selftest (selftest_groups.h).
namespace {
[[maybe_unused]] const bool kGroup = selftest_group("replay-seek", 420, [](SelftestRun &r) {
  replay_seek_selftests(r.log, r.options, "ibara");
});
[[maybe_unused]] const bool kBlkGroup = selftest_group("replay-seek-blk", 430, [](SelftestRun &r) {
  replay_seek_selftests(r.log, r.options, "ibarablk");
});
[[maybe_unused]] const bool kPinkGroup = selftest_group("replay-seek-pink", 440, [](SelftestRun &r) {
  replay_seek_selftests(r.log, r.options, "pinkswts");
});
}  // namespace

}  // namespace rg
