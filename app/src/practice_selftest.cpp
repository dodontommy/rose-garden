// The practice engine's self-test (practice.h; docs/notes/findings.md, "Practice"): the groups `practice` and
// `practice-boss` (its one step, practice-boss: running a stage on to its boss takes the most time). No start of the
// program (practice draws nothing yet): the machine alone, as practice runs it, on the recompiler, cache timing, for
// each game whose set is at hand (Ibara's is the self-test's; the others' zips are looked for in
// ROSEGARDEN_SELFTEST_ROMS), each game on threads of its own beside the others, and every practice credit's replay
// played back from power-on on a thread of its own as soon as the credit is done.
//
// - practice-take-over: a credit with scenarios/long-play.toml's presses played straight from power-on to 3,000 frames
//   after its coin and recorded as a replay; that replay taken over at frame 3000 and the same presses given from there
//   as the player's: every frame's work RAM and picture as in the straight credit, the values the gadgets read (score,
//   rank, power, medal, bombs) the same at the frame taken over. Start again goes back to that frame in under a tenth
//   of a second, and the credit played again from there is the same frame for frame.
// - practice-stage-starts: every stage of each game begun by practice, each with its own values, a ship (and Black
//   Label's custom type) by turns and a number of options: the game's own stage counter and scene at the stage's value,
//   the scene the game's own list names; the kinds among the stage's first ten enemies as in a credit that got there by
//   play (stage 1: the straight credit above; later stages: the table below, measured in played credits); each chosen
//   value in the game's memory as written, the frame after and still 150 frames on, against the setup (the rank the one
//   chosen, the shield as chosen and charging a frame at a time); the options and Pink Sweets' power as the game's own
//   pickup counted them, Black Label's option types held, no score from the pickups; the ship and custom type chosen as
//   the game holds them. The values on the game's display: the same start with other lives (and bombs) gives a picture
//   that differs, and only in the bands at the top and foot of the screen where the game shows its stock and bombs.
// - practice-boss: one boss a game (boss_stage), begun at the frame before it comes with all the options: the ship never
//   hit on the way, the boss not there at the frame taken over and there one frame on, the values as chosen; the ship
//   given kBossGrace frames without harm there, counted down to 0 by the game, and in play with its lives through them,
//   nothing pressed; the time it took; the second start of it comes from the state kept in memory, in under a second,
//   at the same machine; its replay played back exactly, and marked.
// - practice-replay-exact: each practice credit's replay (the take-over, every stage start) written as a file's text,
//   read back and played from power-on: the same work RAM and picture at its last frame as the credit had.
// - practice-casual: every practice credit's replay is casual, says what it began as in its head (read back from the
//   text too), and earns nothing (`earns`, which the program's achievements, leaderboards and pace go by).
// - practice-rank-offer: a data folder with the straight credit's replay and a practice one: the rank file made from
//   them holds the straight credit's rank at stage 1's start as the game held it (none from the practice replay); the
//   offer at stage 1 is from the replays, a later stage's from the fixed table; a second update reads no replay again.
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include "app.h"
#include "cpu_time.h"
#include "gadgets.h"
#include "machine_engine.h"
#include "png.h"
#include "practice.h"
#include "selftest_groups.h"
#include "selftest_state.h"
#include "selftest_util.h"
#include "utf8.h"

