// The achievements' self-test for Black Label and Pink Sweets (ach_tracker.cpp, kMemory), where
// ROSEGARDEN_SELFTEST_ROMS holds the game's set: two starts each, both in the library's Test Mode, and one more of Pink
// Sweets; each start a group of the self-test of its own (blk-ach-plain, blk-ach; pink-ach-plain, pink-ach-six,
// pink-ach), each reporting a step.
//   35, 37. blk-ach-plain, pink-ach-plain: a plain credit from a factory-fresh EEPROM, nothing set in memory, to its
//           first game over: what it reported is what was due, at those frames, as the tracker saw it and once each in
//           the library's log. Then the credit watched as a replay: the tracker sees the same, nothing is reported. What
//           it gave is noted in its folder.
//   36, 38. blk-achievements, pink-achievements, in a copy of that folder: the list checked against the tracker; then a
//           credit scripted to its first stage's end, player 1's ships kept up as they are hit. What random play would
//           reach too seldom is brought near in the
//           game's memory (Machine::poke_work_ram: a shot level short, a medal step short, a graze short, the rank
//           gauge a touch short of half and of full, the score a touch short of its marks, enough hits for a 1UP, the
//           boss's health nearly gone, no ship in stock as the stage ends) and the game's own code does the rest. Then a
//           state from before the clear is loaded, and the clear comes again in a casual credit; then the Records page,
//           with what both credits earned.
//   39. pink-ach-six, in a folder of its own: a credit of Pink Sweets that comes to six ships by a real 1UP and loses
//       some there, which the game does not take. From the first of them it earns nothing a continued one would not.
//       Its ship is set hit (the game plays the loss) in the frame after stage 1's boss comes, while the boss's core is
//       still on its way into the field: by the tracker's rule the boss had come, so no boss_no_miss.
// This file reads the game's memory itself, with addresses and rules of its own (`Eyes`), and says which events are due
// and at which frame. The events the library was given must be those, once each, and no others.
#include <algorithm>
#include <array>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <tuple>
#include <utility>

#include "app.h"
#include "replay.h"
#include "selftest_groups.h"
#include "selftest_state.h"
#include "selftest_util.h"

namespace rg {
namespace {

using namespace selftest;
using B = ibara::Button;

constexpr uint64_t kCoinAfter = 10;      // the coin, frames after Play
constexpr uint64_t kPlainGiveUp = 6000;  // frames after the coin: the first game over comes well before
constexpr uint64_t kClearGiveUp = 14000;
constexpr int kFramesPerLoop = 24;       // board frames to each drawing, fast-forwarded

struct Mem {
  const std::vector<uint8_t> &ram;
  explicit Mem(const ibara::Machine &m) : ram(m.work_ram()) {}
  uint32_t u8(uint32_t a) const { return ram[a - ibara::Machine::kWorkRamBase]; }
  uint32_t u16(uint32_t a) const { return u8(a) << 8 | u8(a + 1); }
  uint32_t u32(uint32_t a) const { return u16(a) << 16 | u16(a + 2); }
  int whole(uint32_t a) const { return static_cast<int16_t>(u16(a)); }  // the whole part of a 16.16
};

// Black Label's memory (findings.md).
constexpr uint32_t kBlkShip = 0x0C29D1D8, kBlkStage = 0x0C3C4170, kBlkRank = 0x0C297A3C, kBlkMedal = 0x0C3C53E0,
                   kBlkSlots = 0x0C286578, kBlkItems = 0x0C3BC7CC, kBlkItemSize = 0x60, kBlkItemCount = 0x140;
constexpr uint32_t kBlkLives = kBlkShip + 0x25A, kBlkPower = kBlkShip + 0x25B, kBlkBombs = kBlkShip + 0x25D,
                   kBlkGrazes = kBlkShip + 0x280, kBlkGrazeTime = kBlkShip + 0x284, kBlkScore = kBlkShip + 0x290;
// Pink Sweets'.
constexpr uint32_t kPinkShip = 0x0C49C5DC, kPinkScene = 0x0C4535F7, kPinkStage = 0x0C5C00CA, kPinkSlots = 0x0C416968,
                   kPinkItems = 0x0C5B68EC, kPinkItemSize = 0x6C, kPinkItemCount = 0x160, kPinkHits = 0x0C4A3AB6,
                   kPinkHitsLess = 0x0C3AE102;
constexpr uint32_t kPinkLives = kPinkShip + 0x27B, kPinkCharge = kPinkShip + 0x286, kPinkSpeed = kPinkShip + 0x288,
                   kPinkScore = kPinkShip + 0x298;

// What the script brings about in the second start, whatever else the credit does.
const std::vector<std::string> kBlkMust = {"power_top", "medal_top", "graze_25", "graze_100", "rank_half", "rank_full", "rose_300",
                                           "rose_300_big", "score_1m", "score_10m", "boss_1", "boss_rank_half", "last_life_clear",
                                           "stage_1_clear", "one_credit_stage_1"};
const std::vector<std::string> kPinkMust = {"shield_full", "shield_rose", "shield_rose_10", "speed_top", "speed_top_clear", "extend",
                                            "score_1m", "score_3m", "boss_1", "last_life_clear", "stage_1_clear", "one_credit_stage_1"};

struct Due {
  std::string what;  // an event, or "leaderboard N"
  int32_t value = 0;
  uint64_t frame = 0;
  bool operator<(const Due &o) const { return std::tie(frame, what, value) < std::tie(o.frame, o.what, o.value); }
  bool operator==(const Due &o) const { return frame == o.frame && what == o.what && value == o.value; }
};

// One credit of player 1's, as this file follows it: never continued, and not past the first stage's end.
struct Eyes {
  struct Look {
    bool stage = false;  // the first stage runs (or the one after it: `after`)
    bool after = false;
    uint32_t state = 0, lives = 0, score = 0;
    uint32_t power = 0, medal = 0, rank = 0, grazes = 0, bombs = 0, pieces = 0;
    uint32_t charge = 0, speed = 0;
    bool core = false;  // the boss's core has health and is in the fight
    std::map<uint32_t, std::array<int, 5>> roses;  // by slot: worth, chain, up, across, size
  };
  Look was;
  bool have = false, on = false, miss = false, stage_bomb = false, boss_miss = false, boss = false, let_go = false, over = false;
  int shields = 0;
  uint32_t core_slot = 0;
  uint64_t boss_at = 0, clear_at = 0, over_at = 0;
  uint64_t came_at = 0, core_in_at = 0;  // the boss came; its core itself in the fight inside the field
  uint64_t hit_at = 0;                   // the first hit seen after the boss came
  uint64_t core_hit_at = 0;  // the first hit after its core came in, before it was beaten: a miss by the core-only rule too
  uint64_t free_at = 0;  // Pink Sweets: the first ship lost that was not taken, back in play with six still in stock
  int free_ships = 0;
  std::set<std::string> done;
  std::vector<Due> due;

