// The ghost's self-test (ghost.h), the group `ghost`: no start of the program, boards alone, the three games side by
// side (Ibara's set is the self-test's; the others' zips are looked for in ROSEGARDEN_SELFTEST_ROMS).
//
// For each game, two credits from power-on with a fixed sequence of presses each (fire, the stick wandering, a bomb now
// and then, a coin and Start every three seconds so a game over is continued), cache timing, written as replays: A, and
// B with other presses and its coin 23 frames later. Each is long enough to play stage 1 through its boss into stage 2
// with no help from the self-test (nothing is set in the game's memory, which a replay could not repeat).
//   1. Both tracks made by GhostJob on worker threads from the replay files, and saved beside them.
//   2. Both replays played again on boards of their own, each followed by a GhostFollower against A's track, while this
//      file reads the game's memory itself, with addresses and rules of its own (`Eyes`):
//      ghost-own-<game>   each track against its board in every frame of its credit (the ship's place, on, hit, coming
//                         back or out, the shot, a bomb, the score); every mark against the memory (a stage's start
//                         where the stage changes, a boss's coming where its core enters the fight, its end where its
//                         health runs out or it goes; the game's frames and the score there); the files read back the
//                         same; and A against its own track: the ghost in the same place in every frame, and no
//                         difference at any mark.
//      ghost-other-<game> B against A's track: at each of B's marks the ghost stands at A's same mark; between them both
//                         go on by the game's frames (the ghost's from its mark equal B's from its), ahead when A passed
//                         the next mark sooner, over where A never came; its place on B's screen is its place less B's
//                         pan; the differences in score and in frames at each mark are B's memory's less A's; B's own
//                         marks as the follower found them are those of B's track. A picture: B's screen at some of these
//                         frames, the ghost marked in cyan and B's ship, by the same rule, in magenta.
//   3. ghost-files: A's file (Ibara's) and over a thousand made up from it and from nothing: damaged anywhere, cut short,
//      lying about their sizes, holding numbers out of range or out of order, from a newer version, of another game:
//      each refused with the problem it has; others changed at random inside a good frame read back whole or refused,
//      never past their end. The size of a credit's file stated. A replay that does not play back as recorded, and one
//      with no credit, give no track.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <future>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <vector>

#include "app.h"
#include "crc32.h"
#include "data_dir.h"
#include "ghost.h"
#include "machine_engine.h"
#include "miniz.h"
#include "png.h"
#include "replay.h"
#include "romset.h"
#include "selftest_groups.h"
#include "strings.h"
#include "utf8.h"

namespace rg {
namespace {

using B = ibara::Button;

const ibara::RtcTime kClock = {2026, 12, 18, 6, 12, 0, 0};  // the self-test's, so a run repeats

// This file's own reading of each game's memory (findings.md: "The ghost", "Bosses: health and time on screen",
// "Gadgets for Black Label and Pink Sweets").
struct Eyes {
  const char *game;
  const char *short_name;  // in the steps' names
  uint64_t frames;         // the credits' length from power-on: into stage 2 for both
  uint32_t counter, stage, scene, stage_byte;  // the stage counter (2 the first stage); or Pink Sweets' scene and byte
  int stages;
  uint32_t player;
  uint32_t on;
  uint32_t up, across, score, bombs, pieces, charge, pan;
  uint32_t slots, slot_size, s_up, s_across, s_health, s_score, s_generation, big;
};
constexpr Eyes kEyes[] = {
    {"ibara", "ibara", 13600, 0x0C286298, 0x0C392B08, 0, 0, 6, 0x0C283794, 0xDC, 0x10, 0x14, 0x270, 0x256, 0x257, 0,
     0x0C3929E0, 0x0C26CD40, 0xB4, 0x24, 0x28, 0x3C, 0x40, 0x82, 0x8000},
    {"ibarablk", "blk", 11300, 0x0C2B039C, 0x0C3C4170, 0, 0, 6, 0x0C29D1D8, 0xDC, 0x10, 0x14, 0x290, 0x25D, 0x25E, 0,
     0x0C3C4048, 0x0C286578, 0xB4, 0x24, 0x28, 0x3C, 0x40, 0x82, 0x8000},
    {"pinkswts", "pink", 15300, 0x0C4AE8B4, 0, 0x0C4535F7, 0x0C5C00CA, 7, 0x0C49C5DC, 0xCE, 0x18, 0x1C, 0x298, 0, 0,
     0x286, 0x0C5BFF8C, 0x0C416968, 0xCC, 0x2C, 0x30, 0x44, 0x48, 0x96, 0},
};
constexpr uint64_t kCoinA = 1500, kCoinB = 1523;
constexpr uint32_t kSeedA = 1, kSeedB = 2;
constexpr uint32_t kBossCore = 50000;  // a core scores this at least (findings.md)
constexpr int kFullShield = 0x80;
constexpr size_t kMostNoted = 4;  // wrong frames named in a note, at most

struct Mem {
  const std::vector<uint8_t> &ram;
  explicit Mem(const ibara::Machine &m) : ram(m.work_ram()) {}
  uint32_t u8(uint32_t a) const { return ram[a - ibara::Machine::kWorkRamBase]; }
  uint32_t u16(uint32_t a) const { return u8(a) << 8 | u8(a + 1); }
  uint32_t u32(uint32_t a) const { return u16(a) << 16 | u16(a + 2); }
  int whole(uint32_t a) const { return static_cast<int16_t>(u16(a)); }  // a 16.16's whole part
};

// What this file reads of a frame.
struct Seen {
  uint32_t counter = 0, score = 0;
  int stage = 0;  // 1 up; 0 out of the stages
  bool in_play = false;
  GhostShip ship = GhostShip::kOut;
  int across = 0, up = 0, pan = 0;
  bool shot = false;
  int bombs = 0, pieces = 0, charge = 0;
  struct Core {
    int slot = -1, generation = 0, health = 0;
    uint32_t kind = 0;
  };
  std::vector<Core> cores;    // live, health of their own, worth a boss's
  bool core_fights = false;   // one of them has its kind in the fight inside the playfield
  int ended = 0, beaten = 0;  // cores of the frame before that are no longer (their health ran out: beaten)
};

Seen see(const ibara::Machine &m, const Eyes &e, const Seen *before) {
  const Mem mem(m);
  Seen s;
  s.counter = mem.u32(e.counter);
  const bool scene = !e.scene || mem.u8(e.scene) != 0;
  const int c = e.stage ? static_cast<int>(mem.u8(e.stage)) : scene ? static_cast<int>((mem.u8(e.stage_byte) + 2) & 0xFF) : 0;
  s.stage = c >= 2 && c <= e.stages + 1 ? c - 1 : 0;
  const uint32_t st = mem.u8(e.player);
  s.in_play = scene && (st == e.on || st == 0xE0 || st == 0xA0);
  s.ship = !s.in_play ? GhostShip::kOut : st == 0xE0 ? GhostShip::kHit : st == 0xA0 ? GhostShip::kBack : GhostShip::kOn;
  s.up = mem.whole(e.player + e.up);
  s.across = mem.whole(e.player + e.across);
  s.pan = mem.whole(e.pan);
  s.score = mem.u32(e.player + e.score);
  s.shot = !(m.input_ports()[1] & 0x10);
  if (e.bombs) {
    s.bombs = static_cast<int>(mem.u8(e.player + e.bombs));
    s.pieces = static_cast<int>(mem.u8(e.player + e.pieces));
  }
  if (e.charge) s.charge = static_cast<int>(mem.u8(e.player + e.charge));
  auto slot = [&](int i) { return e.slots + static_cast<uint32_t>(i) * e.slot_size; };
  std::set<uint32_t> fighting;
  for (int i = 0; i < 192; ++i) {
    const uint32_t a = slot(i), flags = mem.u32(a), kind = mem.u32(a + 4);
    const int health = static_cast<int16_t>(mem.u16(a + e.s_health));
    if (!(flags & 0x80000000u) || (flags & 0x4000u) || health <= 0) continue;
    const int up = mem.whole(a + e.s_up), across = mem.whole(a + e.s_across);
    if ((flags & 0x100u) && up >= 0 && up < 320 && across >= 392 && across < 632) fighting.insert(kind);
    if (mem.u32(a + e.s_score) >= kBossCore && (!e.big || (flags & e.big)))
      s.cores.push_back({i, static_cast<int>(mem.u16(a + e.s_generation)), health, kind});
  }
  for (const Seen::Core &k : s.cores) s.core_fights = s.core_fights || fighting.count(k.kind);
  if (before)
    for (const Seen::Core &k : before->cores) {
      const bool still = std::any_of(s.cores.begin(), s.cores.end(),
                                     [&](const Seen::Core &d) { return d.slot == k.slot && d.generation == k.generation; });
      if (still) continue;
      ++s.ended;
      const uint32_t a = slot(k.slot);
      if (static_cast<int>(mem.u16(a + e.s_generation)) == k.generation && static_cast<int16_t>(mem.u16(a + e.s_health)) <= 0)
        ++s.beaten;
    }
  return s;
}

// A bomb set off between two frames, by the achievements' rule (findings.md), from this file's reading.
bool bomb_between(const Seen &p, const Seen &s, const Eyes &e) {
  if (!p.in_play || !s.in_play || s.score < p.score) return false;
  if (e.bombs) {
    const bool built = s.bombs > p.bombs && s.pieces < p.pieces;
    if (s.bombs < p.bombs || (s.pieces < p.pieces && !built)) return true;
  }
  return e.charge && p.ship == GhostShip::kOn && s.ship == GhostShip::kOn && p.charge >= kFullShield && s.charge == 0;
}

// The presses: whether button `bit` (kOrder) is held `t` frames after the coin, the same every run (a fixed generator,
// as the achievements' credit has it), and a coin and Start every 180 frames from 400 on, so a game over is continued
// (unless `continues` is false: then the credit ends at its first game over).
class Presses {
 public:
  Presses(uint32_t seed, uint64_t len, bool continues = true) : mask_(len, 0) {
    uint32_t s = seed;
    auto next = [&s](uint32_t n) {
      s = s * 1103515245u + 12345u;
      return (s >> 16) % n;
    };
    auto hold = [this](size_t bit, uint64_t from, uint64_t n) {
      for (uint64_t t = from; t < from + n && t < mask_.size(); ++t) mask_[t] |= static_cast<uint16_t>(1u << bit);
    };
    hold(0, 0, 6);
    hold(1, 60, 6);
    hold(2, 200, 6);
    hold(2, 300, 6);
    for (uint64_t t = 400; t + 60 < mask_.size(); t += 60) {
      hold(2, t, 50);
      const size_t dir = 4 + next(6) % 6;
      const uint64_t n = 5 + next(31);  // each drawn in a statement of its own (ach_selftest.cpp says why)
      const uint64_t from = t + 3 + next(13);
      hold(dir == 8 ? 4 : dir == 9 ? 5 : dir, from, n);
    }
    for (uint64_t t = 900; t + 60 < mask_.size(); t += 240)
      if (next(4) == 0) hold(3, t + 55, 4);
    for (uint64_t t = 400; continues && t < mask_.size(); ++t) {
      if (t % 180 >= 51 && t % 180 < 55) mask_[t] |= 1;
      if (t % 180 >= 57 && t % 180 < 59) mask_[t] |= 2;
    }
  }
  bool held(size_t bit, uint64_t t) const { return t < mask_.size() && (mask_[t] & (1u << bit)); }

