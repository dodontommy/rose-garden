// whole-game-bot --rom-dir DIR --game SET --out LIST [--trace FILE] [--max-frames N] [--aim FIRST LAST]
// Plays one credit of a game on the machine, from power-on to its ending, by moving, shooting and bombing, and writes
// what it did as a whole game's list (runner/whole_game/README.md): the buttons held in each frame, as runs, and the
// work RAM writes that keep the ship in play, by frame. The list is all a later run needs: ibara-headless (--inputs,
// --pokes) and MAME (runner/whole_game/whole_game.py) both play it from power-on, and neither runs this bot.
//
// The bot reads the game's memory after each frame and decides the buttons for the next, as a player looks at the
// screen; it never writes the game's memory but by the list's pokes. The cheat: player 1's ships in stock are set back
// to what the credit started with, once a second while the credit runs (kPokeEvery says why that one).
// --trace writes the run's own trace (docs/spec/trace-format.md), so the list can be checked to replay it exactly.
// --aim FIRST LAST prints, for those frames, the ship's place and the enemy aimed at, and --aim-offset N moves the aim
// N across (calibration aids: findings.md, "Whole games").
// IBARA_CLOCK sets the clock chip as for ibara-headless; whole_game.py gives it the reference clock.
// Exit 0 when the list is written (whether or not the ending was reached: the log says), 2 for a bad command line or
// ROM set, 1 when a file cannot be written.
#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "game.h"
#include "machine.h"
#include "machine_engine.h"
#include "power_on_clock.h"
#include "roms.h"
#include "trace.h"

namespace {

using ibara::Button;
using ibara::Machine;

// Where a game keeps what the bot reads (docs/notes/findings.md: "Rank, medals, items and bombs", "Bosses", "Gadgets for
// Black Label and Pink Sweets", "Achievements"; the ship's place, "Whole games"). Work RAM, big-endian.
struct Enemies {
  uint32_t base, count, size;
  uint32_t up, across, health, score, generation;
  uint32_t open, shut;  // any of `open` and none of `shut`: a shot can hit it
};

struct BotGame {
  std::string_view id;
  uint32_t player;          // player 1's block
  uint8_t on;               // its state byte in play (0xE0 hit, 0xA0 coming back)
  uint32_t lives;           // ships in stock, a byte at this offset of the block
  uint32_t up, across;      // the ship's place, 16.16 longs at these offsets: up from the playfield's foot, across
  uint32_t bombs;           // whole bombs, a byte at this offset; 0: the game has none for the bot to use
  Enemies enemies;
  int stages;               // the stages of a credit
};

// The cheat, for all three games: the ships in stock set back once a second to what the credit started with. Of what
// keeps a credit alive this changes the least: the game's own code runs every hit, explosion, return and rank change as
// it would; only the count it keeps of the ships left goes back up, and a write of the value it already holds (most of
// them) changes nothing. Being a fixed list, it keeps the credit alive whatever the CPU timing does to the play
// (`timing = "cache"`, MAME's recompiler): a credit ends only when a ship is lost with none in stock, and a lost ship
// takes 240 frames or more to come back.
constexpr int kPokeEvery = 60;

constexpr BotGame kGames[] = {
    {"ibara", 0x0C283794, 0xDC, 0x253, 0x10, 0x14, 0x256,
     {0x0C26CD40, 192, 0xB4, 0x24, 0x28, 0x3C, 0x40, 0x82, 0x03000000, 0}, 6},
    {"ibarablk", 0x0C29D1D8, 0xDC, 0x25A, 0x10, 0x14, 0x25D,
     {0x0C286578, 192, 0xB4, 0x24, 0x28, 0x3C, 0x40, 0x82, 0x03000000, 0}, 6},
    {"pinkswts", 0x0C49C5DC, 0xCE, 0x27B, 0x18, 0x1C, 0,
     {0x0C416968, 192, 0xCC, 0x2C, 0x30, 0x44, 0x48, 0x96, 0x00A00000, 0x20000000}, 7},
};

// The letters a list writes the buttons with.
constexpr std::pair<Button, char> kLetters[] = {
    {Button::coin1, 'c'}, {Button::start1, 's'}, {Button::p1_up, 'u'}, {Button::p1_down, 'd'},
    {Button::p1_left, 'l'}, {Button::p1_right, 'r'}, {Button::p1_b1, '1'}, {Button::p1_b2, '2'},
    {Button::p1_b3, '3'}, {Button::p1_b4, '4'},
};

uint32_t bit(Button b) { return 1u << static_cast<unsigned>(b); }

class Ram {
 public:
  explicit Ram(const Machine &m) : ram_(m.work_ram()) {}
  uint8_t u8(uint32_t a) const { return ram_[a - Machine::kWorkRamBase]; }
  uint16_t u16(uint32_t a) const { return static_cast<uint16_t>(u8(a) << 8 | u8(a + 1)); }
  uint32_t u32(uint32_t a) const { return static_cast<uint32_t>(u16(a)) << 16 | u16(a + 2); }
  int32_t s32(uint32_t a) const { return static_cast<int32_t>(u32(a)); }