  void event(const std::string &e, uint64_t f) {
    if (done.insert(e).second) due.push_back({e, 0, f});
  }
  void look(const ibara::Machine &m, bool pink);
};

void Eyes::look(const ibara::Machine &m, bool pink) {
  const Mem ram(m);
  const uint64_t f = m.frame();
  Look n;
  const uint32_t ship = pink ? kPinkShip : kBlkShip, on_state = pink ? 0xCE : 0xDC;
  n.state = ram.u8(ship);
  n.lives = ram.u8(pink ? kPinkLives : kBlkLives);
  n.score = ram.u32(pink ? kPinkScore : kBlkScore);
  if (pink) {
    // The take-off comes with the stage's byte at 0 already; the stage begins behind the 0xFF of its set-up.
    const uint32_t byte = ram.u8(kPinkStage);
    const bool scene = ram.u8(kPinkScene) != 0;
    if (!scene) on = false;
    if (scene && byte == 0xFF) on = true;
    n.stage = on && byte == 0;
    n.after = on && byte == 1;
    n.charge = ram.u8(kPinkCharge);
    n.speed = ram.u8(kPinkSpeed);
  } else {
    n.stage = ram.u8(kBlkStage) == 2;
    n.after = ram.u8(kBlkStage) == 3;
    n.power = ram.u8(kBlkPower);
    n.medal = ram.u8(kBlkMedal);
    n.rank = ram.u32(kBlkRank);
    n.grazes = ram.u32(kBlkGrazes);
    n.bombs = ram.u8(kBlkBombs);
    n.pieces = ram.u8(kBlkBombs + 1);
    for (uint32_t i = 0; i < kBlkItemCount; ++i) {
      const uint32_t a = kBlkItems + i * kBlkItemSize;
      if (ram.u32(a) >> 28 == 0xD && ram.u32(a + 4) == 7)
        n.roses[i] = {static_cast<int>(ram.u32(a + 0x54)), static_cast<int>(ram.u32(a + 0x58)), ram.whole(a + 0x28), ram.whole(a + 0x2C),
                      static_cast<int>(ram.u32(a + 8))};
    }
  }
  // The first stage's boss: its core worth 100,000 with health of its own. It has come once any part of it (an enemy of
  // its core's kind, the death handler they share) is in the fight inside the field: the tracker's rule
  // (ach_tracker.cpp, watch_boss), read here from the slots by this file's own addresses. Its core comes in some
  // frames after the parts that lead it.
  const uint32_t slots = pink ? kPinkSlots : kBlkSlots, size = pink ? 0xCC : 0xB4, up = pink ? 0x2C : 0x24, health = pink ? 0x44 : 0x3C;
  auto core = [&](uint32_t i) {
    const uint32_t a = slots + i * size;
    return (ram.u32(a) & 0x80004000u) == 0x80000000u && ram.u32(a + health + 4) == 100000 && ram.whole(a + health) > 0;
  };
  auto in_fight = [&](uint32_t i) {  // live, in the fight, inside the field
    const uint32_t a = slots + i * size;
    const int u = ram.whole(a + up), c = ram.whole(a + up + 4);
    return (ram.u32(a) & 0x80000100u) == 0x80000100u && u >= 0 && u < 320 && c >= 392 && c < 632;
  };
  if (n.stage || n.after) {
    if (boss) {
      n.core = core(core_slot);
      if (!core_in_at && in_fight(core_slot)) core_in_at = f;
    } else if (!boss_at) {
      std::set<uint32_t> kinds;
      uint32_t first = 192;
      for (uint32_t i = 0; i < 192; ++i)
        if (core(i)) {
          kinds.insert(ram.u32(slots + i * size + 4));
          first = std::min(first, i);
        }
      for (uint32_t i = 0; i < 192 && !kinds.empty() && !n.core; ++i) {
        if (!in_fight(i) || !kinds.count(ram.u32(slots + i * size + 4))) continue;
        n.core = boss = true;
        core_slot = first;
        boss_miss = false;
        came_at = f;
        core_in_at = in_fight(first) ? f : 0;
      }
    }
  }
  const Look p = std::exchange(was, n);
  if (!std::exchange(have, true)) return;
  if (n.stage && !p.stage) {  // the credit begins: nothing of the ship select's or an earlier credit's counts
    miss = stage_bomb = let_go = over = false;
    shields = 0;
    boss = false;
    done.clear();
    due.clear();
    return;
  }
  if (!(p.stage || p.after) || !(n.stage || n.after) || over) return;
  const bool hit = n.state == 0xE0 && p.state != 0xE0, flying = n.state == on_state && p.state == on_state;
  if (p.stage && n.after) {
    clear_at = f;
    event("stage_1_clear", f);
    if (!free_at) {
      event("one_credit_stage_1", f);
      due.push_back({"leaderboard 2", static_cast<int32_t>(n.score), f});
    }
    if (!miss) event("stage_no_miss", f);
    if (!pink && !stage_bomb) event("stage_no_bomb", f);
    if (pink && !let_go) event("stage_no_rose", f);
    if (n.lives == 0) event("last_life_clear", f);
    if (pink && n.speed % 6 == 3) event("speed_top_clear", f);
    if (pink && n.speed % 6 == 0) event("speed_low_clear", f);
  }
  if (n.state == 0) {
    over = true;
    over_at = f;
    due.push_back({"leaderboard 1", static_cast<int32_t>(n.score), f});
    return;
  }
  // A hit in the frame the boss comes is before it, as the tracker takes the two.
  if (hit) miss = true;
  if (hit && came_at != f) boss_miss = true;
  if (hit && came_at && f > came_at && !hit_at) hit_at = f;
  if (hit && core_in_at && f > core_in_at && !boss_at && !core_hit_at) core_hit_at = f;
  if (pink && p.state == 0xA0 && n.state == on_state && p.lives == 6 && n.lives == 6 && ++free_ships == 1) {
    free_at = f;
    due.push_back({"leaderboard 1", static_cast<int32_t>(n.score), f});
  }
  if (boss && p.core && !n.core) {
    boss = false;
    boss_at = f;
    event("boss_1", f);
    if (!boss_miss) event("boss_no_miss", f);
    if (!pink && n.rank <= 0x800000) event("boss_rank_half", f);
  }
  auto passed = [&](uint32_t mark) { return !free_at && p.score < mark && n.score >= mark; };
  if (passed(1000000)) event("score_1m", f);
  if (pink) {
    if (passed(3000000)) event("score_3m", f);
    if (p.charge < 0x80 && n.charge == 0x80) event("shield_full", f);
    if (flying && p.charge == 0x80 && n.charge == 0) {
      let_go = true;
      event("shield_rose", f);
      if (++shields == 10) event("shield_rose_10", f);
    }
    if (flying && n.speed % 6 == 3 && p.speed % 6 != 3) event("speed_top", f);
    if (flying && n.lives == p.lives + 1) event("extend", f);
    return;
  }
  if (passed(10000000)) event("score_10m", f);
  if (n.bombs < p.bombs || (n.pieces < p.pieces && n.bombs <= p.bombs)) stage_bomb = true;
  if (n.power == 6 && p.power < 6) event("power_top", f);
  if (n.medal == 18 && p.medal < 18) event("medal_top", f);
  if (n.grazes >= 100 && p.grazes < 100) event("graze_25", f);
  if (n.grazes >= 400 && p.grazes < 400) event("graze_100", f);
  if (n.rank <= 0x800000 && p.rank > 0x800000) event("rank_half", f);
  if (n.rank == 0 && p.rank != 0) event("rank_full", f);
  // A rose collected: gone from beside the ship in a frame that pays ten times its worth and its chain.
  for (const auto &[i, r] : p.roses) {
    if (n.roses.count(i) || r[0] != 300 << r[4] || n.score < p.score + 10u * static_cast<uint32_t>(r[0] + r[1])) continue;
    if (std::abs(r[2] - ram.whole(ship + 0x10)) >= 64 || std::abs(r[3] - ram.whole(ship + 0x14)) >= 64) continue;
    event("rose_300", f);
    if (r[4] == 3) event("rose_300_big", f);
  }
}

void set_env(const char *name, const std::string &value) {
#ifdef _WIN32
  _putenv_s(name, value.c_str());  // "" removes it
#else
  if (value.empty())
    unsetenv(name);
  else
    setenv(name, value.c_str(), 1);
#endif
}

std::string read_text(const std::filesystem::path &f) {
  std::ifstream in(f, std::ios::binary);
  return in ? std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>()) : std::string();
}

int count_of(const std::string &s, const std::string &part) {
  int n = 0;
  for (size_t at = s.find(part); at != std::string::npos; at = s.find(part, at + part.size())) ++n;
  return n;
}

std::vector<Due> dues(const std::vector<AchHappening> &v, size_t from = 0) {
  std::vector<Due> out;
  for (size_t i = from; i < v.size(); ++i)
    out.push_back({v[i].event.empty() ? "leaderboard " + std::to_string(v[i].board) : v[i].event, v[i].value, v[i].frame});
  return out;
}

std::string said(const std::vector<Due> &v) {
  std::string s;
  for (const Due &d : v)
    s += (s.empty() ? "" : ", ") + d.what + (d.value ? " " + std::to_string(d.value) : "") + " (" + std::to_string(d.frame) + ")";
  return s.empty() ? "nothing" : s;
}

// What is in one and not in the other, each way.
std::string differ(std::vector<Due> want, std::vector<Due> got) {
  std::sort(want.begin(), want.end());
  std::sort(got.begin(), got.end());
  std::vector<Due> missing, extra;
  std::set_difference(want.begin(), want.end(), got.begin(), got.end(), std::back_inserter(missing));
  std::set_difference(got.begin(), got.end(), want.begin(), want.end(), std::back_inserter(extra));
  if (missing.empty() && extra.empty()) return {};
  return "NOT as due: missing " + said(missing) + "; not due " + said(extra);
}

// The library's Test Mode log against what was reported: each event's unlock once, each score once, and nothing else.
std::string log_problem(const std::string &log, const std::vector<Due> &sent) {
  int events = 0, scores = 0;
  for (const Due &d : sent) {
    const bool score = !d.value ? false : d.what.rfind("leaderboard ", 0) == 0;
    (score ? scores : events)++;
    const std::string line = score ? "Leaderboard #" + d.what.substr(12) + ": " + std::to_string(d.value) : "from event \"" + d.what + "\"";
    if (count_of(log, line) != 1) return "the test log has " + std::to_string(count_of(log, line)) + " lines of " + d.what;
  }
  if (count_of(log, "Unlocked #") != events || count_of(log, "Leaderboard #") != scores || count_of(log, "PROBLEM"))
    return "the test log has other lines: " + std::to_string(count_of(log, "Unlocked #")) + " unlocks, " +
           std::to_string(count_of(log, "Leaderboard #")) + " scores, " + std::to_string(count_of(log, "PROBLEM")) + " problems";
  return {};
}

struct Probe {
  // The two starts of a game share these.
  std::vector<Due> plain, plain_due;
  uint64_t plain_over = 0;
  bool plain_ended = false;
  std::string plain_problem;
  std::filesystem::path log_file;
  // One start's credit.
  Eyes eyes;
  bool driving = false, scripted = false;
  uint64_t play_from = 0;
  bool boss_poked = false, last_ship = false;
  uint64_t hit_at = 0;  // pink-ach-six: the frame the script had the ship hit
  // Pink Sweets' credit with six ships.
  std::string six_note, six_problem;
  uint64_t saved_at = 0;  // the frame of the state from before the clear
  std::string bad, note;
};
Probe g;

bool ours(int phase) { return phase >= kBlkAchPlainSelftestPhase && phase <= kPinkAchSixSelftestPhase; }
bool is_pink(int phase) { return phase >= kPinkAchPlainSelftestPhase && phase <= kPinkAchSixSelftestPhase; }
bool is_plain(int phase) { return phase == kBlkAchPlainSelftestPhase || phase == kPinkAchPlainSelftestPhase; }
// The step each start reports.
std::string phase_step(int phase) {
  switch (phase) {
    case kBlkAchPlainSelftestPhase: return "blk-ach-plain";
    case kBlkAchSelftestPhase: return "blk-achievements";
    case kPinkAchPlainSelftestPhase: return "pink-ach-plain";
    case kPinkAchSixSelftestPhase: return "pink-ach-six";
    default: return "pink-achievements";
  }
}
void fail(const std::string &what) { g.bad += (g.bad.empty() ? "" : "; ") + what; }

}  // namespace