 private:
  std::vector<uint16_t> mask_;
};
constexpr B kOrder[] = {B::coin1, B::start1, B::p1_b1, B::p1_b2, B::p1_left, B::p1_right, B::p1_up, B::p1_down};

// A replay of `frames` frames with these presses from `coin`, as the program records one (Replay::note: a button down
// for the frame about to run, counted from 1), the board's factory-fresh EEPROM, cache timing. Its end is not known
// (end_ram 0), so a track made from it is not held to one.
Replay credit_replay(const std::string &game, const Eeprom &eeprom, uint32_t seed, uint64_t coin, uint64_t frames) {
  Replay r;
  r.begin(game, kClock, eeprom);
  r.cpu_timing = ibara::Machine::CpuTiming::cache;
  r.credit = true;
  r.recorded = "2026-12-18T06:12:00";
  r.frames = frames;
  const Presses p(seed, frames);
  for (size_t bit = 0; bit < std::size(kOrder); ++bit) {
    uint64_t down = 0;
    for (uint64_t f = 1; f <= frames + 1; ++f) {
      const bool held = f <= frames && f >= coin && p.held(bit, f - coin);
      if (held && !down) down = f;
      if (!held && down) {
        r.inputs.push_back({down, kOrder[bit], f - down});
        down = 0;
      }
    }
  }
  std::sort(r.inputs.begin(), r.inputs.end(),
            [](const ReplayInput &a, const ReplayInput &b) { return a.frame + a.hold < b.frame + b.hold; });
  return r;
}

std::string mark_name(const GhostMark &k) {
  const std::string s = "stage " + std::to_string(k.stage);
  if (k.kind == GhostMarkKind::kStage) return s + " began";
  return s + " boss " + std::to_string(k.boss) + (k.kind == GhostMarkKind::kBossComes ? " came" : k.beaten ? " beaten" : " left");
}

std::string signed_text(int64_t v) { return (v > 0 ? "+" : v < 0 ? "-" : "") + shown_score(v < 0 ? -v : v); }

const char *ship_name(GhostShip s) {
  switch (s) {
    case GhostShip::kOn: return "on";
    case GhostShip::kHit: return "hit";
    case GhostShip::kBack: return "coming back";
    default: return "out";
  }
}

// Wrong frames, named up to kMostNoted, counted beyond.
struct Faults {
  size_t count = 0;
  std::string text;
  void add(const std::string &what) {
    if (count++ < kMostNoted) text += (text.empty() ? "" : "; ") + what;
  }
  std::string said(const char *of) const {
    if (!count) return {};
    return std::string(of) + " WRONG in " + std::to_string(count) + " frames: " + text + (count > kMostNoted ? "; ..." : "");
  }
};

// A picture of the present's screen with the ghost and the ship marked.
struct Panel {
  std::vector<uint32_t> upright;  // 240 x 320
  int gx = 0, gy = 0, sx = 0, sy = 0;
  bool ghost = false;
};

// One replay played and followed.
struct Followed {
  std::vector<Seen> seen;  // board frame n (from 1) at n - 1
  std::vector<GhostMark> present_marks;
  std::vector<GhostSplit> splits;
  Faults track, follow;   // the board's own track against the memory; the follower against what it should say
  size_t together = 0, ahead = 0, over = 0, frames = 0, bombs = 0, hits = 0, shot = 0, on_screen = 0;
  std::vector<Panel> panels;
  std::string problem;
  double seconds = 0;
};

// Plays `r` on a board of its own (`roms` become its), followed against `ghost`, while its own track `own` and the
// follower are checked against the memory in every frame. `self`: `ghost` is `own`.
Followed follow(ibara::Roms roms, const Replay &r, const Eyes &e, std::shared_ptr<const GhostTrack> ghost,
                const GhostTrack &own, bool self) {
  Followed out;
  const auto t0 = std::chrono::steady_clock::now();
  ibara::Machine m(std::move(roms), r.clock);
  m.set_cpu_timing(r.cpu_timing);
  ibara::recomp::use_recompiler(m);
  m.set_eeprom(r.eeprom);
  ReplayPlayer player(r);
  GhostFollower fol;
  fol.reset(e.game, ghost);
  const GhostTrack &g = *ghost;
  out.seen.reserve(r.frames);
  // The panels' frames: in stage 1, in its boss, after it, in stage 2 (where B is ahead or behind A).
  std::vector<uint32_t> panel_at;
  int64_t first_ahead = -1;
  while (m.frame() < player.frames()) {
    player.apply(m);
    m.run_frame();
    const Seen *before = out.seen.empty() ? nullptr : &out.seen.back();
    out.seen.push_back(see(m, e, before));
    const Seen &s = out.seen.back();
    fol.frame(m);
    const uint64_t n = m.frame() - 1;  // the frame's number from 0
    if (n < own.first_frame || n - own.first_frame >= own.frames.size()) continue;
    const auto i = static_cast<uint32_t>(n - own.first_frame);
    ++out.frames;
    const std::string at = "frame " + std::to_string(n + 1);

    // The board's own track against the memory.
    const GhostFrame &f = own.frames[i];
    if (f.across != s.across || f.up != s.up)
      out.track.add(at + ": the track has the ship at " + std::to_string(f.across) + "," + std::to_string(f.up) + ", the memory " +
                    std::to_string(s.across) + "," + std::to_string(s.up));
    if (f.ship != s.ship) out.track.add(at + ": the track has it " + ship_name(f.ship) + ", the memory " + ship_name(s.ship));
    if (f.shot != s.shot) out.track.add(at + ": the shot " + (f.shot ? "held" : "not held") + " in the track");
    const bool bomb = before && bomb_between(*before, s, e);
    if (f.bomb != bomb) out.track.add(at + ": a bomb " + (f.bomb ? "in the track, not in the memory" : "in the memory, not in the track"));
    if (own.score_at(i) != s.score)
      out.track.add(at + ": the track's score " + std::to_string(own.score_at(i)) + ", the memory's " + std::to_string(s.score));
    out.bombs += bomb;
    out.hits += f.ship == GhostShip::kHit && before && before->ship != GhostShip::kHit;
    out.shot += f.shot;

    // The follower.
    const GhostNow &now = fol.now();
    const std::vector<GhostMark> &pm = fol.present().marks();
    if (pm.empty()) {
      out.follow.add(at + ": the follower has no mark in the credit");
      continue;
    }
    const GhostMark &mine = pm.back();
    if (self) {
      if (now.relation != GhostNow::Relation::kTogether || now.frame != i || now.x != s.across - s.pan ||
          now.y != 319 - s.up || !(now.ship == f) || now.difference != 0)
        out.follow.add(at + ": the ghost of the same run is at track frame " + std::to_string(now.frame) + " (" +
                       std::to_string(now.x) + "," + std::to_string(now.y) + "), not " + std::to_string(i) + " (" +
                       std::to_string(s.across - s.pan) + "," + std::to_string(319 - s.up) + "), difference " +
                       std::to_string(now.difference));
      ++out.together;
      out.on_screen += now.on_screen;
      continue;
    }
    // Another run: the ghost at its own same mark, gone on by as many of the game's frames.
    int gm = -1;
    for (size_t k = 0; k < g.marks.size(); ++k)
      if (g.marks[k].same_place(mine)) gm = static_cast<int>(k);
    const Seen &at_mark = out.seen[own.first_frame + mine.frame];
    const uint32_t since = s.counter - at_mark.counter;
    if (gm < 0) {
      if (now.relation != GhostNow::Relation::kOver) out.follow.add(at + ": A never came to " + mark_name(mine) + " yet the ghost is shown");
      ++out.over;
      continue;
    }
    const GhostMark &gmk = g.marks[static_cast<size_t>(gm)];
    if (now.relation == GhostNow::Relation::kOver) {
      if (g.at.back() - gmk.at >= since) out.follow.add(at + ": the ghost is over, yet A's track goes on past " + std::to_string(since) + " game frames from " + mark_name(gmk));
      ++out.over;
      continue;
    }
    if (now.frame >= g.frames.size() || now.frame < gmk.frame || g.at[now.frame] - gmk.at != since) {
      out.follow.add(at + ": the ghost is " + std::to_string(now.frame < g.at.size() ? g.at[now.frame] - gmk.at : 0) +
                     " game frames from A's " + mark_name(gmk) + ", B " + std::to_string(since) + " from its own");
      continue;
    }
    bool passed = false;
    for (size_t k = static_cast<size_t>(gm) + 1; k < g.marks.size(); ++k) passed = passed || g.marks[k].frame <= now.frame;
    if (passed != (now.relation == GhostNow::Relation::kAhead))
      out.follow.add(at + ": the ghost is " + (passed ? "past" : "not past") + " A's next mark but says otherwise");
    const GhostFrame &gf = g.frames[now.frame];
    if (now.x != gf.across - s.pan || now.y != 319 - gf.up || !(now.ship == gf))
      out.follow.add(at + ": the ghost's place on B's screen is " + std::to_string(now.x) + "," + std::to_string(now.y) + ", not " +
                     std::to_string(gf.across - s.pan) + "," + std::to_string(319 - gf.up));
    if (now.difference != static_cast<int64_t>(s.score) - static_cast<int64_t>(g.score_at(now.frame)))
      out.follow.add(at + ": the difference in score is " + std::to_string(now.difference));
    if (now.present_in_boss != (mine.kind == GhostMarkKind::kBossComes)) out.follow.add(at + ": B's boss is said wrongly");
    if (passed) {
      ++out.ahead;
      if (first_ahead < 0) first_ahead = static_cast<int64_t>(i);
    } else {
      ++out.together;
    }
    out.on_screen += now.on_screen;
    // Pictures: 600 frames into stage 1, 240 into the first boss, 90 after the ghost went ahead, 300 into stage 2.
    const bool want = (mine.kind == GhostMarkKind::kStage && mine.stage == 1 && i == mine.frame + 600) ||
                      (mine.kind == GhostMarkKind::kBossComes && mine.boss == 1 && mine.stage == 1 && i == mine.frame + 240) ||
                      (first_ahead >= 0 && static_cast<int64_t>(i) == first_ahead + 90) ||
                      (mine.kind == GhostMarkKind::kStage && mine.stage == 2 && i == mine.frame + 300);
    if (want && out.panels.size() < 4) {
      Panel p;
      const std::vector<uint32_t> &src = m.screen();
      constexpr int W = ibara::Machine::kScreenWidth;  // 320, the board's; upright it is the height
      p.upright.resize(240 * 320);
      for (int y = 0; y < 320; ++y)
        for (int x = 0; x < 240; ++x) p.upright[static_cast<size_t>(y) * 240 + x] = src[static_cast<size_t>(x) * W + (W - 1 - y)];
      p.ghost = now.on_screen;
      p.gx = now.x;
      p.gy = now.y;
      p.sx = s.across - s.pan;
      p.sy = 319 - s.up;
      out.panels.push_back(std::move(p));
    }
  }
  out.present_marks = fol.present().marks();
  out.splits = fol.splits();
  out.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  return out;
}

// The marks of a board's track against the memory of that board: what is wrong, empty when right.
std::vector<std::string> check_marks(const GhostTrack &t, const std::vector<Seen> &seen) {
  std::vector<std::string> bad;
  if (t.first_frame >= seen.size() || t.first_frame == 0) return {"the track's first frame is not in the credit"};
  const Seen &zero = seen[t.first_frame];
  for (size_t i = 0; i < t.marks.size(); ++i) {
    const GhostMark &k = t.marks[i];
    const uint64_t n = t.first_frame + k.frame;
    if (n >= seen.size()) {
      bad.push_back(mark_name(k) + ": its frame is past the credit");
      continue;
    }
    const Seen &s = seen[n], &p = seen[n - 1];
    std::string why;
    if (k.at != s.counter - zero.counter)
      why += "; its game frame " + std::to_string(k.at) + " is not the counter's " + std::to_string(s.counter - zero.counter);
    if (k.score != s.score) why += "; its score " + std::to_string(k.score) + " is not the memory's " + std::to_string(s.score);
    if (k.stage != s.stage) why += "; the memory is in stage " + std::to_string(s.stage);
    const bool ends_here = std::any_of(t.marks.begin(), t.marks.end(), [&](const GhostMark &o) {
      return o.frame == k.frame && o.kind == GhostMarkKind::kBossEnds;
    });
    switch (k.kind) {
      case GhostMarkKind::kStage:
        if (p.stage == s.stage) why += "; the stage did not change there";
        break;
      case GhostMarkKind::kBossComes:
        if (!s.core_fights) why += "; no boss's core is in the fight there";
        if (p.core_fights && !ends_here) why += "; one was in the fight the frame before";
        break;
      case GhostMarkKind::kBossEnds:
        if (s.ended == 0) why += "; no boss's core ended there";
        if (k.beaten && s.beaten == 0) why += "; it is beaten, but no core's health ran out";
        break;
    }
    if (!why.empty()) bad.push_back(mark_name(k) + " (frame " + std::to_string(n + 1) + ")" + why);
  }
  // And no stage's start the track missed.
  for (uint64_t n = t.first_frame + 1; n < t.first_frame + t.frames.size() && n < seen.size(); ++n)
    if (seen[n].stage != 0 && seen[n].stage != seen[n - 1].stage &&
        std::none_of(t.marks.begin(), t.marks.end(), [&](const GhostMark &k) {
          return k.kind == GhostMarkKind::kStage && t.first_frame + k.frame == n;
        }) &&
        std::none_of(t.marks.begin(), t.marks.end(), [&](const GhostMark &k) {
          return k.kind == GhostMarkKind::kStage && k.stage == seen[n].stage;
        }))
      bad.push_back("stage " + std::to_string(seen[n].stage) + " began at frame " + std::to_string(n + 1) + " with no mark");
  return bad;
}

std::string marks_text(const std::vector<GhostMark> &marks) {
  std::string s;
  for (const GhostMark &k : marks) s += (s.empty() ? "" : ", ") + mark_name(k) + " at " + std::to_string(k.at);
  return s;
}

struct GameRun {
  const Eyes *eyes = nullptr;
  const GameDesc *game = nullptr;
  std::filesystem::path set, dir;
  std::string skipped, problem;
  std::shared_ptr<GhostTrack> track_a;
  GhostTrack track_b;
  std::string bytes_a;
  size_t file_a = 0, file_b = 0;
  double job_seconds = 0, follow_seconds = 0;
  bool own_ok = false, other_ok = false;
  std::string own_note, other_note;
  std::vector<Panel> panels;
};

bool read_roms(const GameRun &g, ibara::Roms &roms, std::string &problem) {
  RomSetResult r = read_rom_set(g.set, g.game);
  if (!r.problems.empty()) {
    problem = "its set could not be read: " + describe(r.problems);
    return false;
  }
  const ibara::Game *mg = ibara::find_game(g.game->mame_set);
  if (!mg) {
    problem = "the machine does not know it";
    return false;
  }
  try {
    roms = ibara::Roms::from_files(std::move(r.files.data[0]), std::move(r.files.data[1]), std::move(r.files.data[2]),
                                   r.files.data[3], *mg);
  } catch (const ibara::RomError &e) {
    problem = e.what();
    return false;
  }
  return true;
}

std::string read_bytes(const std::filesystem::path &p) {
  std::ifstream in(p, std::ios::binary);
  return in ? std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>()) : std::string();
}

void run_game(GameRun &g) {
  const Eyes &e = *g.eyes;
  ibara::Roms roms;
  if (!read_roms(g, roms, g.problem)) return;
  Eeprom eeprom{};
  {
    const ibara::Machine fresh(roms, kClock);
    eeprom = fresh.eeprom();
  }
  const Replay ra = credit_replay(e.game, eeprom, kSeedA, kCoinA, e.frames);
  const Replay rb = credit_replay(e.game, eeprom, kSeedB, kCoinB, e.frames);
  std::error_code ec;
  std::filesystem::remove_all(g.dir, ec);
  std::filesystem::create_directories(g.dir, ec);
  const std::filesystem::path fa = g.dir / (std::string(e.game) + "-20261218-061200.toml");
  const std::filesystem::path fb = g.dir / (std::string(e.game) + "-20261218-061201.toml");
  std::ofstream(fa, std::ios::binary) << replay_text(ra, false);
  std::ofstream(fb, std::ios::binary) << replay_text(rb, false);

  // 1. The tracks, on worker threads, as the program makes them.
  const auto t0 = std::chrono::steady_clock::now();
  GhostJob ja, jb;
  const bool started = ja.start(roms, fa) && jb.start(std::move(roms), fb);
  ja.wait();
  jb.wait();
  g.job_seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  if (!started || !ja.problem().empty() || !jb.problem().empty()) {
    g.problem = "the tracks were not made: " + ja.problem() + (jb.problem().empty() ? "" : " / " + jb.problem());
    return;
  }
  g.track_a = std::make_shared<GhostTrack>(ja.track());
  g.track_b = jb.track();
  g.bytes_a = read_bytes(ghost_file(fa));
  g.file_a = g.bytes_a.size();
  g.file_b = read_bytes(ghost_file(fb)).size();
  GhostTrack back_a, back_b;
  const std::string la = load_ghost(ghost_file(fa), e.game, back_a), lb = load_ghost(ghost_file(fb), e.game, back_b);
  const bool beside = ja.file() == ghost_file(fa) && ja.file().parent_path() == fa.parent_path();
  const bool round = la.empty() && lb.empty() && back_a.same(*g.track_a) && back_b.same(g.track_b);

  // 2. Both played again and followed against A's track.
  if (!read_roms(g, roms, g.problem)) return;
  const auto t1 = std::chrono::steady_clock::now();
  ibara::Roms roms_b = roms;
  auto fut = std::async(std::launch::async, follow, std::move(roms_b), std::cref(rb), std::cref(e),
                        std::shared_ptr<const GhostTrack>(g.track_a), std::cref(g.track_b), false);
  Followed a = follow(std::move(roms), ra, e, g.track_a, *g.track_a, true);
  Followed b = fut.get();
  g.follow_seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t1).count();
  const GhostTrack &ta = *g.track_a, &tb = g.track_b;