namespace rg {
namespace {

using Clock = std::chrono::steady_clock;
using B = ibara::Button;
using selftest::hex32;

constexpr uint64_t kCoinAt = 1500;      // the scenarios' coin
constexpr uint64_t kTake = 3000;        // the straight credit's frame the take-over takes over after
constexpr uint64_t kEnd = kTake + 1500;  // its last frame
constexpr uint64_t kAgainPlay = 300;    // frames played again after Start again
constexpr uint64_t kEnemyWindow = 520;  // frames from a stage's first in which its first enemies are read
constexpr uint64_t kShowAt = 150;       // frames after the values were written: read again, and the picture compared
// A stage's first ten enemies, as kinds: in Ibara's and Black Label's stage 4 kinds 0x10 and 0x1F come within frames
// of each other, in an order that follows the ship (a played credit: 10 1F 10 1F; a practice start, the ship left
// where it begins: 1F 1F 1F 10); both are among the first ten either way.
constexpr size_t kFirstEnemies = 10;
constexpr double kAgainMost = 0.1;  // seconds

double since(Clock::time_point t) { return std::chrono::duration<double>(Clock::now() - t).count(); }

// Start again, timed: on the wall clock, and in the CPU this thread spent on it (the self-test's groups share the PC's
// cores, so the wall clock says as much about the others as about this; the player's Start again has the cores to
// itself). Under a tenth of a second in the thread's CPU, or on the wall when the thread's CPU cannot be read. Windows
// counts a thread's CPU in ticks of 15.6 ms, so a quick Start again may read 0 there: 0 read is a time, not "unread".
struct AgainTime {
  std::string error;
  double wall = 0, cpu = 0;
  bool cpu_read = false;
  bool quick() const { return (cpu_read ? cpu : wall) < kAgainMost; }
  std::string said() const {
    char h[80];
    std::snprintf(h, sizeof h, "Start again %.1f ms (%.1f ms of the thread's CPU)", wall * 1000, cpu * 1000);
    return h;
  }
};
AgainTime timed_again(PracticeCredit &c) {
  AgainTime t;
  const double c0 = thread_cpu_seconds();
  const auto w0 = Clock::now();
  t.error = c.again();
  t.wall = since(w0);
  const double c1 = thread_cpu_seconds();
  t.cpu_read = c0 > 0 && c1 > 0;
  t.cpu = t.cpu_read ? c1 - c0 : 0;
  return t;
}

// The kinds among each stage's first ten enemies in credits that got there by play: a credit of long-play's kind
// (fire held in bursts, the stick moved at random), its lives given back, through every stage, its enemy slots read
// each frame from a state a few frames before the stage (findings.md, "Practice", says how). Stage 1 is the straight
// credit's, measured in this self-test.
struct PlayedStage {
  const char *game;
  int stage;
  std::set<uint32_t> kinds;
};
const PlayedStage kPlayed[] = {
    {"ibara", 2, {0x26, 0x4C, 0x06}},    {"ibara", 3, {0x4C, 0x32}},    {"ibara", 4, {0x4C, 0x10, 0x1F}},
    {"ibara", 5, {0x4C, 0x0D}},          {"ibara", 6, {0x43, 0x4C, 0x13}},
    {"ibarablk", 2, {0x26, 0x4C, 0x06}}, {"ibarablk", 3, {0x4C, 0x32}}, {"ibarablk", 4, {0x4C, 0x10, 0x1F}},
    {"ibarablk", 5, {0x4C, 0x0D}},       {"ibarablk", 6, {0x43, 0x4C, 0x13}},
    {"pinkswts", 2, {0x2F}},             {"pinkswts", 3, {0x1C}},       {"pinkswts", 4, {0x58, 0x35, 0x09}},
    {"pinkswts", 5, {0x31}},             {"pinkswts", 6, {0x1E}},       {"pinkswts", 7, {0x51, 0x35, 0x09}},
};
const std::set<uint32_t> *played_kinds(const std::string &game, int stage) {
  for (const PlayedStage &p : kPlayed)
    if (game == p.game && stage == p.stage) return &p.kinds;
  return nullptr;
}

std::string kinds_text(const std::set<uint32_t> &k) {
  std::string s;
  for (const uint32_t v : k) {
    char h[16];
    std::snprintf(h, sizeof h, "%s%02X", s.empty() ? "" : " ", v);
    s += h;
  }
  return "{" + s + "}";
}

// New enemies as a credit goes on: each slot that comes alive, or is used again, after a frame.
struct EnemySeen {
  const GadgetMemory *mem = nullptr;
  std::array<bool, EnemySlot::kSlots> live{};
  std::array<int, EnemySlot::kSlots> gen{};
  std::vector<uint32_t> kinds;  // in the order they came
  std::vector<uint64_t> at;     // and the frames they came
  void frame(const ibara::Machine &m) {
    const EnemySlots s = read_enemies(m, mem);
    for (size_t i = 0; i < s.size(); ++i) {
      const bool l = s[i].live();
      if (l && (!live[i] || gen[i] != s[i].generation)) {
        kinds.push_back(s[i].kind);
        at.push_back(m.frame());
      }
      live[i] = l;
      gen[i] = s[i].generation;
    }
  }
  std::set<uint32_t> first() const {
    return {kinds.begin(), kinds.begin() + static_cast<std::ptrdiff_t>(std::min(kinds.size(), kFirstEnemies))};
  }
};

// The board's picture, upright (240 x 320).
std::vector<uint32_t> upright(const ibara::Machine &m) {
  constexpr int kW = ibara::Machine::kScreenHeight, kH = ibara::Machine::kScreenWidth;
  const std::vector<uint32_t> &src = m.screen();
  std::vector<uint32_t> out(static_cast<size_t>(kW) * kH, 0);
  if (src.size() != out.size()) return out;
  for (int y = 0; y < kH; ++y)
    for (int x = 0; x < kW; ++x)
      out[static_cast<size_t>(y) * kW + x] =
          src[static_cast<size_t>(x) * ibara::Machine::kScreenWidth + (ibara::Machine::kScreenWidth - 1 - y)];
  return out;
}

// A sheet of upright pictures, `columns` a row.
struct Sheet {
  static constexpr int kW = 240, kH = 320, kGap = 8;
  int columns = 1, rows = 1;
  std::vector<uint32_t> px;
  Sheet(int c, int r) : columns(c), rows(r), px(static_cast<size_t>(width()) * height(), 0x101018) {}
  int width() const { return columns * (kW + kGap) + kGap; }
  int height() const { return rows * (kH + kGap) + kGap; }
  void put(int col, int row, const std::vector<uint32_t> &pic) {
    if (pic.size() != static_cast<size_t>(kW) * kH || col >= columns || row >= rows) return;
    const int x0 = kGap + col * (kW + kGap), y0 = kGap + row * (kH + kGap);
    for (int y = 0; y < kH; ++y)
      std::copy_n(pic.begin() + static_cast<std::ptrdiff_t>(y) * kW, kW,
                  px.begin() + static_cast<std::ptrdiff_t>(y0 + y) * width() + x0);
  }
  bool write(const std::filesystem::path &f) const { return ibara::write_png(f, px, width(), height()); }
};

// Where two upright pictures differ: how many pixels, and the box round them.
// The bands where the three games show the stock and bombs (upright): the top 40 rows (the stock: Ibara's and Black
// Label's from y 14, Pink Sweets' 12-27) and the foot's 32 (the bombs: from y 300).
constexpr int kTopBand = 40, kFootBand = 320 - 32;
struct Diff {
  int count = 0, left = 240, top = 320, right = -1, bottom = -1;
  int outside = 0;               // of them, outside the bands
  std::vector<uint32_t> marked;  // the first picture, the differing pixels in magenta
};
Diff diff(const std::vector<uint32_t> &a, const std::vector<uint32_t> &b) {
  Diff d;
  d.marked = a;
  if (a.size() != b.size()) return d;
  for (int y = 0; y < 320; ++y)
    for (int x = 0; x < 240; ++x) {
      const size_t i = static_cast<size_t>(y) * 240 + x;
      if ((a[i] & 0xFFFFFF) == (b[i] & 0xFFFFFF)) continue;
      ++d.count;
      if (y >= kTopBand && y < kFootBand) ++d.outside;
      d.left = std::min(d.left, x), d.right = std::max(d.right, x);
      d.top = std::min(d.top, y), d.bottom = std::max(d.bottom, y);
      d.marked[i] = 0xFF00FF;
    }
  return d;
}

// A frame with nothing pressed, as the player's credit records it.
void run_free(ibara::Machine &m, Replay &rec) {
  for (int b = 0; b < kButtons; ++b) m.set_button(static_cast<B>(b), false);
  rec.note(m);
  m.run_frame();
}

// A frame with long-play's presses (from its coin at 1500), recorded.
void run_long_play(ibara::Machine &m, Replay &rec) {
  const uint64_t f = m.frame() + 1;
  for (int b = 0; b < kButtons; ++b)
    m.set_button(static_cast<B>(b), f >= kCoinAt && long_play_held(static_cast<B>(b), f - kCoinAt));
  rec.note(m);
  m.run_frame();
}

struct Crcs {
  uint32_t ram = 0, picture = 0;
  bool operator==(const Crcs &) const = default;
};
Crcs crcs(const ibara::Machine &m) { return {m.ram_crc(), m.picture_crc()}; }

// A practice credit's replay, kept for practice-replay-exact and practice-casual: what it ended as.
struct Kept {
  std::string what;
  Replay rec;
  Crcs end;
  std::shared_future<std::string> played;  // its replay played back (play_back): what is wrong, or empty
};

// One game's runs.
struct GameRun {
  const GameDesc *game = nullptr;
  const PracticeGame *pg = nullptr;
  PracticeBoard board;
  std::string problem;
  // practice-take-over
  struct {
    bool ok = false;
    std::string note;
    Replay straight;
    uint32_t stage1_rank = 0;  // the rank as stage 1 began, in the straight credit
    std::set<uint32_t> stage1_kinds;
    std::vector<uint32_t> last_straight, last_taken;
    Replay practice;  // the take-over's recording
  } take;
  // practice-rank-offer
  bool rank_ok = false;
  std::string rank_note = "not run";
  // practice-stage-starts
  struct Stage {
    int stage = 0;
    bool ok = false;
    std::string note;
    std::vector<uint32_t> picture, picture_b;
    Diff shown;
    std::set<uint32_t> kinds;  // among its first enemies
  };
  std::vector<Stage> stages;     // the game's stages, the first first (two threads fill them: odd and even)
  double stages_seconds[2] = {};  // each thread's
  // practice-boss
  struct {
    bool ok = false;
    std::string note;
    std::vector<uint32_t> picture;
  } boss;
  std::vector<Kept> kept;  // every practice credit's replay
  std::mutex kept_lock;
  // practice-replay-exact
  std::vector<std::string> replay_wrong;
  int replays_played = 0;
};

// A board powered on as the replay's was.
std::unique_ptr<ibara::Machine> fresh_board(const PracticeBoard &b, const Replay &r) {
  auto m = std::make_unique<ibara::Machine>(b.roms, r.clock);
  m->set_sound_recording(true);
  m->set_cpu_timing(r.cpu_timing);
  if (b.engine) b.engine(*m);
  m->set_eeprom(r.eeprom);
  return m;
}

// The replay of a practice credit written as a file's text, read back and played from power-on on a board of its own:
// what is wrong with it, or an empty string.
std::string play_back(const PracticeBoard &board, const std::string &what, const Replay &rec, Crcs end) {
  Replay r;
  if (std::string e = parse_replay(replay_text(rec, false), r); !e.empty()) return what + ": not read back: " + e;
  if (r.pokes.size() != rec.pokes.size() || r.practice != rec.practice || r.frames != rec.frames)
    return what + ": read back different";
  auto m = fresh_board(board, r);
  ReplayPlayer p(r);
  while (m->frame() < r.frames) {
    p.apply(*m);
    m->run_frame();
  }
  if (!(crcs(*m) == end)) return what + ": frame " + std::to_string(r.frames) + " differs";
  return {};
}

// Keeps a practice credit's replay as it stands, and starts playing it back beside the rest.
void keep(GameRun &g, std::string what, const Replay &rec, const ibara::Machine &m) {
  Kept k{std::move(what), rec, crcs(m), {}};
  k.played = std::async(std::launch::async, play_back, std::cref(g.board), k.what, k.rec, k.end).share();
  std::lock_guard<std::mutex> l(g.kept_lock);
  g.kept.push_back(std::move(k));
}

// --- practice-take-over --------------------------------------------------------------------------------------------

void take_over(GameRun &g) {
  auto &t = g.take;
  std::string wrong;
  auto add = [&](const std::string &w) { wrong += (wrong.empty() ? "" : "; ") + w; };
  // Straight, recorded, its frames from kTake kept.
  auto m = std::make_unique<ibara::Machine>(g.board.roms, g.board.clock);
  m->set_sound_recording(true);
  m->set_cpu_timing(g.board.timing);
  g.board.engine(*m);
  Replay &rec = t.straight;
  rec.begin(g.game->id, g.board.clock, m->eeprom());
  rec.cpu_timing = g.board.timing;
  const GadgetMemory *gm = gadget_memory(g.game->id);
  EnemySeen seen{gm};
  const int first = (g.pg->counter_first) & 0xFF;
  uint64_t stage1 = 0;
  int counter_before = -1;
  std::vector<Crcs> straight;
  PlayReading at_take;
  uint32_t rank_at_take = 0;
  while (m->frame() < kEnd) {
    run_long_play(*m, rec);
    const uint32_t counter = m->work_ram()[g.pg->counter - ibara::Machine::kWorkRamBase];
    // Stage 1 begins as the counter moves on to its value (from the ship select's, or Pink Sweets' 0xFF).
    const bool entered = static_cast<int>(counter) == first && counter_before == ((first - 1) & 0xFF);
    counter_before = static_cast<int>(counter);
    if (!stage1 && entered) {
      stage1 = m->frame();
      t.stage1_rank = practice_read(*m, *g.pg).rank;
    }
    if (stage1 && m->frame() <= stage1 + kEnemyWindow) seen.frame(*m);
    if (m->frame() == kTake) at_take = read_play(*m, gm), rank_at_take = practice_read(*m, *g.pg).rank;
    if (m->frame() >= kTake) straight.push_back(crcs(*m));
  }
  t.stage1_kinds = seen.first();
  t.last_straight = upright(*m);
  m.reset();
  if (!stage1) add("the straight credit did not reach stage 1");

  // Taken over at kTake, the same presses from there.
  PracticeCredit c;
  if (std::string e = practice_take_over(g.board, rec, kTake, c, "take over at 3000"); !e.empty()) {
    t.note = "the take-over failed: " + e;
    return;
  }
  ibara::Machine &tm = *c.machine;
  if (tm.frame() != kTake) add("the board was at frame " + std::to_string(tm.frame()));
  if (!(crcs(tm) == straight[0])) add("the board at the frame taken over is not the straight credit's");
  const PlayReading now = read_play(tm, gm);
  const uint32_t rank_now = practice_read(tm, *g.pg).rank;
  char values[200];
  std::snprintf(values, sizeof values, "score %u, rank %06X, power %d, medal step %d, bombs %d+%d, lives %d", now.score,
                rank_now, now.power, now.medal_step, now.bombs, now.pieces, now.lives);
  if (now.score != at_take.score || rank_now != rank_at_take || now.power != at_take.power ||
      now.medal_step != at_take.medal_step || now.bombs != at_take.bombs || now.pieces != at_take.pieces ||
      now.lives != at_take.lives)
    add(std::string("the values differ from the straight credit's (") + values + ")");
  if (now.score == 0) add("no score at the frame taken over (the credit was not played)");
  auto play_on = [&](uint64_t last, const char *what) {
    int bad = 0;
    uint64_t first_bad = 0;
    while (tm.frame() < last) {
      run_long_play(tm, c.recording);
      if (!(crcs(tm) == straight[tm.frame() - kTake]) && !bad++) first_bad = tm.frame();
    }
    if (bad) add(std::string(what) + ": " + std::to_string(bad) + " frames differ from the straight credit's, from " +
                 std::to_string(first_bad));
  };
  play_on(kEnd, "taken over");
  t.last_taken = upright(tm);
  keep(g, "take-over", c.recording, tm);
  // Start again: back at kTake at once, and the same again.
  const AgainTime again = timed_again(c);
  if (!again.error.empty()) add("Start again failed: " + again.error);
  if (tm.frame() != kTake || !(crcs(tm) == straight[0])) add("Start again did not bring back the frame taken over");
  if (!again.quick()) add("too slow: " + again.said());
  if (c.recording.frames != kTake || !c.recording.casual) add("Start again did not bring back the recording");
  play_on(kTake + kAgainPlay, "played again");
  char took[64];
  std::snprintf(took, sizeof took, "made in %.2f s; ", c.made_seconds);
  t.ok = wrong.empty();
  t.note = (t.ok ? std::string("frames ") + std::to_string(kTake + 1) + "-" + std::to_string(kEnd) +
                       " alike in work RAM and picture to the straight credit's; at the frame taken over " + values +
                       " as there; Start again back to it and " + std::to_string(kAgainPlay) + " frames alike again"
                 : "WRONG: " + wrong) +
           "; " + took + again.said();
  t.practice = c.recording;
}

// --- practice-rank-offer -------------------------------------------------------------------------------------------

// In `data` (a folder of the self-test's own): the straight credit's replay and the take-over's, the rank file made from
// them, read back, offered, made again and after a replay is deleted.
void rank_check(GameRun &g, const std::filesystem::path &data) {
  std::error_code ec;
  std::string w;
  const std::string id = g.game->id;
  const std::filesystem::path dir = replays_dir(data, id);
  Replay plain = g.take.straight;
  plain.recorded = "2026-12-18T06:12:00";
  std::filesystem::path written, written_practice;
  std::string e = save_replay(dir, plain, {}, written);
  Replay prac = g.take.practice;
  prac.recorded = "2026-12-18T06:13:00";
  if (e.empty()) e = save_replay(dir, prac, {}, written_practice);
  if (!e.empty()) w = "the replays could not be written: " + e;
  int asked = 0;
  RankFile file;
  if (w.empty()) {
    e = update_rank_file(data, id, g.board, file, [&asked] {
      ++asked;
      return false;
    });
    if (!e.empty()) w = "the rank file: " + e;
  }
  RankFile back;
  const std::string read_back = back.load(RankFile::path(data, id));
  const std::vector<RankMoment> moments = back.all();
  const std::string plain_name = path_to_utf8(written.filename());
  bool stage1 = false, extra = false;
  for (const RankMoment &mo : moments) {
    if (mo.stage == 1 && !mo.boss && mo.rank == g.take.stage1_rank)
      stage1 = true;
    else
      extra = true;
  }
  if (w.empty()) {
    if (!read_back.empty() || back.replays() != 2 || !back.has(plain_name))
      w = "the file read back holds " + std::to_string(back.replays()) + " replays" +
          (read_back.empty() ? "" : " (" + read_back + ")");
    else if (!stage1)
      w = "stage 1's rank in the straight credit, " + hex32(g.take.stage1_rank) + ", is not in the file";
    else if (extra)
      w = "the file holds moments the replays did not reach (or the practice replay's)";
    else if (asked == 0)
      w = "the replays were not played";
  }
  const RankOffer o1 = rank_offer(moments, id, 1, false);
  const RankOffer o3 = rank_offer(moments, id, 3, false);
  const RankOffer o3b = rank_offer(moments, id, 3, true);
  if (w.empty() && (!o1.known || !o1.from_replays || o1.replays != 1 || o1.usual != g.take.stage1_rank ||
                    o1.lowest != o1.usual || o1.highest != o1.usual))
    w = "the offer at stage 1 is not the replay's rank";
  if (w.empty() && (!o3.known || o3.from_replays || !o3b.known || o3b.from_replays))
    w = "no offer from the table at stage 3";
  // Again: nothing new, nothing played.
  if (w.empty()) {
    int asked_again = 0;
    RankFile again;
    e = update_rank_file(data, id, g.board, again, [&asked_again] {
      ++asked_again;
      return false;
    });
    // `stop` is asked once at the end of every update, before the file drops replays no longer there.
    // Each way it can fail said apart: the file not saved (or not read), a replay not listed, one read again.
    if (!e.empty())
      w = "the second update gave an error: " + e;
    else if (again.replays() != 2 || asked_again > 1)
      w = "the second update read the replays again (" + std::to_string(again.replays()) + " in the file, asked " +
          std::to_string(asked_again) + " times whether to stop)";
    // A replay gone is dropped from the file.
    std::filesystem::remove(written, ec);
    RankFile gone;
    e = update_rank_file(data, id, g.board, gone);
    if (w.empty() && (!e.empty() || gone.replays() != 1 || gone.has(plain_name)))
      w = "a replay deleted stays in the file" + (e.empty() ? std::string() : ": " + e);
  }
  g.rank_ok = w.empty();
  g.rank_note = w.empty() ? "the straight credit's rank at stage 1's start " + hex32(o1.usual).substr(2) +
                                " read from its replay into practice-ranks.txt and offered (the practice replay gave "
                                "none); stage 3's from the table, " +
                                hex32(o3.usual).substr(2) + " at its start and " + hex32(o3b.usual).substr(2) +
                                " at its boss; a second update played no replay, and a deleted one left the file"
                          : "WRONG: " + w;
}

// --- practice-stage-starts -----------------------------------------------------------------------------------------

// Each stage its own values, the ship and custom type by turns; `other` changes only the lives and bombs (the stock and
// bombs drawn in the game's bands; the options, in the play field, stay the same).
PracticeSetup setup_for(const PracticeGame &g, int stage, bool other) {
  PracticeSetup s;
  s.stage = stage;
  s.ship = (stage - 1) % g.ships;
  if (g.customs) s.custom = (stage - 1) % g.customs;
  s.lives = 1 + stage % 3 + (other ? 2 : 0);
  if (g.has(PracticeValue::kBombs)) s.bombs = stage % 3 + (other ? 1 : 0);
  if (g.has(PracticeValue::kPieces)) s.pieces = 3 * stage;
  if (g.has(PracticeValue::kPower)) s.power = stage % (g.most_power + 1);
  if (g.has(PracticeValue::kMedal)) s.medal = 2 * stage;
  if (g.has(PracticeValue::kShield)) s.shield = 0x10 * stage;
  // Stage 1 none, then 1 up to the most, round again.
  if (g.has(PracticeValue::kOptions)) s.options = (stage - 1) % (g.most_options + 1);
  if (g.has(PracticeValue::kOptionType) && s.options.value_or(0) > 0) s.option_type = stage % g.option_types;
  s.rank = 0x800000u - 0x40000u * static_cast<uint32_t>(stage);
  return s;
}

// The rank the game should hold as chosen: never easier than the ceiling it holds (practice_set_values).
uint32_t rank_chosen(const ibara::Machine &m, const PracticeGame &g, const PracticeSetup &s) {
  uint32_t ceiling = 0xFFFFFF;
  if (g.rank_ceiling) {
    const uint8_t *w = &m.work_ram()[g.rank_ceiling - ibara::Machine::kWorkRamBase];
    ceiling = static_cast<uint32_t>(w[0]) << 24 | static_cast<uint32_t>(w[1]) << 16 | static_cast<uint32_t>(w[2]) << 8 | w[3];
  }
  return std::min({*s.rank, ceiling, 0xFFFFFFu});
}

// The values read back against those chosen: `wrong` gets what is not. `frames`: frames run since they were written;
// in them the game may take the rank on (16 a frame, and for what it shoots), and the shield charges by one a frame
// (Pink Sweets, the shot not pressed: findings.md, "Gadgets for Black Label and Pink Sweets"), to its full 0x80.
void check_values(const PracticeValues &v, const PracticeGame &g, const PracticeSetup &s, uint32_t rank_want,
                  int frames, const char *when, std::string &wrong) {
  for (int i = 0; i < static_cast<int>(PracticeValue::kCount); ++i) {
    const auto pv = static_cast<PracticeValue>(i);
    const std::optional<int> want = s.value(pv);
    if (!want || !g.has(pv)) continue;
    const int got = v.get(pv);
    bool ok = got == *want;
    std::string wanted = std::to_string(*want);
    if (pv == PracticeValue::kShield) {
      const int top = std::min(*want + frames, g.most_shield);
      ok = got >= std::min(*want + frames - 2, top) && got <= top;
      wanted = std::to_string(top);
    }
    if (pv == PracticeValue::kRank) {
      const uint32_t room = 0x700u * static_cast<uint32_t>(frames + 1);
      ok = v.rank <= rank_want && v.rank + room >= rank_want;
      wanted = hex32(rank_want);
    }
    if (!ok)
      wrong += std::string(wrong.empty() ? "" : "; ") + practice_value_name(pv) + " " +
               (pv == PracticeValue::kRank ? hex32(v.rank) : std::to_string(got)) + " " + when + ", not " + wanted;
  }
}

// The odd stages (`half` 0) or the even (1), into g.stages (sized for them all before), each half with its own kept
// entries (a ship's first stage entry is played once in each).
void stage_starts(GameRun &g, int half) {
  const auto t0 = Clock::now();
  const PracticeGame &pg = *g.pg;
  const GadgetMemory *gm = gadget_memory(g.game->id);
  PracticeKeep keep_entries;
  for (int stage = 1 + half; stage <= pg.stages; stage += 2) {
    GameRun::Stage st;
    st.stage = stage;
    std::string wrong;
    auto add = [&](const std::string &w) { wrong += (wrong.empty() ? "" : "; ") + w; };
    std::vector<uint32_t> pictures[2];
    std::string said;
    for (int other = 0; other < 2; ++other) {
      const PracticeSetup s = setup_for(pg, stage, other == 1);
      PracticeCredit c;
      PracticeReport rep;
      if (std::string e = practice_start(g.board, g.game->id, s, c, &rep, &keep_entries); !e.empty()) {
        add("the start failed: " + e);
        break;
      }
      ibara::Machine &m = *c.machine;
      const PracticeValues before = practice_read(m, pg);  // as written, before a frame ran
      const Crcs at_start = crcs(m);
      const uint32_t rank_want = rank_chosen(m, pg, s);
      // The counter and scene, as the game holds them at the stage's first frame.
      const int want_counter = (pg.counter_first + stage - 1) & 0xFF;
      PracticeValues after{};
      if (other == 0) {
        if (before.stage_counter != want_counter)
          add("the stage counter is " + std::to_string(before.stage_counter) + ", not " + std::to_string(want_counter));
        if (rep.scenes.size() < static_cast<size_t>(stage) || before.scene != rep.scenes[static_cast<size_t>(stage - 1)])
          add("the scene is " + std::to_string(before.scene) + ", not the list's");
        if (pg.ship_step && (rep.ship_chosen != s.ship || before.ship != s.ship))
          add("ship " + std::to_string(before.ship) + " was taken, not " + std::to_string(s.ship));
        if (pg.customs && (rep.custom_chosen != s.custom || before.custom != s.custom))
          add("custom type " + std::to_string(before.custom) + " was taken, not " + std::to_string(s.custom));
        if (!c.recording.casual || c.recording.practice != "stage " + std::to_string(stage))
          add("the recording is not marked casual practice");
        // The options (and power items) were put on the ship, and taken by the game's own pickup in the frame before
        // the values: the game's own counts (checked with the values) and, in Black Label, the types it holds.
        const int items = s.options.value_or(0) + (pg.power_items ? s.power.value_or(0) : 0);
        if (rep.items != items) add(std::to_string(rep.items) + " items put on the ship, not " + std::to_string(items));
        if (pg.option_held) {
          int held = 0;
          for (uint32_t t = 0; t < 7; ++t) held += m.work_ram()[pg.option_held + 4 * t + 3 - ibara::Machine::kWorkRamBase] != 0;
          if (held != s.options.value_or(0)) add("the game holds " + std::to_string(held) + " option types");
        }
        // A pickup that gave score instead (an option past the most) would show here: no credit scores before its stage.
        const uint8_t *sc = &m.work_ram()[pg.player + gm->score - ibara::Machine::kWorkRamBase];
        if (sc[0] | sc[1] | sc[2] | sc[3]) add("the score is not 0 at the start");
        check_values(before, pg, s, rank_want, 0, "as written", wrong);
      }
      EnemySeen seen{gm};
      seen.frame(m);  // those there at the stage's first frame
      const uint64_t from = rep.stage_frame;
      run_free(m, c.recording);
      seen.frame(m);
      if (other == 0) {
        after = practice_read(m, pg);
        check_values(after, pg, s, rank_want, 1, "the frame after", wrong);
      }
      while (m.frame() < c.start_frame + kShowAt) {
        run_free(m, c.recording);
        seen.frame(m);
      }
      pictures[other] = upright(m);
      const PracticeValues later = practice_read(m, pg);
      if (other == 0) check_values(later, pg, s, rank_want, static_cast<int>(kShowAt), "150 frames on", wrong);
      if (other == 1) break;
      while (m.frame() < from + kEnemyWindow) {
        run_free(m, c.recording);
        seen.frame(m);
      }
      // The first enemies.
      // Stage 1's are compared with the straight credit's once it has run (practice_selftests).
      const std::set<uint32_t> got = seen.first();
      st.kinds = got;
      const std::set<uint32_t> *played = played_kinds(g.game->id, stage);
      if (stage > 1 && (!played || played->empty())) {
        add("no played credit's enemies to compare with");
      } else if (stage > 1 && got != *played) {
        add("its first enemies' kinds are " + kinds_text(got) + ", a played credit's " + kinds_text(*played));
      }
      std::string order;
      for (size_t i = 0; i < std::min<size_t>(seen.kinds.size(), 12); ++i) {
        char k[24];
        std::snprintf(k, sizeof k, " %llu:%02X", static_cast<unsigned long long>(seen.at[i] - from), seen.kinds[i]);
        order += k;
      }
      keep(g, "stage " + std::to_string(stage), c.recording, m);
      // Start again: the frame the values were written, at once.
      const AgainTime again = timed_again(c);
      if (!again.error.empty() || m.frame() != c.start_frame || !(crcs(m) == at_start))
        add("Start again did not bring back the stage's start");
      if (!again.quick()) add("too slow: " + again.said());
      char h[400];
      std::snprintf(h, sizeof h,
                    "counter %d scene %d (list:", before.stage_counter, before.scene);
      said = h;
      for (const int sc : rep.scenes) said += " " + std::to_string(sc);
      std::snprintf(h, sizeof h,
                    "), begun at frame %llu (place moved at %llu), ship %d custom %d, first enemies' kinds %s; %d items "
                    "put at %llu, taken by the game in %d frames; the frame after: lives %d bombs %d pieces %d power %d "
                    "medal %d shield %d options %d of type %d, rank %06X (chosen %06X); ",
                    static_cast<unsigned long long>(rep.stage_frame),
                    static_cast<unsigned long long>(rep.select_frame), rep.ship_chosen, rep.custom_chosen,
                    kinds_text(got).c_str(), rep.items, static_cast<unsigned long long>(rep.items_frame),
                    rep.item_frames, after.lives,
                    after.bombs, after.pieces, after.power, after.medal, after.shield, after.options,
                    after.option_type, after.rank, rank_want);
      said += h + again.said();
      said += "; frames in and kinds:" + order;
    }
    // The values on the game's display: the other start's picture differs, in the game's display only.
    if (!pictures[0].empty() && !pictures[1].empty()) {
      st.shown = diff(pictures[0], pictures[1]);
      char h[200];
      std::snprintf(h, sizeof h, "; with other lives/bombs %d pixels differ, x %d-%d, y %d-%d (%d outside the bands)",
                    st.shown.count, st.shown.left, st.shown.right, st.shown.top, st.shown.bottom, st.shown.outside);
      said += h;
      if (st.shown.count == 0) add("the game's display does not show other values");
      if (st.shown.outside) add("the pictures differ outside the game's display of the values");
    }
    st.picture = pictures[0];
    st.picture_b = pictures[1];
    st.ok = wrong.empty();
    st.note = "stage " + std::to_string(stage) + ": " + (st.ok ? said : "WRONG: " + wrong + " (" + said + ")");
    g.stages[static_cast<size_t>(stage - 1)] = std::move(st);
  }
  g.stages_seconds[half] = since(t0);
}

// --- practice-boss -------------------------------------------------------------------------------------------------

// The stage whose boss each game is begun at: stage 2's in Ibara and Black Label (a stage the start moves on to);
// Pink Sweets' stage 1, since its stage 2 runs some 18,000 frames before its boss (stage 1's: about 8,000).
int boss_stage(const PracticeGame &g) { return g.read_in_place ? 1 : 2; }

void boss(GameRun &g) {
  auto &b = g.boss;
  const PracticeGame &pg = *g.pg;
  const GadgetMemory *gm = gadget_memory(g.game->id);
  const int stage = boss_stage(pg);
  std::string wrong;
  auto add = [&](const std::string &w) { wrong += (wrong.empty() ? "" : "; ") + w; };
  PracticeKeep keep_boss;
  PracticeSetup s;
  s.stage = stage;
  s.boss = true;
  s.lives = 3;
  if (pg.has(PracticeValue::kBombs)) s.bombs = 2;
  if (pg.has(PracticeValue::kPower)) s.power = pg.most_power;
  if (pg.has(PracticeValue::kOptions)) s.options = pg.most_options;
  if (pg.has(PracticeValue::kOptionType)) s.option_type = 2;
  s.rank = 0x700000;
  Crcs first{};
  std::string said;
  for (int attempt = 0; attempt < 2; ++attempt) {
    PracticeCredit c;
    PracticeReport rep;
    const auto t0 = Clock::now();
    const double c0 = thread_cpu_seconds();
    if (std::string e = practice_start(g.board, g.game->id, s, c, &rep, &keep_boss); !e.empty()) {
      add("the start failed: " + e);
      break;
    }
    const double took = since(t0);
    const double c1 = thread_cpu_seconds();
    const bool cpu_read = c0 > 0 && c1 > 0;  // 0 read is a time (Windows' ticks of 15.6 ms), not "unread"
    const double cpu = cpu_read ? c1 - c0 : 0;
    ibara::Machine &m = *c.machine;
    if (attempt == 1) {
      if (!c.from_keep) add("the second start was not taken from the state kept");
      if (!(crcs(m) == first)) add("the second start's board differs from the first's");
      // Judged by the thread's CPU, as Start again is (the wall's time is also another program's on a busy PC).
      if ((cpu_read ? cpu : took) >= 1.0) add("the second start took " + std::to_string(took) + " s");
      char h[120];
      std::snprintf(h, sizeof h, "; again from the state kept in %.0f ms (%.0f ms of the thread's CPU), the same board",
                    took * 1000, cpu * 1000);
      said += h;
      break;
    }
    first = crcs(m);
    if (m.frame() + 1 != rep.boss_frame) add("taken over at " + std::to_string(m.frame()) + ", not the frame before");
    if (rep.hits) add("the ship was hit " + std::to_string(rep.hits) + " times on the way");
    if (rep.lives_kept) add("lives were given back " + std::to_string(rep.lives_kept) + " times");
    auto ram8 = [&m](uint32_t a) { return static_cast<int>(m.work_ram()[a - ibara::Machine::kWorkRamBase]); };
    const int guard_at = ram8(pg.player + pg.guard);
    if (guard_at != kBossGrace)
      add("its time without harm is " + std::to_string(guard_at) + " at the frame taken over, not " +
          std::to_string(kBossGrace));
    BossWatch w;
    w.frame(read_enemies(m, gm), read_frame_counter(m, gm));
    const bool there_before = boss_here(w);
    run_free(m, c.recording);
    w.frame(read_enemies(m, gm), read_frame_counter(m, gm));
    const bool there_after = boss_here(w);
    if (there_before) add("the boss was there at the frame taken over");
    if (!there_after) add("the boss did not come the frame after");
    const PracticeValues v = practice_read(m, pg);
    if (v.lives != *s.lives) add("lives " + std::to_string(v.lives));
    if (s.bombs && v.bombs != *s.bombs) add("bombs " + std::to_string(v.bombs));
    if (s.power && v.power != *s.power) add("power " + std::to_string(v.power));
    if (s.options && v.options != *s.options) add("options " + std::to_string(v.options));
    if (s.option_type && v.option_type != *s.option_type) add("option type " + std::to_string(v.option_type));
    const uint32_t rank_want = rank_chosen(m, pg, s);
    if (v.rank > rank_want || v.rank + 0x8000 < rank_want) add("rank " + hex32(v.rank) + ", not " + hex32(rank_want));
    if (v.stage_counter != ((pg.counter_first + stage - 1) & 0xFF)) add("not in stage " + std::to_string(stage));
    // The ship meets the boss in play: through the time without harm it was given (the game counting it down to 0), and
    // at the picture's frame, it is there, in play, its lives as chosen, nothing pressed.
    int guard_end = -1;
    uint64_t lost_at = 0;
    auto in_play = [&] { return ram8(pg.player) == pg.state_on && ram8(pg.player + pg.lives) == *s.lives; };
    while (m.frame() < c.start_frame + kBossGrace + 2) {
      run_free(m, c.recording);
      if (!lost_at && !in_play()) lost_at = m.frame();
      if (m.frame() == c.start_frame + 60) b.picture = upright(m);
    }
    guard_end = ram8(pg.player + pg.guard);
    if (lost_at) add("the ship was out of play (or a life lost) at " + std::to_string(lost_at - c.start_frame) +
                     " frames after the frame taken over");
    if (guard_end != 0) add("its time without harm is " + std::to_string(guard_end) + " at its end, not 0");
    keep(g, "boss " + std::to_string(stage), c.recording, m);
    char h[640];
    std::snprintf(h, sizeof h,
                  "stage %d's boss (core score %u, kind %02X) came at frame %llu, the stage begun at %llu; taken over "
                  "the frame before, not there then and there one frame on, lives %d, power %d, options %d (type %d, "
                  "%d items taken), rank %06X as chosen; the stage run on to it in %.1f s of %.1f, the ship kept from "
                  "harm (its time without harm set again %d times, hit %d times); %d frames without harm at the frame "
                  "taken over, counted down to %d by the game, the ship in play through them, nothing pressed",
                  stage, w.core().score, w.core().kind, static_cast<unsigned long long>(rep.boss_frame),
                  static_cast<unsigned long long>(rep.stage_frame), v.lives, v.power, v.options, v.option_type,
                  rep.items, v.rank, rep.boss_seconds, took, rep.guards, rep.hits, guard_at, guard_end);
    said = h;
  }
  b.ok = wrong.empty();
  b.note = b.ok ? said : "WRONG: " + wrong + " (" + said + ")";
}

// --- practice-replay-exact -----------------------------------------------------------------------------------------

void replays_exact(GameRun &g) {
  std::lock_guard<std::mutex> l(g.kept_lock);
  for (const Kept &k : g.kept) {
    const std::string e = k.played.get();
    ++g.replays_played;
    if (!e.empty()) g.replay_wrong.push_back(e);
  }
}

// --- the group -----------------------------------------------------------------------------------------------------

bool read_set(GameRun &g, const std::filesystem::path &set) {
  RomSetResult r = read_rom_set(set, g.game);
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
    g.board.roms = ibara::Roms::from_files(std::move(r.files.data[0]), std::move(r.files.data[1]),
                                           std::move(r.files.data[2]), r.files.data[3], *machine_game);
  } catch (const ibara::RomError &e) {
    g.problem = e.what();
    return false;
  }
  g.board.clock = {2026, 12, 18, 6, 12, 0, 0};  // the self-test's, so a run repeats
  g.board.timing = ibara::Machine::CpuTiming::cache;
  g.board.engine = [](ibara::Machine &m) { ibara::recomp::use_recompiler(m); };
  return true;
}

// The group `practice` (`boss_group` false): a take-over against the same presses played straight, every stage's
// start, each replay played back, the casual mark and the rank offered; the group `practice-boss`: one boss a game. No
// start: the machine alone, each game whose set is at hand.
void practice_selftests(SelftestLog &log, const Options &options, bool boss_group) {
  auto step = [&log](const char *name, bool ok, std::string note, std::string shot = {}) {
    log.steps.push_back({name, ok, std::move(shot), std::move(note)});
  };
  const std::vector<const char *> names =
      boss_group ? std::vector<const char *>{"practice-boss"}
                 : std::vector<const char *>{"practice-take-over", "practice-stage-starts", "practice-replay-exact",
                                             "practice-casual", "practice-rank-offer"};
  if (!options.game) {
    for (const char *n : names) step(n, false, "no ROM set given");
    return;
  }
  std::error_code ec;
  const char *roms = SDL_getenv("ROSEGARDEN_SELFTEST_ROMS");
  std::vector<std::unique_ptr<GameRun>> runs;
  std::string skipped, unreadable;
  const auto read_from = Clock::now();
  for (const GameDesc &gd : games()) {
    if (!gd.playable) continue;
    const bool given = &gd == &default_game();
    const std::filesystem::path set = given ? *options.game
                                      : roms && *roms ? path_from_utf8(roms) / (std::string(gd.mame_set) + ".zip")
                                                      : std::filesystem::path();
    if (set.empty() || (!given && !std::filesystem::is_regular_file(set, ec))) {
      skipped += std::string(skipped.empty() ? "" : ", ") + gd.title_en;
      continue;
    }
    auto g = std::make_unique<GameRun>();
    g->game = &gd;
    g->pg = practice_game(gd.id);
    if (!g->pg) {
      unreadable += std::string(unreadable.empty() ? "" : "; ") + gd.title_en + ": practice does not know it";
      continue;
    }
    if (!read_set(*g, set)) {
      unreadable += std::string(unreadable.empty() ? "" : "; ") + gd.title_en + ": " + g->problem;
      continue;
    }
    runs.push_back(std::move(g));
  }
  const double reading = since(read_from);
  const auto t0 = Clock::now();
  // Each game's take-over (then its rank file) and its stage starts in two halves side by side (or its boss), each
  // credit's replay played back beside them.
  const std::filesystem::path rank_data = options.data / "selftest-practice";
  std::filesystem::remove_all(rank_data, ec);
  {
    std::vector<std::future<void>> all;
    for (auto &gp : runs) {
      GameRun *g = gp.get();
      if (boss_group) {
        all.push_back(std::async(std::launch::async, boss, std::ref(*g)));
        continue;
      }
      g->stages.resize(static_cast<size_t>(g->pg->stages));
      all.push_back(std::async(std::launch::async, [g, &rank_data] {
        take_over(*g);
        rank_check(*g, rank_data);
      }));
      for (int half = 0; half < 2; ++half) all.push_back(std::async(std::launch::async, stage_starts, std::ref(*g), half));
    }
    for (auto &f : all) f.get();
    for (auto &g : runs) {
      replays_exact(*g);
      // Stage 1's first enemies against the straight credit's, now both are known.
      if (boss_group || g->stages.empty()) continue;
      GameRun::Stage &st = g->stages.front();
      if (g->take.stage1_kinds.empty() || st.kinds != g->take.stage1_kinds) {
        st.ok = false;
        st.note += "; WRONG: its first enemies' kinds are " + kinds_text(st.kinds) + ", the straight credit's " +
                   kinds_text(g->take.stage1_kinds);
      }
    }
  }
  const double took = since(t0);
  std::string tail;
  if (!skipped.empty()) tail += "; not at hand (ROSEGARDEN_SELFTEST_ROMS): " + skipped;
  if (!unreadable.empty()) tail += "; NOT READ: " + unreadable;
  char secs[96];
  std::snprintf(secs, sizeof secs, "; %.0f s in all (the sets read in %.0f s before)", took, reading);
  tail += secs;
  const bool any = !runs.empty() && unreadable.empty();

  // practice-boss (its group's only step): the boss start, its replay played back, its casual mark.
  if (boss_group) {
    bool ok = any;
    std::string note;
    Sheet sheet(static_cast<int>(std::max<size_t>(1, runs.size())), 1);
    int col = 0;
    for (auto &g : runs) {
      std::string w;
      for (const std::string &e : g->replay_wrong) w += "; " + e;
      if (g->kept.size() != 1) w += "; no boss credit was kept";
      for (const Kept &k : g->kept)
        if (earns(k.rec) || k.rec.practice != "boss " + std::to_string(boss_stage(*g->pg))) w += "; not marked";
      ok = ok && g->boss.ok && w.empty();
      note += std::string(note.empty() ? "" : ". ") + g->game->title_en + ": " + g->boss.note +
              (w.empty() ? "; its replay (casual, \"" + (g->kept.empty() ? std::string() : g->kept[0].rec.practice) +
                               "\") read back and played from power-on to the same machine"
                         : "; WRONG" + w);
      sheet.put(col++, 0, g->boss.picture);
    }
    const bool shot = !runs.empty() && sheet.write(log.out / "practice-boss.png");
    step("practice-boss", ok && shot, note + tail, shot ? "practice-boss.png" : "");
    return;
  }

  // practice-take-over
  {
    bool ok = any;
    std::string note;
    Sheet sheet(2, static_cast<int>(runs.size()));
    int row = 0;
    for (auto &g : runs) {
      ok = ok && g->take.ok;
      note += std::string(note.empty() ? "" : ". ") + g->game->title_en + ": " + g->take.note;
      sheet.put(0, row, g->take.last_straight);
      sheet.put(1, row++, g->take.last_taken);
    }
    const bool shot = !runs.empty() && sheet.write(log.out / "practice-take-over.png");
    step("practice-take-over", ok && shot, note + tail, shot ? "practice-take-over.png" : "");
  }
  // practice-stage-starts
  {
    bool ok = any;
    std::string note;
    int most = 1;
    for (auto &g : runs) most = std::max(most, static_cast<int>(g->stages.size()));
    Sheet sheet(most, 3 * static_cast<int>(runs.size()));
    int row = 0;
    for (auto &g : runs) {
      char h[64];
      std::snprintf(h, sizeof h, " (%.0f and %.0f s)", g->stages_seconds[0], g->stages_seconds[1]);
      note += std::string(note.empty() ? "" : ". ") + g->game->title_en + h + ": ";
      if (static_cast<int>(g->stages.size()) != g->pg->stages) ok = false;
      for (size_t i = 0; i < g->stages.size(); ++i) {
        const auto &st = g->stages[i];
        ok = ok && st.ok && st.stage == static_cast<int>(i) + 1;
        note += (i ? " | " : "") + st.note;
        sheet.put(static_cast<int>(i), row, st.picture);
        sheet.put(static_cast<int>(i), row + 1, st.picture_b);
        sheet.put(static_cast<int>(i), row + 2, st.shown.marked);
      }
      row += 3;
    }
    const bool shot = !runs.empty() && sheet.write(log.out / "practice-stage-starts.png");
    step("practice-stage-starts", ok && shot, note + tail, shot ? "practice-stage-starts.png" : "");
  }
  // practice-replay-exact
  {
    bool ok = any;
    std::string note;
    for (auto &g : runs) {
      const size_t want = 1 + static_cast<size_t>(g->pg->stages);  // the take-over, each stage (the boss: its group)
      std::string w;
      for (const std::string &e : g->replay_wrong) w += (w.empty() ? "" : "; ") + e;
      if (g->kept.size() != want) w += (w.empty() ? "" : "; ") + std::to_string(g->kept.size()) + " credits kept, not " +
                                       std::to_string(want);
      ok = ok && w.empty();
      note += std::string(note.empty() ? "" : ". ") + g->game->title_en + ": " +
              (w.empty() ? std::to_string(g->replays_played) +
                               " practice replays (the take-over, every stage start) read back from their "
                               "text and played from power-on to the same work RAM and picture at their last frame"
                         : "WRONG: " + w);
    }
    step("practice-replay-exact", ok, note + tail);
  }
  // practice-casual
  {
    bool ok = any;
    std::string note;
    for (auto &g : runs) {
      std::string w;
      for (const Kept &k : g->kept) {
        Replay head;
        const std::string text = replay_text(k.rec, false);
        const std::string err = parse_replay(text, head, true);
        const bool said = text.find("\npractice = \"" + k.rec.practice + "\"\n") != std::string::npos &&
                          text.find("\ncasual = true\n") != std::string::npos &&
                          text.find("\npractice = ") < text.find("\n[[input]]");
        if (!k.rec.casual || k.rec.practice.empty() || earns(k.rec) || !err.empty() || !head.casual ||
            head.practice != k.rec.practice || earns(head) || !said)
          w += (w.empty() ? "" : "; ") + k.what + " is not marked";
      }
      if (g->kept.empty()) w = "no practice credit was made";
      if (!earns(g->take.straight)) w += (w.empty() ? "" : "; ") + std::string("the plain credit earns nothing too");
      ok = ok && w.empty();
      note += std::string(note.empty() ? "" : ". ") + g->game->title_en + ": " +
              (w.empty() ? std::to_string(g->kept.size()) +
                               " practice credits, each casual from its first frame and earning nothing, with what it "
                               "began as in its replay's head (read back from the text: \"" +
                               (g->kept.empty() ? "" : g->kept.front().rec.practice) + "\" ...); the plain credit earns"
                         : "WRONG: " + w);
    }
    step("practice-casual", ok, note + tail);
  }
  // practice-rank-offer
  {
    bool ok = any;
    std::string note;
    for (auto &g : runs) {
      ok = ok && g->rank_ok;
      note += std::string(note.empty() ? "" : ". ") + g->game->title_en + ": " + g->rank_note;
    }
    std::filesystem::remove_all(rank_data, ec);
    step("practice-rank-offer", ok, note + tail);
  }
}

[[maybe_unused]] const bool kPracticeGroup = selftest_group("practice", 420, [](SelftestRun &r) {
  practice_selftests(r.log, r.options, false);
});
[[maybe_unused]] const bool kPracticeBossGroup = selftest_group("practice-boss", 430, [](SelftestRun &r) {
  practice_selftests(r.log, r.options, true);
});

}  // namespace

}  // namespace rg