void games_ach_selftests(SelftestLog &log, const Options &options, int phase) {
  std::error_code ec;
  if (!ours(phase)) return;
  const bool pink = is_pink(phase);
  const char *game = pink ? "pinkswts" : "ibarablk";
  const std::string step = phase_step(phase);
  const char *roms = SDL_getenv("ROSEGARDEN_SELFTEST_ROMS");
  const std::filesystem::path zip =
      roms && *roms ? path_from_utf8(roms) / (std::string(game_by_id(game)->mame_set) + ".zip") : std::filesystem::path();
  if (zip.empty() || !std::filesystem::is_regular_file(zip, ec)) {
    log.steps.push_back({step, true, "",
                         zip.empty() ? "skipped: ROSEGARDEN_SELFTEST_ROMS is not set, so no set of this game is known"
                                     : "skipped: there is no " + path_to_utf8(zip.filename()) + " in " + roms});
    return;
  }
  // Each start a group of its own, in a folder of its own: the plain credit's (the scripted start's folder begins as a
  // copy of it, its records, test log and replay), the scripted credit's, and Pink Sweets' credit with six ships.
  const std::string base = pink ? "selftest-pink-ach" : "selftest-blk-ach";
  const std::filesystem::path plain_dir = options.data / (base + "-plain"), d = options.data / base,
                              six = options.data / "selftest-pink-ach-six";
  const std::filesystem::path plain_said = plain_dir / "selftest-plain.txt";  // what the plain credit gave
  const std::filesystem::path dir = is_plain(phase) ? plain_dir : phase == kPinkAchSixSelftestPhase ? six : d;
  std::filesystem::remove_all(dir, ec);
  g = Probe{};
  if (is_plain(phase) || phase == kPinkAchSixSelftestPhase) {
    std::filesystem::create_directories(game_dir(dir, game) / "cache", ec);
    const std::filesystem::path art = game_dir(options.data / (pink ? "selftest-pink" : "selftest-blk"), game) / "cache";
    if (std::filesystem::is_directory(art, ec))
      for (const auto &f : std::filesystem::directory_iterator(art, ec))
        std::filesystem::copy_file(f.path(), game_dir(dir, game) / "cache" / f.path().filename(), ec);
    Settings set;
    set.first_run_done = true;
    save_settings(dir, set);
  } else {
    std::filesystem::copy(plain_dir, dir, std::filesystem::copy_options::recursive, ec);
    // The plain credit as its start noted it: its game over's frame, then each thing reported, a line each.
    std::ifstream in(plain_said, std::ios::binary);
    g.plain_ended = static_cast<bool>(in >> g.plain_over);
    for (Due due; in >> due.frame >> due.value && std::getline(in, due.what);) {
      if (!due.what.empty() && due.what[0] == ' ') due.what.erase(0, 1);
      g.plain.push_back(due);
    }
  }
  set_env("RL_SESSION", "");
  set_env("RL_ACH_TEST", path_to_utf8(ach_list_file(game)));
  const size_t before = log.steps.size();
  g.log_file = dir / (is_plain(phase) ? "rl-achievements-plain.log" : "rl-achievements-test.log");
  set_env("RL_ACH_TEST_LOG", path_to_utf8(g.log_file));
  {
    Options o = options;
    o.game.reset();
    o.play = game;
    o.roms = {{game, zip}};
    o.selftest_phase = phase;
    o.log = &log;
    o.data = dir;
    App app(std::move(o));
    app.run();
  }
  if (is_plain(phase) && g.plain_ended) {
    std::ofstream out(plain_said, std::ios::binary);
    out << g.plain_over << "\n";
    for (const Due &due : g.plain) out << due.frame << " " << due.value << " " << due.what << "\n";
  }
  set_env("RL_ACH_TEST", "");
  set_env("RL_ACH_TEST_LOG", "");
  bool seen = false;
  for (size_t i = before; i < log.steps.size(); ++i) seen = seen || log.steps[i].name == step;
  if (!seen) log.steps.push_back({step, false, "", "its start ended before this step; " + g.bad});
}