  // ghost-own: the tracks against their boards, the files, and A against itself.
  {
    std::string n, wrong;
    const std::vector<std::string> ma = check_marks(ta, a.seen), mb = check_marks(tb, b.seen);
    auto has = [](const GhostTrack &t, GhostMarkKind k, int stage) {
      return std::any_of(t.marks.begin(), t.marks.end(), [&](const GhostMark &m) { return m.kind == k && m.stage == stage; });
    };
    const bool reach = has(ta, GhostMarkKind::kBossComes, 1) && has(ta, GhostMarkKind::kBossEnds, 1) &&
                       has(ta, GhostMarkKind::kStage, 2) && has(tb, GhostMarkKind::kBossEnds, 1) &&
                       has(tb, GhostMarkKind::kStage, 2);
    bool splits_zero = a.splits.size() == ta.marks.size();
    for (const GhostSplit &s : a.splits)
      splits_zero = splits_zero && s.ghost_has && s.timed && s.score_difference == 0 && s.frames_difference == 0;
    const bool whole = a.frames == ta.frames.size() && b.frames == tb.frames.size() &&
                       ta.first_frame + ta.frames.size() == e.frames && tb.first_frame + tb.frames.size() == e.frames;
    if (!a.track.count && !b.track.count && ma.empty() && mb.empty() && reach && round && beside && whole && splits_zero &&
        !a.follow.count && a.together == ta.frames.size()) {
      g.own_ok = true;
    }
    for (const std::string &x : ma) wrong += "; A's " + x;
    for (const std::string &x : mb) wrong += "; B's " + x;
    if (!reach) wrong += "; a credit did NOT reach stage 1's boss's end and stage 2";
    if (!round) wrong += "; a file did NOT read back the same (" + la + lb + ")";
    if (!beside) wrong += "; A's file is not beside its replay";
    if (!whole) wrong += "; a track does not cover its credit to the replay's end";
    if (!splits_zero) wrong += "; A against itself has a difference at a mark";
    if (a.track.count) wrong += "; A: " + a.track.said("its track");
    if (b.track.count) wrong += "; B: " + b.track.said("its track");
    if (a.follow.count) wrong += "; " + a.follow.said("A's ghost of itself");
    char head[400];
    std::snprintf(head, sizeof head,
                  "A: %zu frames of its credit from frame %llu, its ship, state, shot, bombs (%zu) and score the "
                  "memory's in every one (hit %zu times, shot held in %zu); B the same over %zu frames (%zu bombs). ",
                  ta.frames.size(), static_cast<unsigned long long>(ta.first_frame + 1), a.bombs, a.hits, a.shot,
                  tb.frames.size(), b.bombs);
    n = head;
    n += "A's marks, each where the memory has it: " + marks_text(ta.marks) + ". B's: " + marks_text(tb.marks) + ". ";
    char tail[400];
    std::snprintf(tail, sizeof tail,
                  "A followed against its own track: the ghost at its own frame and place in all %zu frames (%zu on "
                  "screen), %zu marks with no difference. Files beside the replays, %zu and %zu bytes (%.2f bytes a "
                  "frame), read back the same. Tracks made in %.0f s on two worker threads, followed in %.0f s.",
                  a.together, a.on_screen, a.splits.size(), g.file_a, g.file_b,
                  static_cast<double>(g.file_a) / static_cast<double>(std::max<size_t>(1, ta.frames.size())), g.job_seconds,
                  g.follow_seconds);
    n += tail;
    g.own_note = n + wrong;
  }