 private:
  const std::vector<uint8_t> &ram_;
};

// The stage being played, 1 to `stages`; `stages` + 1 for Black Label's ending picture; 0 outside a credit.
// Ibara and Black Label: the stage counter, 2 to 7 for the six stages (findings.md, "Achievements and leaderboards"),
// Black Label's 8 as its ending's picture begins. Pink Sweets: its scene byte is 1 in a stage, its stage byte 0 to 6
// (0xFF for a frame as a stage is set up: the stage before is kept).
int stage_of(const BotGame &g, const Ram &r, int before) {
  if (g.id == "pinkswts") {
    if (r.u8(0x0C4535F7) != 1) return 0;
    const uint8_t s = r.u8(0x0C5C00CA);
    return s == 0xFF ? (before ? before : 1) : (s < 7 ? s + 1 : before);
  }
  const uint8_t c = r.u8(g.id == "ibara" ? 0x0C392B08 : 0x0C3C4170);
  if (c >= 2 && c <= 7) return c - 1;
  if (g.id == "ibarablk" && c == 8) return g.stages + 1;
  return 0;
}

struct Slot {
  uint32_t flags, score;
  uint16_t health, generation;
  int up, across;
};

Slot slot_at(const BotGame &g, const Ram &r, uint32_t i) {
  const Enemies &e = g.enemies;
  const uint32_t a = e.base + i * e.size;
  return {r.u32(a), r.u32(a + e.score), r.u16(a + e.health), r.u16(a + e.generation), r.s32(a + e.up) >> 16,
          r.s32(a + e.across) >> 16};
}

bool hittable(const BotGame &g, const Slot &s) {
  return (s.flags & 0x80000000u) && (s.flags & g.enemies.open) && !(s.flags & g.enemies.shut) && s.health > 0 &&
         s.up >= 0 && s.up < 320;
}

struct Options {
  std::filesystem::path rom_dir, out, trace;
  const BotGame *game = nullptr;
  uint64_t max_frames = 250000;
  uint64_t aim_first = 0, aim_last = 0;
  int aim_offset = 0;  // the ship's across less the enemy's that it hits: the same scale (findings.md, "Whole games")
};

int fail(int code, const std::string &m) {
  std::fprintf(stderr, "whole-game-bot: %s\n", m.c_str());
  return code;
}

std::optional<uint64_t> number(std::string_view s) {
  uint64_t v = 0;
  auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
  if (ec != std::errc() || end != s.data() + s.size()) return std::nullopt;
  return v;
}

std::string parse(int argc, char **argv, Options &o) {
  for (int i = 1; i < argc; ++i) {
    const std::string_view n = argv[i];
    if (n == "--aim" && i + 2 < argc) {
      const auto a = number(argv[i + 1]), b = number(argv[i + 2]);
      if (!a || !b) return "--aim takes two frame numbers";
      o.aim_first = *a;
      o.aim_last = *b;
      i += 2;
      continue;
    }
    if (i + 1 >= argc) return "option " + std::string(n) + " needs a value";
    const std::string_view v = argv[++i];
    if (n == "--rom-dir") {
      o.rom_dir = std::filesystem::path(std::string(v));
    } else if (n == "--out") {
      o.out = std::filesystem::path(std::string(v));
    } else if (n == "--trace") {
      o.trace = std::filesystem::path(std::string(v));
    } else if (n == "--max-frames") {
      const auto f = number(v);
      if (!f || *f < 3000) return "--max-frames takes a number of frames, 3000 or more";
      o.max_frames = *f;
    } else if (n == "--aim-offset") {
      o.aim_offset = std::atoi(std::string(v).c_str());
    } else if (n == "--game") {
      for (const BotGame &g : kGames)
        if (g.id == v) o.game = &g;
      if (!o.game) return "--game takes ibara, ibarablk or pinkswts";
    } else {
      return "unknown option " + std::string(n);
    }
  }
  if (o.rom_dir.empty() || o.out.empty() || !o.game)
    return "usage: whole-game-bot --rom-dir DIR --game SET --out LIST [--trace FILE] [--max-frames N] [--aim F L]";
  return {};
}

// The buttons of each frame, written as runs.
class Runs {
 public:
  void add(uint32_t mask) {
    if (!runs_.empty() && runs_.back().second == mask)
      ++runs_.back().first;
    else
      runs_.emplace_back(1, mask);
  }
  const std::vector<std::pair<uint64_t, uint32_t>> &runs() const { return runs_; }