// Before each board frame: what the script sets in memory, and the presses.
void App::games_ach_inputs() {
  if (!ours(opt_.selftest_phase) || !machine_ || !g.driving || mode_ != Mode::kGame || player_) return;
  if (g.play_from == 0) g.play_from = std::max<uint64_t>(machine_->frame(), game_->coin_ready_frame);
  const uint64_t f = machine_->frame() + 1, coin = g.play_from + kCoinAfter;
  constexpr B kUsed[] = {B::coin1, B::start1, B::p1_b1, B::p1_b2, B::p1_up, B::p1_down, B::p1_left, B::p1_right};
  const uint64_t t = f >= coin ? f - coin : 0;
  std::map<B, bool> down;
  for (const B b : kUsed) down[b] = f >= coin && ach_play_held(b, t);
  const Eyes &e = g.eyes;
  const Mem ram(*machine_);
  const bool pink = is_pink(opt_.selftest_phase);
  if (g.scripted && (e.was.stage || e.was.after)) {
    auto put = [&](uint32_t a, uint32_t v, int bytes) {
      for (int i = 0; i < bytes; ++i) machine_->poke_work_ram(a + static_cast<uint32_t>(i), static_cast<uint8_t>(v >> (8 * (bytes - 1 - i))));
    };
    const Eyes::Look &n = e.was;
    const bool flying = n.state == (pink ? 0xCEu : 0xDCu);
    const uint32_t ship = pink ? kPinkShip : kBlkShip, lives = pink ? kPinkLives : kBlkLives, score = pink ? kPinkScore : kBlkScore;
    auto done = [&](const char *w) { return e.done.count(w) > 0; };
    // The ships kept up, set while one is hit: a stock that rises in flight is a 1UP. None in stock once the boss is
    // beaten, for the stage's end.
    const bool six = opt_.selftest_phase == kPinkAchSixSelftestPhase;
    if (!six && n.stage && !e.boss_at && n.state == 0xE0 && n.lives < 2) put(lives, 3, 1);
    // Or five of them until a real 1UP makes six (by more than one at a time: one more in flight is a 1UP), and from
    // there the game's own count.
    if (six && !done("extend") && n.state == 0xE0 && n.lives > 3) put(lives, 3, 1);
    if (six && !done("extend") && flying && t >= 800 && n.lives <= 3) put(lives, 5, 1);
    // With six: the ship hit in the frame after the boss came, while its core is still on its way in, as the hit the Mac's
    // credit took (findings.md, "The self-test on a Mac"). Set as the game's own hit sets it: the state, a flag and the
    // time in it from 0; the game plays the loss from there.
    if (six && e.boss && e.came_at && !e.core_in_at && !g.hit_at && flying) {
      g.hit_at = f;
      put(kPinkShip, 0xE0, 1);
      put(kPinkShip + 0x0F, ram.u8(kPinkShip + 0x0F) | 0x10, 1);
      put(kPinkShip + 0x28E, 0, 1);
    }
    if (!six && e.boss_at && n.stage && flying && !g.last_ship) {
      g.last_ship = true;
      put(lives, 0, 1);
    }
    // The boss, once it has been fought for a while: nearly beaten.
    if (e.boss && t % 300 == 0) g.boss_poked = true;
    if (e.boss && g.boss_poked && ram.whole((pink ? kPinkSlots : kBlkSlots) + e.core_slot * (pink ? 0xCC : 0xB4) + (pink ? 0x44 : 0x3C)) > 2)
      put((pink ? kPinkSlots : kBlkSlots) + e.core_slot * (pink ? 0xCC : 0xB4) + (pink ? 0x44 : 0x3C), 2, 2);
    // The score a touch short of each mark, once.
    // With six ships, only once one was lost for nothing: the marks are passed and must not count.
    if (flying && t >= 900 && (!six || e.free_at) && !done("score_1m") && n.score < 900000) put(score, 999000, 4);
    const uint32_t next = pink ? 3000000 : 10000000;
    if (flying && t >= 2400 && (six ? n.score >= 1000000 : done("score_1m")) && n.score < next - 2000) put(score, next - 1000, 4);
    // The items worth going to: where they are from the ship, the nearest first.
    int go_up = 0, go_across = 0, nearest = 1 << 20;
    const uint32_t pool = pink ? kPinkItems : kBlkItems, size = pink ? kPinkItemSize : kBlkItemSize, count = pink ? kPinkItemCount : kBlkItemCount;
    for (uint32_t i = 0; i < count && flying; ++i) {
      const uint32_t a = pool + i * size, kind = ram.u32(a + 4);
      if ((ram.u32(a) & (pink ? 0xC0800000u : 0xF0000000u)) != (pink ? 0xC0800000u : 0xD0000000u)) continue;
      const bool want = pink ? kind == 3 && !done("extend")
                             : (kind == 7 && ram.u32(a + 0x54) == 2400 && !done("rose_300_big")) || (kind == 3 && !done("medal_top")) ||
                                   ((kind == 0 || kind == 4) && !done("power_top"));
      if (!want) continue;
      const int up = ram.whole(a + (pink ? 0x2C : 0x28)) - ram.whole(ship + (pink ? 0x18 : 0x10));
      const int across = ram.whole(a + (pink ? 0x30 : 0x2C)) - ram.whole(ship + (pink ? 0x1C : 0x14));
      if (std::abs(up) + std::abs(across) >= nearest) continue;
      nearest = std::abs(up) + std::abs(across);
      go_up = up;
      go_across = across;
    }
    if (nearest < 1 << 20) {
      down[B::p1_up] = go_up > 3;
      down[B::p1_down] = go_up < -3;
      down[B::p1_right] = go_across > 3;
      down[B::p1_left] = go_across < -3;
    }
    if (pink) {
      // A carrier shot down high enough gives a 1UP once the hits are there.
      if (flying && t >= 800 && !done("extend") && ram.u16(kPinkHits) < 2600) {
        put(kPinkHits, 2600, 2);
        put(kPinkHitsLess, 0, 2);
      }
      // The shot let go long enough for a whole charge and pressed again; with it, button 2 up to the top speed.
      const uint64_t c = t % 240;
      down[B::p1_b1] = t < 400 ? down[B::p1_b1] : c >= 170;
      down[B::p1_b2] = t >= 400 && c >= 200 && c < 204 && n.speed % 6 != 3;
      if (down[B::p1_b2]) down[B::p1_b1] = true;
      if (t >= 400 && c >= 194 && c < 200 && n.speed % 6 != 3) down[B::p1_b1] = false;
    } else {
      down[B::p1_b2] = false;
      if (flying && t >= 700 && !done("power_top") && n.power < 5) put(kBlkPower, 0x0505, 2);  // the level, and all but one item
      if (flying && t >= 700 && !done("medal_top") && n.medal < 17) put(kBlkMedal, 17, 1);
      // A chain one graze short of each mark, held until a bullet passes near enough.
      const uint32_t mark = done("graze_25") ? 400 : 100;
      if (flying && t >= 700 && !done("graze_100") && n.grazes < mark) {
        put(kBlkGrazes, mark - 1, 4);
        put(kBlkGrazeTime, 0x80, 2);
      }
      // The gauge a touch short of half, then of full; then bombs, whose roses are worth the gauge.
      if (flying && t >= 1000) {
        if (!done("rank_half")) {
          if (n.rank > 0x800100) put(kBlkRank, 0x00800100, 4);
        } else if (!done("rank_full") || !done("rose_300_big")) {
          if (n.rank > 0x100) put(kBlkRank, 0x00000100, 4);
          if (done("rank_full") && n.rank == 0) {
            if (n.bombs < 2 && !e.boss) put(kBlkBombs, 4, 1);
            down[B::p1_b2] = t % 200 < 4;
          }
        }
        // And past half for the boss's end.
        if (e.boss && n.rank > 0x700000) put(kBlkRank, 0x00600000, 4);
      }
    }
  }
  for (const B b : kUsed) input_.press(b, down[b]);
}