  // ghost-other: B against A's track.
  {
    std::string wrong;
    bool splits_ok = !b.splits.empty();
    bool differs = false;
    std::string splits;
    const Seen &b0 = b.seen[tb.first_frame];
    for (const GhostSplit &s : b.splits) {
      const Seen &at = b.seen[tb.first_frame + s.mark.frame];
      std::string one = mark_name(s.mark);
      if (!s.ghost_has) {
        one += ": A never came";
      } else {
        const int64_t want_score = static_cast<int64_t>(at.score) - static_cast<int64_t>(s.ghost.score);
        const int64_t want_frames = static_cast<int64_t>(at.counter - b0.counter) - static_cast<int64_t>(s.ghost.at);
        const bool right = s.timed && s.score_difference == want_score && s.frames_difference == want_frames &&
                           s.ghost.same_place(s.mark);
        splits_ok = splits_ok && right;
        differs = differs || s.frames_difference != 0;
        one += ": " + signed_text(s.frames_difference) + " frames, score " + signed_text(s.score_difference) +
               (right ? "" : " (WRONG: the memory says " + signed_text(want_frames) + " frames, score " + signed_text(want_score) + ")");
      }
      splits += (splits.empty() ? "" : "; ") + one;
    }
    const bool own_marks = b.present_marks == tb.marks;
    const bool panels = b.panels.size() >= 3;
    g.other_ok = !b.follow.count && splits_ok && differs && own_marks && panels && b.together > 0;
    if (b.follow.count) wrong += "; " + b.follow.said("B's ghost");
    if (!splits_ok) wrong += "; a difference at a mark is WRONG";
    if (!differs) wrong += "; B reached every mark at the same game frame as A: no test of the alignment";
    if (!own_marks) wrong += "; the follower's own marks of B are NOT those of B's track (" + marks_text(b.present_marks) + ")";
    if (!panels) wrong += "; only " + std::to_string(b.panels.size()) + " pictures were taken";
    char head[300];
    std::snprintf(head, sizeof head,
                  "B followed against A's track in all %zu frames of its credit: the ghost together with it in %zu, ahead "
                  "(A past the next mark sooner) in %zu, over in %zu, on B's screen in %zu; its place, frame and "
                  "difference right in every one. At B's marks against A's: ",
                  b.frames, b.together, b.ahead, b.over, b.on_screen);
    g.other_note = head + splits + "." + wrong;
    g.panels = std::move(b.panels);
  }
}

// ---------------------------------------------------------------------------------------------------------------
// The files

// The file a body makes, with its sizes as given (0: the true ones) and a right CRC.
std::string framed(const std::string &raw, uint32_t format, uint32_t raw_len = 0, int64_t z_len_add = 0) {
  mz_ulong zlen = mz_compressBound(static_cast<mz_ulong>(raw.size()));
  std::string z(zlen, '\0');
  mz_compress2(reinterpret_cast<unsigned char *>(z.data()), &zlen, reinterpret_cast<const unsigned char *>(raw.data()),
               static_cast<mz_ulong>(raw.size()), 6);
  z.resize(zlen);
  std::string out = "RGGHOST";
  out += '\0';
  auto put32 = [&out](uint32_t v) {
    for (int i = 0; i < 4; ++i) out += static_cast<char>((v >> (8 * i)) & 0xFF);
  };
  put32(format);
  put32(raw_len ? raw_len : static_cast<uint32_t>(raw.size()));
  put32(static_cast<uint32_t>(static_cast<int64_t>(z.size()) + z_len_add));
  out += z;
  put32(ibara::crc32(0, out.data(), out.size()));
  return out;
}

std::string unframe(const std::string &file) {
  if (file.size() < 24) return {};
  auto le = [&file](size_t at) {
    uint32_t v = 0;
    for (int i = 0; i < 4; ++i) v |= static_cast<uint32_t>(static_cast<uint8_t>(file[at + i])) << (8 * i);
    return v;
  };
  std::string raw(le(12), '\0');
  const size_t got = tinfl_decompress_mem_to_mem(raw.data(), raw.size(), file.data() + 20, le(16), TINFL_FLAG_PARSE_ZLIB_HEADER);
  return got == raw.size() ? raw : std::string();
}