 private:
  std::vector<std::pair<uint64_t, uint32_t>> runs_;
};

std::string letters(uint32_t mask) {
  std::string s;
  for (const auto &[b, c] : kLetters)
    if (mask & bit(b)) s += c;
  return s.empty() ? "-" : s;
}

int run(int argc, char **argv) {
  Options opt;
  if (std::string e = parse(argc, argv, opt); !e.empty()) return fail(2, e);
  const BotGame &g = *opt.game;
  ibara::RtcTime clock;
  if (std::string e = ibara::power_on_time(clock); !e.empty()) return fail(2, e);
  const ibara::Game *game = ibara::find_game(g.id);
  ibara::Roms roms;
  try {
    roms = ibara::Roms::load(opt.rom_dir, *game);
  } catch (const ibara::RomError &e) {
    return fail(2, e.what());
  }
  Machine machine(std::move(roms), clock);
  ibara::recomp::use_recompiler(machine);  // the same frames as the interpreter's, sooner (findings.md)
  std::optional<ibara::TraceWriter> trace;
  if (!opt.trace.empty()) {
    trace.emplace(opt.trace);
    if (!trace->ok()) return fail(1, "cannot write " + opt.trace.string());
  }

  // The credit's start, as the scenarios press it (coin-start.toml): coin, start, the ship (or Pink Sweets' how to
  // play) taken with the shot twice; from frame 1900 the bot plays.
  const std::map<uint64_t, uint32_t> opening = {
      {1500, bit(Button::coin1)}, {1506, 0}, {1560, bit(Button::start1)}, {1566, 0},
      {1700, bit(Button::p1_b1)}, {1706, 0}, {1800, bit(Button::p1_b1)}, {1806, 0}};
  constexpr uint64_t kPlayFrom = 1900;
  constexpr uint64_t kTail = 3000;    // frames played on after the credit ends: the ending's last screens and the title
  constexpr uint64_t kStuck = 60000;  // frames in one stage before the bot gives up (Pink Sweets' sixth takes 40,000+)

  Runs runs;
  uint32_t held = 0;
  int stage = 0, max_stage = 0;
  uint64_t stage_since = 0, first_on = 0, credit_end = 0, last_bomb = 0;
  int lives_start = -1;
  int x_dir = 0, y_dir = 0;
  uint64_t bomb_until = 0;
  uint64_t losses = 0, bombs_used = 0;
  uint8_t last_state = 0;
  std::vector<Slot> last_slots(g.enemies.count);
  std::vector<std::string> log;
  auto note = [&](uint64_t f, const std::string &s) {
    char head[32];
    std::snprintf(head, sizeof head, "%7llu  ", static_cast<unsigned long long>(f));
    log.push_back(head + s);
    std::printf("%s%s\n", head, s.c_str());
    std::fflush(stdout);
  };

  uint64_t frame = 0;
  for (; frame < opt.max_frames; ) {
    const uint64_t next = frame + 1;
    // Decide the buttons for frame `next` from the memory at the end of frame `frame`.
    const Ram r(machine);
    uint32_t want = held;
    if (next < kPlayFrom) {
      if (auto it = opening.find(next); it != opening.end()) want = it->second;
    } else if (credit_end) {
      want = 0;
    } else {
      const uint32_t p = g.player;
      const uint8_t state = r.u8(p);
      const bool in_play = state == g.on;
      want = bit(Button::p1_b1);  // the shot, held
      if (in_play) {
        const int sx = r.s32(p + g.across) >> 16, sy = r.s32(p + g.up) >> 16;
        // The aim: the enemy worth most that a shot can hit (a boss's core first), the nearest of those.
        int best = -1;
        for (uint32_t i = 0; i < g.enemies.count; ++i) {
          const Slot s = slot_at(g, r, i);
          if (!hittable(g, s)) continue;
          if (best < 0) {
            best = static_cast<int>(i);
            continue;
          }
          const Slot b = slot_at(g, r, static_cast<uint32_t>(best));
          if (s.score > b.score || (s.score == b.score && s.up < b.up)) best = static_cast<int>(i);
        }
        int tx = 480, ty = 48;
        bool boss = false;
        if (best >= 0) {
          const Slot t = slot_at(g, r, static_cast<uint32_t>(best));
          tx = t.across + opt.aim_offset;
          boss = t.score >= 50000;
          if (next >= opt.aim_first && next <= opt.aim_last)
            std::printf("aim %llu ship %d,%d slot %d at %d,%d health %u score %u flags %08x\n",
                        static_cast<unsigned long long>(next), sx, sy, best, t.across, t.up, t.health, t.score,
                        t.flags);
        }
        // Every 4 frames: move across toward the aim (start beyond 8 pixels, stop within 2), and up or down to the
        // foot of the playfield, weaving a little.
        if (next % 4 == 0) {
          const int dx = tx - sx;
          if (x_dir == 0 && (dx > 8 || dx < -8)) x_dir = dx > 0 ? 1 : -1;
          if (x_dir != 0 && (dx * x_dir <= 2)) x_dir = 0;
          const int wy = ty + static_cast<int>((next / 256) % 4) * 12;
          const int dy = wy - sy;
          if (y_dir == 0 && (dy > 10 || dy < -10)) y_dir = dy > 0 ? 1 : -1;
          if (y_dir != 0 && dy * y_dir <= 2) y_dir = 0;
        }
        if (x_dir > 0) want |= bit(Button::p1_right);
        if (x_dir < 0) want |= bit(Button::p1_left);
        if (y_dir > 0) want |= bit(Button::p1_up);
        if (y_dir < 0) want |= bit(Button::p1_down);
        // A bomb at a boss, when there is a whole one, at most every 900 frames.
        if (g.bombs && boss && r.u8(p + g.bombs) > 0 && next >= last_bomb + 900) {
          last_bomb = next;
          bomb_until = next + 4;
          ++bombs_used;
        }
      } else {
        x_dir = y_dir = 0;
      }
      if (next < bomb_until) want |= bit(Button::p1_b2);
    }
    for (const auto &[b, c] : kLetters) {
      (void)c;
      if ((want ^ held) & bit(b)) machine.set_button(b, (want & bit(b)) != 0);
    }
    held = want;
    // The cheat's writes before this frame (the list's `P` line says the same).
    if (first_on && !credit_end && next >= first_on + kPokeEvery && (next - first_on) % kPokeEvery == 0)
      machine.poke_work_ram(g.player + g.lives, static_cast<uint8_t>(lives_start));
    machine.run_frame();
    frame = machine.frame();
    runs.add(held);
    if (trace) trace->frame(frame, machine.ram_crc(), machine.picture_crc());

    // What happened in it, for the log.
    const Ram q(machine);
    const uint8_t state = q.u8(g.player);
    if (!first_on && frame >= kPlayFrom && state == g.on) {
      first_on = frame;
      lives_start = q.u8(g.player + g.lives);
      note(frame, "in play, " + std::to_string(lives_start) + " ships in stock");
    }
    if (first_on && state == 0xE0 && last_state != 0xE0 && !credit_end) ++losses;
    last_state = state;
    const int s = stage_of(g, q, stage);
    if (s != stage) {
      if (s > 0) {
        note(frame, s > g.stages ? std::string("the ending's picture") : "stage " + std::to_string(s));
        max_stage = std::max(max_stage, s);
      } else if (stage > 0 && first_on) {
        credit_end = frame;
        note(frame, "the credit is over (stage " + std::to_string(stage) + ")");
      }
      stage = s;
      stage_since = frame;
    }
    if (first_on && !credit_end) {
      for (uint32_t i = 0; i < g.enemies.count; ++i) {
        const Slot now = slot_at(g, q, i);
        const Slot &was = last_slots[i];
        if (was.score >= 50000 && was.score <= 1000000 && was.health <= 4000 && (was.flags & 0x80000000u) && !(was.flags & 0x4000) && was.health > 0) {
          char t[160];
          if ((now.flags & 0x80000000u) && now.generation == was.generation && now.health == 0) {
            std::snprintf(t, sizeof t, "core worth %u beaten (slot %u, stage %d)", was.score, i, stage);
            note(frame, t);
          } else if (!(now.flags & 0x80000000u) || now.generation != was.generation) {
            std::snprintf(t, sizeof t, "core worth %u gone with %u health left (slot %u, stage %d)", was.score,
                          was.health, i, stage);
            note(frame, t);
          }
        }
        last_slots[i] = now;
      }
    }
    if (frame % 10000 == 0) {
      char t[160];
      std::snprintf(t, sizeof t, "stage %d, %llu ships lost, %llu bombs, score %u", stage,
                    static_cast<unsigned long long>(losses), static_cast<unsigned long long>(bombs_used),
                    q.u32(g.player + (g.id == "ibara" ? 0x270 : g.id == "ibarablk" ? 0x290 : 0x298)));
      note(frame, t);
    }
    if (credit_end && frame >= credit_end + kTail) break;
    if (!credit_end && stage > 0 && frame > stage_since + kStuck) {
      note(frame, "stuck: " + std::to_string(kStuck) + " frames in stage " + std::to_string(stage) + "; the bot gives up");
      break;
    }
  }
  if (trace && !trace->finish()) return fail(1, "writing " + opt.trace.string() + " failed");

  std::ofstream out(opt.out, std::ios::binary | std::ios::trunc);
  out << "# A whole game of " << g.id << ", played by whole-game-bot (runner/whole_game/README.md).\n";
  for (const std::string &l : log) out << "# " << l << '\n';
  out << "game " << g.id << "\nframes " << frame << '\n';
  if (first_on) {
    char line[96];
    const uint64_t last = credit_end ? credit_end : frame;
    std::snprintf(line, sizeof line, "P %llu %d %llu %08X:%02X\n",
                  static_cast<unsigned long long>(first_on + kPokeEvery), kPokeEvery,
                  static_cast<unsigned long long>(last), g.player + g.lives, lives_start);
    out << line;
  }
  for (const auto &[n, mask] : runs.runs()) out << "I " << n << ' ' << letters(mask) << '\n';
  if (!out) return fail(1, "cannot write " + opt.out.string());
  std::printf("%llu frames, %zu runs, stage %d reached, %s\n", static_cast<unsigned long long>(frame),
              runs.runs().size(), max_stage, credit_end ? "the credit ended" : "the credit did not end");
  return 0;
}

}  // namespace

int main(int argc, char **argv) {
  try {
    return run(argc, argv);
  } catch (const std::exception &e) {
    return fail(1, e.what());
  }
}