// After each board frame.
void App::games_ach_after_frame() {
  if (!ours(opt_.selftest_phase) || !machine_ || !g.driving || player_ || g.play_from == 0) return;
  g.eyes.look(*machine_, is_pink(opt_.selftest_phase));
}

void App::add_games_ach_steps() {
  auto &S_ = st_->script;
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
      if (at == want || st_->stage_frames > 160) return true;
      if (st_->stage_frames % 3 == 0) {
        push_key(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, true);
        push_key(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, false);
      }
      return false;
    });
    S_.push_back(wait(3));
  };
  auto fast = [&](bool on) {
    S_.push_back([this, on] {
      const Binding &b = settings_.controls.bind[bind_index(Sys::kFastForward)];
      push_key(window_, b.keys.empty() ? SDL_SCANCODE_UNKNOWN : SDL_GetScancodeFromName(b.keys[0].c_str()), on);
      return true;
    });
  };
  const int phase = opt_.selftest_phase;
  const bool pink = is_pink(phase);
  const std::string name = pink ? "pink-achievements" : "blk-achievements", id = pink ? "pinkswts" : "ibarablk";
  // Fast-forwarded, many board frames to each drawing: the presses, the pokes and Eyes go frame by frame, and no
  // picture is taken while a credit or a replay runs.
  st_->fast_frames = kFramesPerLoop;

  S_.push_back([this] {
    const bool done = art_.ok() || (art_job_.done() && !art_job_.running()) || SDL_GetTicksNS() - st_->started_ns > 150000000000ull;
    if (done) st_->waiting_for_art = false;
    return done;
  });
  S_.push_back(wait(30));
  S_.push_back([this] { return machine_ && machine_->frame() >= boot_hold_frame(); });
  select_entry(0);  // Play
  S_.push_back(key(SDL_SCANCODE_RETURN));
  S_.push_back([this, phase] {
    if (mode_ != Mode::kGame) return false;
    g.scripted = !is_plain(phase);
    g.driving = true;
    return true;
  });
  fast(true);

  if (is_plain(phase)) {
    S_.push_back([this] {
      const bool over = g.eyes.over && machine_->frame() >= g.eyes.over_at + 60;
      if (!over && !(g.play_from && machine_->frame() > g.play_from + kCoinAfter + kPlainGiveUp)) return false;
      g.plain_ended = over;
      g.plain_over = g.eyes.over_at;
      g.plain = dues(ach_.reported());
      g.plain_due = g.eyes.due;
      g.plain_problem = differ(g.plain_due, g.plain);
      if (dues(ach_.happened()) != g.plain) g.plain_problem += "; the tracker saw what was not reported";
      g.plain_problem += log_problem(read_text(g.log_file), g.plain);
      if (!g.plain_ended) fail("the plain credit did NOT come to its game over");
      if (!g.plain_problem.empty()) fail("the plain credit: " + g.plain_problem);
      g.note = std::string("a plain credit from a factory-fresh EEPROM, nothing set in memory, ") +
               (over ? "to its game over at frame " + std::to_string(g.plain_over) : std::string("did NOT come to its game over")) +
               ", gave " + said(g.plain) + ", each as due at the frame this test saw it, as the tracker saw it, each once in the " +
               "library's test log and nothing else there";
      g.driving = false;
      return true;
    });
    fast(false);
    // Back to the title menu (the credit's replay kept), and the credit watched as a replay.
    S_.push_back(key(SDL_SCANCODE_ESCAPE));
    S_.push_back(wait(6));
    select_entry(6);  // Quit to menu
    S_.push_back(key(SDL_SCANCODE_RETURN));
    S_.push_back(wait(20));
    struct Watch {
      std::string log, records;
      bool started = false;
    };
    auto w = std::make_shared<Watch>();
    S_.push_back([this, w, id] {
      w->log = read_text(g.log_file);
      w->records = read_text(ach_records_file(opt_.data, id));
      const std::vector<ReplayEntry> reps = list_replays(replays_dir(opt_.data, id));
      w->started = reps.size() == 1 && watch_replay(reps[0].file);
      if (!w->started) fail("the credit's replay was NOT kept alone (" + std::to_string(reps.size()) + " found) or NOT watched");
      return true;
    });
    fast(true);
    S_.push_back([this, w] { return !w->started || replay_done_ || st_->stage_frames > 6000; });
    fast(false);
    S_.push_back([this, w, id] {
      const std::vector<Due> seen = dues(ach_.happened());
      if (w->started && !replay_done_) fail("the replay did NOT come to its end");
      if (w->started)
        if (const std::string d = differ(g.plain, seen); !d.empty()) fail("the replay, seen by the tracker: " + d);
      if (!ach_.reported().empty() || read_text(g.log_file) != w->log || read_text(ach_records_file(opt_.data, id)) != w->records)
        fail("a watched replay REPORTED something");
      g.note += "; the credit watched as a replay: the tracker saw the same " + std::to_string(seen.size()) +
                " thing(s) and none was reported, the test log and records.json unchanged";
      st_->log->steps.push_back({phase_step(opt_.selftest_phase), g.bad.empty(), "", g.bad.empty() ? g.note : g.bad + ". " + g.note});
      quit_ = true;
      return true;
    });
    return;
  }

  if (phase == kPinkAchSixSelftestPhase) {
    S_.push_back([this] {
      const Eyes &e = g.eyes;
      const uint64_t f = machine_->frame();
      const bool ended = e.clear_at && f >= e.clear_at + 20;
      if (!ended && !e.over && !(g.play_from && f > g.play_from + kCoinAfter + kClearGiveUp)) return false;
      const std::vector<Due> sent = dues(ach_.reported());
      std::string wrong = differ(e.due, sent) + log_problem(read_text(g.log_file), sent);
      auto want = [&](bool ok, const std::string &what) {
        if (!ok) wrong += (wrong.empty() ? "" : "; ") + what;
      };
      want(ended && e.done.count("extend") && e.free_at && e.was.lives == 6, "it did NOT end its stage with six ships, one lost");
      want(e.was.score >= 3000000, "its score did NOT pass the marks");
      int ones = 0;
      for (const Due &d : sent) {
        ones += d.what == "leaderboard 1";
        want(d.what.rfind("one_credit", 0) != 0 && d.what.rfind("score_", 0) != 0 && d.what != "leaderboard 2",
             d.what + " was REPORTED");
      }
      want(ones == 1, "its score before the fault was sent " + std::to_string(ones) + " times");
      // The hit set between the boss's coming and its core's: after the boss came, so no boss_no_miss. It is the only hit
      // of the fight: none after the core came in and before the boss was beaten, so by the rule that looked for the core
      // alone the fight had no miss and boss_no_miss was due; only the rule of the boss's coming withholds it.
      const bool between = g.hit_at && e.came_at && g.hit_at > e.came_at && e.core_in_at > g.hit_at;
      want(between && e.hit_at == g.hit_at && !e.done.count("boss_no_miss") && e.done.count("boss_1"),
           "the ship was NOT hit between the boss's coming and its core's, or boss_no_miss was due after it");
      want(e.core_in_at && e.boss_at > e.core_in_at && !e.core_hit_at,
           "the ship was hit again after the core came in (frame " + std::to_string(e.core_hit_at) +
               "), so the rule of the core alone would withhold boss_no_miss too");
      g.six_problem = wrong;
      g.six_note = "a credit with six ships in stock by a 1UP, " + std::to_string(e.free_ships) +
                   " lost there and none taken, gave " + said(sent) + ", so from the first of them (" + std::to_string(e.free_at) +
                   ") no score, no score mark (it had " + std::to_string(e.was.score) + " at the end) and nothing for one credit; the boss " +
                   "came at frame " + std::to_string(e.came_at) + " (a part of it in the fight inside the field), its core at " +
                   std::to_string(e.core_in_at) + ", the ship set hit at " + std::to_string(g.hit_at) + " (seen at " + std::to_string(e.hit_at) +
                   "), no hit from its core's coming to its end at " + std::to_string(e.boss_at) +
                   ": no boss_no_miss, which the core-only rule would have given";
      st_->log->steps.push_back({phase_step(opt_.selftest_phase), wrong.empty(), "",
                                 wrong.empty() ? g.six_note : wrong + ". " + g.six_note});
      g.driving = false;
      quit_ = true;
      return true;
    });
    return;
  }

  // The list beside the program: the hosted format, this game's own, and the tracker's events and leaderboards, all of
  // them and no others.
  S_.push_back([this, id] {
    std::string error;
    const std::filesystem::path file = ach_list_file(id);
    const std::optional<json::Value> doc = json::parse(read_text(file), error);
    if (!doc) fail("the list is not JSON: " + error);
    if (doc)
      for (const std::string &p : ach_list_problems(*doc)) fail("the list: " + p);
    const AchList list = load_ach_list(file), ibara = load_ach_list(ach_list_file("ibara"));
    if (list.game != "rose-garden--" + id) fail("the list's game is `" + list.game + "`");
    std::set<std::string> on, fires;
    for (const AchDef &a : list.achievements) on.insert(a.event);
    for (const std::string &e : ach_tracker_events(id)) fires.insert(e);
    if (on != fires || on.empty()) fail("the list's events and the tracker's are NOT the same");
    std::set<uint32_t> boards, sent;
    for (const BoardDef &b : list.boards) boards.insert(b.id);
    for (const uint32_t b : ach_tracker_boards(id)) sent.insert(b);
    if (boards != sent || boards.empty()) fail("the list's leaderboards and the tracker's are NOT the same");
    int own = 0;
    for (const AchDef &a : list.achievements) own += !ibara.by_event(a.event);
    const int n = static_cast<int>(list.achievements.size());
    if (n < 20 || n > 30) fail(std::to_string(n) + " achievements, not about 25");
    if (own < 5) fail("only " + std::to_string(own) + " events Ibara's list has not");
    if (!count_of(read_text(g.log_file), "List: " + std::to_string(n) + " achievements")) fail("the library did NOT read the list");
    g.note = "the list `" + list.game + "`: " + std::to_string(n) + " achievements (" + std::to_string(own) + " of events Ibara's has not), " +
             std::to_string(list.total_points()) + " points, " + std::to_string(boards.size()) +
             " leaderboards, every one the tracker's and the other way round, read by the library";
    // The plain credit's start (a group before this one) checked its credit and noted what it gave.
    if (!g.plain_ended) fail("the plain credit's start left NO note of its credit");
    g.note += "; the plain credit's start noted its game over at frame " + std::to_string(g.plain_over) + " and " + said(g.plain);
    return true;
  });
  // The scripted credit: a state once the boss is beaten, then the stage's end.
  S_.push_back([this] {
    const uint64_t f = machine_->frame();
    if (!g.saved_at && g.eyes.boss_at && f >= g.eyes.boss_at + 60 && g.last_ship) {
      save_state(0);
      g.saved_at = f;
    }
    return (g.eyes.clear_at && f >= g.eyes.clear_at + 20) || g.eyes.over || (g.play_from && f > g.play_from + kCoinAfter + kClearGiveUp);
  });
  struct Kept {
    std::vector<Due> sent;
    std::string log, records;
    uint64_t clear = 0;
    size_t happened = 0;
    bool loaded = false;
  };
  auto k = std::make_shared<Kept>();
  S_.push_back([this, k, pink, id] {
    k->sent = dues(ach_.reported());
    k->log = read_text(g.log_file);
    k->records = read_text(ach_records_file(opt_.data, id));
    k->clear = g.eyes.clear_at;
    const std::string wrong = differ(g.eyes.due, k->sent) + log_problem(k->log, k->sent);
    if (!wrong.empty()) fail("the scripted credit: " + wrong);
    std::vector<std::string> not_yet;
    for (const std::string &e : pink ? kPinkMust : kBlkMust)
      if (!g.eyes.done.count(e)) not_yet.push_back(e);
    if (!not_yet.empty()) fail("the script did NOT bring about " + listed(not_yet, 20));
    g.note += "; a scripted credit to its first stage's end gave " + said(k->sent) + ", each once, at the frame this test saw it, and no others";
    // The same end again, from a state: a casual credit.
    k->loaded = g.saved_at && k->clear && load_state(0);
    k->happened = ach_.happened().size();
    if (!k->loaded) fail("the state from before the clear was NOT loaded");
    return true;
  });
  S_.push_back([this, k] { return !k->loaded || machine_->frame() >= k->clear + 20 || st_->stage_frames > 3000; });
  fast(false);
  S_.push_back([this, k, id] {
    const std::vector<Due> again = dues(ach_.happened(), std::min(k->happened, ach_.happened().size()));
    const bool came = std::any_of(again.begin(), again.end(), [&](const Due &d) { return d.what == "stage_1_clear" && d.frame == k->clear; });
    if (k->loaded && !came) fail("the clear did NOT come again after the load");
    if (!rec_.casual) fail("the credit is NOT casual after the load");
    if (dues(ach_.reported()).size() != k->sent.size() || read_text(g.log_file) != k->log ||
        read_text(ach_records_file(opt_.data, id)) != k->records)
      fail("a casual credit REPORTED something");
    g.note += "; a state of frame " + std::to_string(g.saved_at) + " loaded, the tracker saw " + said(again) + " and none was reported";
    g.driving = false;
    return true;
  });
  // The Records page: this game's own list, what the two credits earned, and its foot.
  S_.push_back(key(SDL_SCANCODE_ESCAPE));
  S_.push_back(wait(6));
  select_entry(6);  // Quit to menu
  S_.push_back(key(SDL_SCANCODE_RETURN));
  S_.push_back(wait(20));
  select_entry(3);  // Collection
  S_.push_back(key(SDL_SCANCODE_RETURN));
  S_.push_back(wait(6));
  S_.push_back(key(SDL_SCANCODE_Q));  // round to its last tab, Records
  S_.push_back(wait(48));
  S_.push_back([this, k, name, id] {
    const AchList list = load_ach_list(ach_list_file(id));
    const RecordsView v = ach_.view(game_id());
    InkLog &ink = ink_log();
    ink.boxes.clear();
    ink.on = true;
    render();
    ink.on = false;
    const std::vector<InkBox> words = std::move(ink.boxes);
    ink.boxes.clear();
    auto shown = [&](const std::string &region, const std::string &text) {
      return std::any_of(words.begin(), words.end(), [&](const InkBox &b) { return b.region == region && b.text == text; });
    };
    int rows = 0;
    for (const AchDef &a : list.achievements) rows += shown("the achievement list", a.title);
    int boards = 0;
    for (const BoardDef &b : list.boards) boards += shown("the record's panel", b.title);
    std::set<std::string> earned;
    for (const std::vector<Due> &c : {g.plain, k->sent})
      for (const Due &d : c)
        if (!d.value) earned.insert(d.what);
    if (ui_->page() != Page::kRecords || game_id() != id) fail("NOT this game's Records page");
    if (v.achievements.size() != list.achievements.size() || rows < 8) fail("the Records page shows " + std::to_string(rows) + " of the list's titles");
    if (boards != static_cast<int>(list.boards.size())) fail("the Records page shows " + std::to_string(boards) + " of its leaderboards");
    if (v.earned != static_cast<int>(earned.size())) fail("the Records page says " + std::to_string(v.earned) + " earned, not " + std::to_string(earned.size()));
    g.note += "; the Records page shows its own list (" + std::to_string(rows) + " titles in sight, " + std::to_string(v.earned) + " earned, " +
              std::to_string(boards) + " leaderboards)";
    if (!shoot(name + ".png", g.note)) fail("a picture was not written");
    return true;
  });
  // The foot of the list, each longest line in sight.
  select_entry(static_cast<int>(load_ach_list(ach_list_file(id)).achievements.size()) - 1);
  S_.push_back(wait(48));
  S_.push_back([this, name] {
    if (!shoot(name + "-foot.png", g.note)) fail("a picture was not written");
    return true;
  });
  S_.push_back(key(SDL_SCANCODE_ESCAPE));
  S_.push_back(wait(10));
  S_.push_back([this, name] {
    st_->log->steps.push_back({name, g.bad.empty(), name + ".png", g.bad.empty() ? g.note : g.bad + ". " + g.note});
    quit_ = true;
    return true;
  });
}