const char *problem_name(GhostProblem p) {
  switch (p) {
    case GhostProblem::kNone: return "read";
    case GhostProblem::kUnreadable: return "unreadable";
    case GhostProblem::kNotGhost: return "not a ghost";
    case GhostProblem::kTooNew: return "too new";
    case GhostProblem::kDamaged: return "damaged";
    case GhostProblem::kOtherGame: return "another game's";
  }
  return "?";
}

void files_step(SelftestLog &log, const std::vector<std::unique_ptr<GameRun>> &runs, const std::filesystem::path &data) {
  SelftestLog::Step step{"ghost-files", false, "", ""};
  const GameRun *base_run = nullptr;
  for (const auto &r : runs)
    if (r->track_a && !r->bytes_a.empty() && std::string(r->eyes->game) == "ibara") base_run = r.get();
  if (!base_run) {
    step.note = "Ibara's track was not made, so there is no file to start from";
    log.steps.push_back(step);
    return;
  }
  const std::string game = base_run->eyes->game;
  const std::string base = base_run->bytes_a;
  const std::string raw = unframe(base);
  GhostTrack t;
  const GhostProblem control = ghost_problem(base, game, &t);
  std::mt19937 rng(20261223);
  auto pick = [&rng](size_t n) { return n ? static_cast<size_t>(rng() % n) : 0; };
  struct Case {
    std::string bytes, expect = "ibara";
    std::set<GhostProblem> want;
    const char *what;
  };
  std::vector<Case> cases;
  const std::set<GhostProblem> damaged = {GhostProblem::kDamaged};
  // Anywhere in the file, a few bytes changed.
  for (int i = 0; i < 300; ++i) {
    Case c{base, game, damaged, "bytes changed"};
    const size_t n = 1 + pick(8);
    bool magic = false;
    for (size_t k = 0; k < n; ++k) {
      const size_t at = pick(c.bytes.size());
      c.bytes[at] = static_cast<char>(c.bytes[at] ^ (1 + pick(255)));
      magic = magic || at < 8;
    }
    if (magic) c.want = {GhostProblem::kNotGhost};
    cases.push_back(c);
  }
  // Cut short.
  for (int i = 0; i < 200; ++i) {
    const size_t len = pick(base.size());
    cases.push_back({base.substr(0, len), game, len < 8 ? std::set<GhostProblem>{GhostProblem::kNotGhost} : damaged, "cut short"});
  }
  // Nothing like one, and the magic followed by nothing like one; one too large to be one.
  for (int i = 0; i < 100; ++i) {
    std::string b(pick(4096), '\0');
    for (char &ch : b) ch = static_cast<char>(rng());
    if (b.size() >= 8 && b.compare(0, 8, base, 0, 8) == 0) b[0] = 'x';
    cases.push_back({b, game, {GhostProblem::kNotGhost}, "random bytes"});
  }
  for (int i = 0; i < 80; ++i) {
    std::string b = base.substr(0, 8) + std::string(pick(4096), '\0');
    for (size_t k = 8; k < b.size(); ++k) b[k] = static_cast<char>(rng());
    cases.push_back({b, game, damaged, "the magic, then random bytes"});
  }
  {
    std::string b = base.substr(0, 8) + std::string(kGhostMaxFile, '\0');
    cases.push_back({b, game, damaged, "larger than any"});
  }
  // A good CRC over a frame that lies.
  for (int i = 0; i < 20; ++i) cases.push_back({framed(raw, kGhostFormat + 1 + static_cast<uint32_t>(pick(1000))), game, {GhostProblem::kTooNew}, "a newer format"});
  cases.push_back({framed(raw, 0xFFFFFFFFu), game, {GhostProblem::kTooNew}, "a newer format"});
  cases.push_back({framed(raw, 0), game, damaged, "format 0"});
  for (int i = 0; i < 20; ++i) {
    const auto len = static_cast<uint32_t>(raw.size());
    const uint32_t lie = i % 2 ? len + 1 + static_cast<uint32_t>(pick(5000)) : 1 + static_cast<uint32_t>(pick(len - 1));
    cases.push_back({framed(raw, kGhostFormat, lie), game, damaged, "its body's size wrong"});
  }
  for (uint32_t lie : {0x7FFFFFFFu, 0xFFFFFFFFu, (8u << 20) + 1, 64u << 20}) cases.push_back({framed(raw, kGhostFormat, lie), game, damaged, "a huge body"});
  for (int i = 0; i < 10; ++i) {
    const int64_t add = i % 2 ? 1 + static_cast<int64_t>(pick(100)) : -1 - static_cast<int64_t>(pick(100));
    cases.push_back({framed(raw, kGhostFormat, 0, add), game, damaged, "its deflated size wrong"});
  }
  for (int i = 0; i < 10; ++i) cases.push_back({framed(raw + std::string(1 + pick(16), '\x5a'), kGhostFormat), game, damaged, "bytes after its body"});
  for (int i = 0; i < 30; ++i) cases.push_back({framed(raw.substr(0, pick(raw.size())), kGhostFormat), game, damaged, "its body cut short"});
  // The body's own fields. Its layout: id length, id, replay frames (8), CRCs (4+4), first frame (8), cut (1), counts (3x4).
  const size_t counts = 1 + game.size() + 8 + 4 + 4 + 8 + 1, frames0 = counts + 12;
  auto with = [&](size_t at, uint32_t v, size_t width) {
    std::string r = raw;
    for (size_t k = 0; k < width; ++k) r[at + k] = static_cast<char>((v >> (8 * k)) & 0xFF);
    return framed(r, kGhostFormat);
  };
  for (uint32_t v : {0u, kGhostMaxFrames + 1, 0xFFFFFFFFu, static_cast<uint32_t>(t.frames.size() + 1), static_cast<uint32_t>(t.frames.size() - 1)})
    cases.push_back({with(counts, v, 4), game, damaged, "a wrong count of frames"});
  for (uint32_t v : {0u, static_cast<uint32_t>(t.frames.size() + 1), 0xFFFFFFFFu, static_cast<uint32_t>(t.scores.size() + 1)})
    cases.push_back({with(counts + 4, v, 4), game, damaged, "a wrong count of scores"});
  for (uint32_t v : {0u, kGhostMaxMarks + 1, 0xFFFFFFFFu, static_cast<uint32_t>(t.marks.size() + 1)})
    cases.push_back({with(counts + 8, v, 4), game, damaged, "a wrong count of marks"});
  for (uint32_t v : {0u, 16u, 255u}) cases.push_back({with(0, v, 1), game, damaged, "a wrong length of its game's name"});
  cases.push_back({with(1, 'I', 1), game, damaged, "its game's name in capitals"});
  cases.push_back({with(counts - 1, 2, 1), game, damaged, "a flag not 0 or 1"});
  for (int i = 0; i < 5; ++i) cases.push_back({with(frames0, 0xC0 | static_cast<uint32_t>(pick(64)), 1), game, damaged, "a frame's place written no known way"});
  // A track that says wrong things, written whole.
  auto bad_track = [&](const char *what, auto change, std::set<GhostProblem> want = {GhostProblem::kDamaged}, std::string expect = "ibara") {
    GhostTrack x = t;
    change(x);
    cases.push_back({ghost_bytes(x), expect, want, what});
  };
  for (int i = 0; i < 10; ++i) {
    const size_t k = pick(t.marks.size());
    bad_track("a mark's game frame wrong", [&](GhostTrack &x) { x.marks[k].at += 1 + static_cast<uint32_t>(pick(500)); });
    bad_track("a mark's score wrong", [&](GhostTrack &x) { x.marks[k].score ^= 1u << pick(20); });
    bad_track("a mark past the track", [&](GhostTrack &x) { x.marks[k].frame = static_cast<uint32_t>(x.frames.size() + pick(1000)); });
    bad_track("a mark's stage out of range", [&](GhostTrack &x) { x.marks[k].stage = static_cast<uint8_t>(i % 2 ? 0 : 7 + pick(200)); });
    bad_track("a mark of no known kind", [&](GhostTrack &x) { x.marks[k].kind = static_cast<GhostMarkKind>(3 + pick(250)); });
    bad_track("a mark's boss number wrong", [&](GhostTrack &x) { x.marks[k].boss = x.marks[k].kind == GhostMarkKind::kStage ? 1 + static_cast<uint8_t>(pick(9)) : 0; });
    bad_track("a mark twice", [&](GhostTrack &x) { x.marks.push_back(x.marks[k]); });
    bad_track("the marks out of order", [&](GhostTrack &x) { std::reverse(x.marks.begin(), x.marks.end()); });
    bad_track("a score out of order", [&](GhostTrack &x) {
      if (x.scores.size() > 2) std::swap(x.scores[1], x.scores[x.scores.size() - 1]);
      else x.scores.push_back(x.scores[0]);
    });
    bad_track("a score past the track", [&](GhostTrack &x) { x.scores.back().frame = static_cast<uint32_t>(x.frames.size() + pick(100)); });
    bad_track("a place out of range", [&](GhostTrack &x) {
      GhostFrame &f = x.frames[pick(x.frames.size())];
      (i % 2 ? f.across : f.up) = static_cast<int16_t>(i % 4 < 2 ? kGhostPlaceMax + 1 + static_cast<int>(pick(20000)) : kGhostPlaceMin - 1 - static_cast<int>(pick(20000)));
    });
    bad_track("its first frame past the replay", [&](GhostTrack &x) { x.first_frame = x.replay_frames - x.frames.size() + 1 + pick(1000); });
  }
  bad_track("its first mark a boss's", [&](GhostTrack &x) { x.marks.erase(x.marks.begin()); });
  bad_track("its first score not at frame 0", [&](GhostTrack &x) { x.scores[0].frame = 1; });
  bad_track("a beaten mark that is no end", [&](GhostTrack &x) { x.marks[0].beaten = true; });
  // Another game's, or one no version knows.
  for (const char *other : {"ibarablk", "pinkswts"})
    for (int i = 0; i < 20; ++i) bad_track("another game's", [&](GhostTrack &x) { x.game = other; }, {GhostProblem::kOtherGame});
  for (const char *name : {"nosuchgame", "ibara2", "dodonpachi", "x"}) bad_track("a game no version knows", [&](GhostTrack &x) { x.game = name; }, {GhostProblem::kOtherGame}, "");
  for (const auto &r : runs)
    if (r.get() != base_run && !r->bytes_a.empty())
      for (int i = 0; i < 20; ++i) cases.push_back({r->bytes_a, game, {GhostProblem::kOtherGame}, "another game's real track"});

  // Each refused with its own problem.
  std::map<std::string, size_t> wrong;
  std::map<GhostProblem, size_t> by;
  std::set<std::string> texts;
  for (const Case &c : cases) {
    GhostTrack out;
    const GhostProblem p = ghost_problem(c.bytes, c.expect, &out);
    ++by[p];
    if (!c.want.count(p)) ++wrong[std::string(c.what) + " (" + problem_name(p) + ")"];
    texts.insert(ghost_problem_text(p, out.game, c.expect));
  }
  // Changed at random inside a good frame: read whole (and the same once written again) or refused, never past its end.
  size_t fuzz_read = 0, fuzz_refused = 0, fuzz_bad = 0;
  for (int i = 0; i < 200; ++i) {
    std::string r = raw;
    for (size_t n = 1 + pick(4); n-- > 0;) r[pick(r.size())] = static_cast<char>(rng());
    GhostTrack out;
    const GhostProblem p = ghost_problem(framed(r, kGhostFormat), game, &out);
    if (p == GhostProblem::kNone) {
      GhostTrack again;
      ++fuzz_read;
      if (ghost_problem(ghost_bytes(out), game, &again) != GhostProblem::kNone || !again.same(out)) ++fuzz_bad;
    } else {
      ++fuzz_refused;
    }
  }
  // From the disk: a damaged file, a missing one, another game's: in words.
  const std::filesystem::path dir = data / "selftest-ghost" / "files";
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  std::string damaged_file = base;
  damaged_file[damaged_file.size() / 2] ^= 0x10;
  std::ofstream(dir / "damaged.ghost", std::ios::binary) << damaged_file;
  GhostTrack ignored;
  const std::string said_damaged = load_ghost(dir / "damaged.ghost", game, ignored);
  const std::string said_missing = load_ghost(dir / "missing.ghost", game, ignored);
  std::string said_other;
  {
    GhostTrack x = t;
    x.game = "pinkswts";
    std::ofstream(dir / "other.ghost", std::ios::binary) << ghost_bytes(x);
    said_other = load_ghost(dir / "other.ghost", game, ignored);
  }
  const bool words = said_damaged == tr(S::kGhostDamaged) && said_missing == tr(S::kReplayUnreadable) &&
                     said_other.find(game_by_id("pinkswts")->title_en) != std::string::npos &&
                     said_other.find(game_by_id("ibara")->title_en) != std::string::npos;

  // The size: what an hour of play would take at this credit's bytes a frame.
  const double per_frame = static_cast<double>(base.size()) / static_cast<double>(t.frames.size());
  const double hour = per_frame * kGhostMaxFrames;
  const bool small = hour <= 400.0 * 1024;

  // A replay that does not play back as recorded, and one with no credit: no track.
  std::string refusals;
  bool refused = false;
  {
    ibara::Roms roms;
    std::string problem;
    if (!read_roms(*base_run, roms, problem)) {
      refusals = "its set could not be read again: " + problem;
    } else {
      Replay r;
      {
        ibara::Machine m(roms, kClock);
        r.begin(game, kClock, m.eeprom());
        r.cpu_timing = ibara::Machine::CpuTiming::cache;
        r.frames = 700;
        ibara::recomp::use_recompiler(m);
        m.set_cpu_timing(r.cpu_timing);
        while (m.frame() < r.frames) m.run_frame();
        r.end_ram = m.ram_crc();
        r.end_picture = m.picture_crc();
      }
      GhostTrack x;
      const std::string none = make_ghost(roms, r, x);
      r.end_ram ^= 1;
      const std::string differs = make_ghost(std::move(roms), r, x);
      refused = none == tr(S::kGhostNoCredit) && differs == tr(S::kGhostReplayDiffers);
      refusals = "700 frames of the attract with no credit: \"" + none + "\"; the same with its end's CRC changed: \"" + differs + "\"";
    }
  }

  size_t wrong_count = 0;
  std::string wrong_text;
  for (const auto &[what, n] : wrong) {
    wrong_count += n;
    wrong_text += (wrong_text.empty() ? "" : ", ") + what + " x" + std::to_string(n);
  }
  std::string kinds;
  for (const auto &[p, n] : by) kinds += (kinds.empty() ? "" : ", ") + std::to_string(n) + " " + problem_name(p);
  step.ok = control == GhostProblem::kNone && wrong_count == 0 && cases.size() >= 1000 && fuzz_bad == 0 && words && small &&
            refused && texts.size() >= 5;
  char size_text[300];
  std::snprintf(size_text, sizeof size_text,
                "A credit's file: %zu bytes for %zu frames, %.2f bytes a frame; an hour of play (the most a track holds, "
                "%u frames) would take %.0f KB at that rate%s. ",
                base.size(), t.frames.size(), per_frame, kGhostMaxFrames, hour / 1024, small ? "" : " (MORE than 400 KB)");
  step.note = std::string("Ibara's track ") + (control == GhostProblem::kNone ? "read" : "NOT read") + ". " +
              std::to_string(cases.size()) + " made-up files each " + (wrong_count ? "" : "refused with its own problem") +
              " (" + kinds + ")" + (wrong_count ? ", but " + std::to_string(wrong_count) + " WRONG: " + wrong_text : "") +
              "; " + std::to_string(200) + " changed at random inside a good frame: " + std::to_string(fuzz_read) +
              " read whole, " + std::to_string(fuzz_refused) + " refused" +
              (fuzz_bad ? ", " + std::to_string(fuzz_bad) + " read but NOT the same written again" : "") + ". In words: \"" +
              said_damaged + "\", \"" + said_missing + "\", \"" + said_other + "\"" + (words ? "" : " (NOT as they should be)") +
              ". " + size_text + "A replay: " + refusals + (refused ? "." : " (NOT both refused as they should be).");
  log.steps.push_back(step);
}