// Its groups and its starts' steps, registered for run_selftest (selftest_groups.h).
namespace {
struct GamesAchSteps;
}  // namespace

template <>
void App::group_steps<GamesAchSteps>() {
  add_games_ach_steps();
}

namespace {

[[maybe_unused]] const bool kGroupSteps = selftest_steps(
    [](int p) { return p >= kBlkAchPlainSelftestPhase && p <= kPinkAchSixSelftestPhase; },
    &App::group_steps<GamesAchSteps>);
[[maybe_unused]] const bool kBlkAchPlainGroup = selftest_group("blk-ach-plain", 180, [](SelftestRun &r) {
  games_ach_selftests(r.log, r.options, kBlkAchPlainSelftestPhase);
});
[[maybe_unused]] const bool kBlkAchGroup = selftest_group("blk-ach", 190, [](SelftestRun &r) {
  games_ach_selftests(r.log, r.options, kBlkAchSelftestPhase);
});
[[maybe_unused]] const bool kPinkAchPlainGroup = selftest_group("pink-ach-plain", 200, [](SelftestRun &r) {
  games_ach_selftests(r.log, r.options, kPinkAchPlainSelftestPhase);
});
[[maybe_unused]] const bool kPinkAchSixGroup = selftest_group("pink-ach-six", 210, [](SelftestRun &r) {
  games_ach_selftests(r.log, r.options, kPinkAchSixSelftestPhase);
});
[[maybe_unused]] const bool kPinkAchGroup = selftest_group("pink-ach", 220, [](SelftestRun &r) {
  games_ach_selftests(r.log, r.options, kPinkAchSelftestPhase);
});

}  // namespace

}  // namespace rg