// ---------------------------------------------------------------------------------------------------------------
// ghost-again: two credits on one board

constexpr uint64_t kAgainWait = 600;     // board frames out of the stages after the first credit before the next coin
constexpr uint64_t kAgainPlay = 1500;    // board frames the second credit is played past its start
constexpr uint64_t kAgainMost = 30000;   // power-on to the end at the most
constexpr uint64_t kAgainLate = 600;     // the second follower is taken up this long into the first credit
constexpr uint32_t kSeedAgain = 3;

bool same_now(const GhostNow &a, const GhostNow &b) {
  return a.relation == b.relation && a.frame == b.frame && a.ship == b.ship && a.x == b.x && a.y == b.y &&
         a.on_screen == b.on_screen && a.bombing == b.bombing && a.score == b.score && a.difference == b.difference &&
         a.present_in_boss == b.present_in_boss && a.ghost_in_boss == b.ghost_in_boss && a.ahead_by == b.ahead_by;
}

bool same_splits(const std::vector<GhostSplit> &a, const std::vector<GhostSplit> &b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); ++i)
    if (!(a[i].mark == b[i].mark) || a[i].ghost_has != b[i].ghost_has || !(a[i].ghost == b[i].ghost) ||
        a[i].score_difference != b[i].score_difference || a[i].timed != b[i].timed ||
        a[i].frames_difference != b[i].frames_difference)
      return false;
  return true;
}

void again_steps(SelftestLog &log, const Options &options) {
  SelftestLog::Step first{"ghost-first-credit", false, "", ""}, next{"ghost-next-credit", false, "", ""};
  auto done = [&](const std::string &why) {
    first.note = next.note = why;
    log.steps.push_back(first);
    log.steps.push_back(next);
  };
  if (!options.game) {
    first.ok = next.ok = true;
    return done("skipped: no ROM set given");
  }
  const Eyes &e = kEyes[0];
  GameRun g;
  g.eyes = &e;
  g.game = game_by_id(e.game);
  g.set = *options.game;
  ibara::Roms roms;
  std::string problem;
  if (!read_roms(g, roms, problem)) return done(problem);
  const auto t0 = std::chrono::steady_clock::now();

  // 1. Played live and recorded as the program records a replay: a credit to its game over, not continued; a while
  //    out of the stages; a coin and Start again, and the next credit a while. A track of all of it as it goes.
  Replay r;
  std::vector<Seen> seen;
  GhostTrack live;
  uint64_t c1 = 0, c1_last = 0, coin2 = 0, c2 = 0;  // board frames from 0
  {
    ibara::Machine m(roms, kClock);
    const Eeprom eeprom = m.eeprom();
    m.set_cpu_timing(ibara::Machine::CpuTiming::cache);
    ibara::recomp::use_recompiler(m);
    r.begin(e.game, kClock, eeprom);
    r.cpu_timing = ibara::Machine::CpuTiming::cache;
    r.recorded = "2026-12-18T06:12:00";
    GhostRecorder rec;
    rec.reset(e.game, true);
    const Presses p1(kSeedA, kAgainMost, false), p2(kSeedAgain, kAgainMost);
    uint64_t out = 0;
    seen.reserve(kAgainMost);
    while (m.frame() < kAgainMost) {
      const uint64_t f = m.frame() + 1;  // the frame about to run, from 1 (as credit_replay counts)
      for (size_t bit = 0; bit < std::size(kOrder); ++bit) {
        const bool held = coin2 ? f >= coin2 && p2.held(bit, f - coin2) : f >= kCoinA && p1.held(bit, f - kCoinA);
        m.set_button(kOrder[bit], held);
      }
      r.note(m);
      m.run_frame();
      rec.frame(m);
      seen.push_back(see(m, e, seen.empty() ? nullptr : &seen.back()));
      const Seen &s = seen.back();
      const uint64_t n = m.frame() - 1;
      if (!c1 && s.stage) c1 = n;
      if (c1 && !coin2) {
        out = s.stage ? 0 : out + 1;
        if (s.stage) c1_last = n;
        if (out == kAgainWait) coin2 = f + 1;
      }
      if (coin2 && !c2 && s.stage) c2 = n;
      if (c2 && n >= c2 + kAgainPlay) break;
    }
    r.end_ram = m.ram_crc();
    r.end_picture = m.picture_crc();
    live = rec.finish();
    live.replay_frames = r.frames;
    live.replay_ram = r.end_ram;
    live.replay_picture = r.end_picture;
    live.index();
  }
  if (!c2) {
    const std::string why = !c1 ? "the first credit never began"
                            : !coin2 ? "the first credit had no game over by frame " + std::to_string(kAgainMost)
                                     : "the second credit never began";
    return done("Played live: " + why + ".");
  }
  const std::filesystem::path dir = options.data / "selftest-ghost-again" / e.game / "replays";
  std::error_code ec;
  std::filesystem::remove_all(dir, ec);
  std::filesystem::create_directories(dir, ec);
  const std::filesystem::path file = dir / (std::string(e.game) + "-20261218-061200.toml");
  std::ofstream(file, std::ios::binary) << replay_text(r, false);

  // 2. The track made from the replay on a worker thread, while the replay plays again followed by two followers
  //    against the live track: one from power-on, one taken up inside the first credit.
  GhostJob job;
  const bool job_started = job.start(roms, file);
  auto ghost = std::make_shared<const GhostTrack>(live);
  const GhostTrack &t = *ghost;
  GhostFollower f1, f2;
  f1.reset(e.game, ghost);
  Faults wrong1, wrong2, waited;
  size_t together1 = 0, hidden = 0, followed2 = 0, waiting2 = 0, over_at = 0, ahead = 0, over = 0;
  bool same_board = true;
  std::vector<GhostSplit> splits_c1;
  {
    ibara::Machine m(std::move(roms), r.clock);
    m.set_cpu_timing(r.cpu_timing);
    ibara::recomp::use_recompiler(m);
    m.set_eeprom(r.eeprom);
    ReplayPlayer player(r);
    while (m.frame() < player.frames()) {
      if (m.frame() == c1 + kAgainLate) f2.reset(e.game, ghost);
      player.apply(m);
      m.run_frame();
      const uint64_t n = m.frame() - 1;
      f1.frame(m);
      if (n >= c1 + kAgainLate) f2.frame(m);
      if (n >= seen.size()) break;
      const Seen &s = seen[n];
      const std::string at = "frame " + std::to_string(n + 1);
      const GhostNow &now = f1.now();
      if (n == c1_last + kGhostOutFrames - 1 && f1.present().over()) wrong1.add(at + ": over one frame too soon");
      if (n == c1_last + kGhostOutFrames) over_at = f1.present().over() ? n : 0;
      if (n == c2 - 1) splits_c1 = f1.splits();
      if (n >= c1 && n < c1 + t.frames.size()) {
        // The first credit against its own track.
        const auto i = static_cast<uint32_t>(n - c1);
        if (now.relation != GhostNow::Relation::kTogether || now.frame != i || now.x != s.across - s.pan ||
            now.y != 319 - s.up || now.difference != 0)
          wrong1.add(at + ": in the first credit the ghost of itself is at " + std::to_string(now.frame) + ", not " +
                     std::to_string(i));
        ++together1;
      } else if (n >= c1_last + kGhostOutFrames && n < c2) {
        // Between the credits: no ghost.
        if (now.relation != GhostNow::Relation::kWaiting) wrong1.add(at + ": a ghost shown between the credits");
        ++hidden;
      } else if (n >= c2) {
        // The second credit: followed afresh from its start.
        const GhostRecorder &p = f1.present();
        const uint32_t since_start = s.counter - seen[c2].counter;
        if (p.credit() != 2 || !p.from_start() || p.first_frame() != c2 || p.game_at() != since_start || p.marks().empty() ||
            p.marks().front().kind != GhostMarkKind::kStage || p.marks().front().stage != 1 || p.marks().front().at != 0) {
          wrong1.add(at + ": the second credit is not followed from its start (credit " + std::to_string(p.credit()) +
                     ", from frame " + std::to_string(p.first_frame() + 1) + ", " + std::to_string(p.game_at()) +
                     " game frames, " + std::to_string(p.marks().size()) + " marks)");
        } else {
          const GhostMark &mine = p.marks().back();
          int gm = -1;
          for (size_t k = 0; k < t.marks.size(); ++k)
            if (t.marks[k].same_place(mine)) gm = static_cast<int>(k);
          const uint32_t since = s.counter - seen[c2 + mine.frame].counter;
          if (gm < 0 || (now.relation == GhostNow::Relation::kOver && t.at.back() - t.marks[static_cast<size_t>(gm)].at < since)) {
            if (now.relation != GhostNow::Relation::kOver) wrong1.add(at + ": the ghost is shown past its run");
            ++over;
          } else {
            const GhostMark &gmk = t.marks[static_cast<size_t>(gm)];
            const GhostFrame &gf = now.frame < t.frames.size() ? t.frames[now.frame] : GhostFrame{};
            if (now.relation == GhostNow::Relation::kOver || now.relation == GhostNow::Relation::kWaiting ||
                now.frame >= t.frames.size() || now.frame < gmk.frame || t.at[now.frame] - gmk.at != since ||
                now.x != gf.across - s.pan || now.y != 319 - gf.up || !(now.ship == gf) ||
                now.difference != static_cast<int64_t>(s.score) - static_cast<int64_t>(t.score_at(now.frame)))
              wrong1.add(at + ": in the second credit the ghost is at track frame " + std::to_string(now.frame) + " (" +
                         std::to_string(now.frame < t.at.size() ? t.at[now.frame] - gmk.at : 0) + " game frames from " +
                         mark_name(gmk) + "), the present " + std::to_string(since) + " from its own");
            ahead += now.relation == GhostNow::Relation::kAhead;
          }
        }
        // Taken up inside the first credit: from the second's start the same as the one from power-on.
        if (!same_now(f2.now(), now) || !same_splits(f2.splits(), f1.splits()) || f2.present().credit() != 1 ||
            !f2.present().from_start())
          wrong2.add(at + ": NOT as the ghost followed from power-on");
        ++followed2;
      }
      if (n >= c1 + kAgainLate && n < c2) {
        // Taken up inside a stage: nothing until a stage's start.
        if (!f2.present().started() && f2.now().relation != GhostNow::Relation::kWaiting)
          waited.add(at + ": a ghost shown before any stage's start");
        if (f2.present().started() && f2.present().from_start()) waited.add(at + ": its credit said seen from the start");
        waiting2 += f2.now().relation == GhostNow::Relation::kWaiting;
      }
    }
    same_board = m.ram_crc() == r.end_ram && m.picture_crc() == r.end_picture;
  }
  job.wait();
  const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();

  // ghost-first-credit: the replay's track is its first credit's, whole, and reads back.
  {
    GhostTrack back;
    const std::string loaded = load_ghost(ghost_file(file), e.game, back);
    const bool made = job_started && job.problem().empty() && job.track().same(t) && loaded.empty() && back.same(t);
    const std::vector<std::string> marks = check_marks(t, seen);
    const bool span = t.first_frame == c1 && t.first_frame + t.frames.size() == c1_last + 1 && !t.cut;
    bool own_marks = !t.marks.empty();
    for (const GhostMark &k : t.marks) own_marks = own_marks && k.frame < t.frames.size();
    first.ok = made && marks.empty() && span && own_marks && same_board;
    std::string n = "A replay of two credits on one board, played live (" + std::to_string(r.frames) +
                    " frames): the first from frame " + std::to_string(c1 + 1) + " to its game over, not continued, its " +
                    "last frame in the stages " + std::to_string(c1_last + 1) + "; the second from frame " +
                    std::to_string(c2 + 1) + ". Its track: the first credit alone, " + std::to_string(t.frames.size()) +
                    " frames from frame " + std::to_string(t.first_frame + 1) + ", marks " + marks_text(t.marks) +
                    ", each where the memory has it. Made again from the replay's file on a worker thread: " +
                    (job.problem().empty() ? "the same track" : "\"" + job.problem() + "\"") + "; its file read back " +
                    (loaded.empty() ? "the same" : "as \"" + loaded + "\"") + ".";
    if (!made) n += " The track made from the replay, or its file, is NOT the live one.";
    for (const std::string &x : marks) n += " WRONG: " + x + ".";
    if (!span) n += " The track does NOT cover exactly the first credit.";
    if (!same_board) n += " The replay did NOT play back as recorded.";
    first.note = n;
  }

  // ghost-next-credit: the followers through both credits.
  {
    bool splits_ok = !splits_c1.empty() && !f1.splits().empty();
    for (const GhostSplit &s : splits_c1) splits_ok = splits_ok && s.timed && s.ghost_has && s.frames_difference == 0 && s.score_difference == 0;
    const GhostSplit s0 = f1.splits().empty() ? GhostSplit{} : f1.splits().front();
    const bool fresh = splits_ok && s0.mark.kind == GhostMarkKind::kStage && s0.mark.stage == 1 && s0.ghost_has && s0.timed &&
                       s0.frames_difference == 0 &&
                       s0.score_difference == static_cast<int64_t>(seen[c2].score) - static_cast<int64_t>(t.marks.front().score);
    std::vector<GhostMark> c2_marks = f1.present().marks();
    GhostTrack c2_track;  // the follower's own marks of the second credit, as a track's for check_marks
    c2_track.first_frame = c2;
    c2_track.frames.resize(seen.size() - c2);
    c2_track.marks = c2_marks;
    const std::vector<std::string> c2_wrong = check_marks(c2_track, seen);
    next.ok = !wrong1.count && !wrong2.count && !waited.count && fresh && c2_wrong.empty() && together1 == t.frames.size() &&
              hidden > 0 && over_at != 0 && followed2 == kAgainPlay + 1 && waiting2 > 0;
    char head[600];
    std::snprintf(head, sizeof head,
                  "Followed from power-on: in the first credit the ghost of itself in all %zu frames; over %llu frames "
                  "after its last in the stages, and no ghost in the %zu frames until the next; the second credit "
                  "followed afresh from its start (credit 2, its game frames from 0, its stage 1 mark matched to the "
                  "ghost's at 0 frames and %s points) for %zu frames, the ghost by the game's frames from the mark both "
                  "passed last (ahead in %zu, over in %zu). Taken up %llu frames into the first credit: no ghost in %zu "
                  "frames until the next credit, then the same as the other in all %zu. %.0f s.",
                  together1, static_cast<unsigned long long>(kGhostOutFrames), hidden,
                  signed_text(s0.score_difference).c_str(), followed2, ahead, over,
                  static_cast<unsigned long long>(kAgainLate), waiting2, followed2, seconds);
    std::string n = head;
    n += " The second credit's marks: " + marks_text(c2_marks) + ".";
    if (!fresh) n += " Its splits are WRONG (the first credit's at 0, then the second's from its own start).";
    for (const std::string &x : c2_wrong) n += " WRONG: " + x + ".";
    if (!over_at) n += " The first credit was NOT over " + std::to_string(kGhostOutFrames) + " frames out of the stages.";
    if (wrong1.count) n += " " + wrong1.said("From power-on");
    if (wrong2.count) n += " " + wrong2.said("Taken up later");
    if (waited.count) n += " " + waited.said("Taken up later, in the first credit");
    next.note = n;
  }
  log.steps.push_back(first);
  log.steps.push_back(next);
}

}  // namespace

void ghost_again_selftests(SelftestLog &log, const Options &options) {
  fix_system_language("en");
  if (std::string e = load_languages({program_dir() / "lang"}); !e.empty())
    std::fprintf(stderr, "RoseGarden: the ghost's self-test: %s\n", e.c_str());
  set_language("en");
  again_steps(log, options);
}

void ghost_selftests(SelftestLog &log, const Options &options) {
  // The program's words, as a start reads them (no start runs in this group), in English: the steps compare them.
  fix_system_language("en");
  if (std::string e = load_languages({program_dir() / "lang"}); !e.empty())
    std::fprintf(stderr, "RoseGarden: the ghost's self-test: %s\n", e.c_str());
  set_language("en");
  const char *roms = SDL_getenv("ROSEGARDEN_SELFTEST_ROMS");
  std::vector<std::unique_ptr<GameRun>> runs;
  for (const Eyes &e : kEyes) {
    auto g = std::make_unique<GameRun>();
    g->eyes = &e;
    g->game = game_by_id(e.game);
    g->dir = options.data / "selftest-ghost" / e.game / "replays";
    std::error_code ec;
    if (std::string(e.game) == "ibara") {
      if (options.game) g->set = *options.game;
      else g->skipped = "skipped: no ROM set given";
    } else {
      const std::filesystem::path zip =
          roms && *roms ? path_from_utf8(roms) / (std::string(g->game->mame_set) + ".zip") : std::filesystem::path();
      if (zip.empty() || !std::filesystem::is_regular_file(zip, ec))
        g->skipped = zip.empty() ? "skipped: ROSEGARDEN_SELFTEST_ROMS is not set, so no set of this game is known"
                                 : "skipped: there is no " + path_to_utf8(zip.filename()) + " in " + roms;
      else
        g->set = zip;
    }
    runs.push_back(std::move(g));
  }
  {
    std::vector<std::future<void>> all;
    for (auto &g : runs)
      if (g->skipped.empty()) all.push_back(std::async(std::launch::async, run_game, std::ref(*g)));
    for (auto &f : all) f.get();
  }
  for (auto &g : runs) {
    const std::string name = g->eyes->short_name;
    SelftestLog::Step own{"ghost-own-" + name, false, "", ""}, other{"ghost-other-" + name, false, "", ""};
    if (!g->skipped.empty()) {
      own.ok = other.ok = true;
      own.note = other.note = g->skipped;
    } else if (!g->problem.empty()) {
      own.note = other.note = g->problem;
    } else {
      own.ok = g->own_ok;
      own.note = g->own_note;
      other.ok = g->other_ok;
      other.note = g->other_note;
      // B's screen at each picture's frame, the ghost marked in cyan and B's own ship in magenta, at twice the size.
      if (!g->panels.empty()) {
        constexpr int kGap = 8, kScale = 2;
        const int w = static_cast<int>(g->panels.size()) * (240 + kGap) + kGap, h = 320 + 2 * kGap;
        std::vector<uint32_t> sheet(static_cast<size_t>(w) * h, 0x101018);
        auto put = [&](int x, int y, uint32_t c) {
          if (x >= 0 && y >= 0 && x < w && y < h) sheet[static_cast<size_t>(y) * w + x] = c;
        };
        for (size_t i = 0; i < g->panels.size(); ++i) {
          const Panel &p = g->panels[i];
          const int x0 = kGap + static_cast<int>(i) * (240 + kGap), y0 = kGap;
          for (int y = 0; y < 320; ++y)
            for (int x = 0; x < 240; ++x) put(x0 + x, y0 + y, p.upright[static_cast<size_t>(y) * 240 + x]);
          auto cross = [&](int cx, int cy, uint32_t c) {
            for (int d = -9; d <= 9; ++d)
              if (std::abs(d) > 2) {
                put(x0 + cx + d, y0 + cy, c);
                put(x0 + cx, y0 + cy + d, c);
                put(x0 + cx + d, y0 + cy + 1, c);
                put(x0 + cx + 1, y0 + cy + d, c);
              }
          };
          cross(p.sx, p.sy, 0xFF30D0);
          if (p.ghost) cross(p.gx, p.gy, 0x30F0FF);
        }
        std::vector<uint32_t> big(static_cast<size_t>(w) * kScale * h * kScale);
        for (int y = 0; y < h * kScale; ++y)
          for (int x = 0; x < w * kScale; ++x)
            big[static_cast<size_t>(y) * w * kScale + x] = sheet[static_cast<size_t>(y / kScale) * w + x / kScale];
        const std::string file = "ghost-" + name + ".png";
        if (ibara::write_png(log.out / file, big, w * kScale, h * kScale)) other.shot = file;
      }
    }
    log.steps.push_back(own);
    log.steps.push_back(other);
  }
  files_step(log, runs, options.data);
}

namespace {
[[maybe_unused]] const bool kGhostGroup = selftest_group("ghost", 366, [](SelftestRun &r) {
  ghost_selftests(r.log, r.options);
});
[[maybe_unused]] const bool kGhostAgainGroup = selftest_group("ghost-again", 367, [](SelftestRun &r) {
  ghost_again_selftests(r.log, r.options);
});
}  // namespace

}  // namespace rg
