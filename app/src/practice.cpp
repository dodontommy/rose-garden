#include "practice.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <thread>

#include "boss_watch.h"
#include "crc32.h"
#include "file_replace.h"
#include "gadgets.h"
#include "utf8.h"

namespace rg {
namespace {

using Clock = std::chrono::steady_clock;
using B = ibara::Button;

// Each game's scene list, stage counter and values (docs/notes/findings.md, "Practice": how each was found and
// verified). Player blocks as the gadgets have them (gadgets.cpp, kMemory).
constexpr PracticeGame kGames[] = {
    {.game = "ibara",
     .stages = 6,
     .counter = 0x0C392B08,
     .script = 0x0C2859A0,
     .places = 0x0C392D10,
     .depth = 0x0C28530C,
     .scene = 0x0C22486E,
     .read_in_place = false,
     .counter_first = 2,
     // No choice for one player: player 1 flies Bond, player 2 Dyke.
     .ships = 1,
     .ship = 0,
     .ship_step = 0,
     .ship_press_at = 0,
     .ship_press_every = 0,
     .customs = 0,
     .custom_press_at = 0,
     .custom_press_every = 0,
     // The spawn 0x0C06CC20 (a free slot of the first 256 by 0x0C06AD30), 0x0C06B730 and 0x0C06ACA0.
     .item_form = ItemForm::kIbara,
     .item_pool = 0x0C38C064,
     .item_size = 0x54,
     .item_slots = 0x100,
     .item_first = 0,
     .item_end = 0,
     .item_kinds = 0x0C177790,
     .ship_place = 0x10,
     // The pickup 0x0C06BB60 makes an option in the first of four slots free (0x0C27DC84, the fourth only ever
     // replaced: three at the most), its type * 2 at +0x265 on, and counts it at +0x26A (0x0C06C25E).
     .options = 0x0C283794 + 0x26A,
     .most_options = 3,
     .option_types = 7,
     .option_type_at = 0x265,
     .option_order = 0,
     .option_held = 0,
     .power_items = false,
     .player = 0x0C283794,
     .lives = 0x253,
     .bombs = 0x256,
     .pieces = 0x257,
     .power = 0x254,
     .power_count = 0x255,
     .shield = 0,
     .medal = 0x0C392D78,
     .rank = 0x0C27DFF8,
     .rank_ceiling = 0x0C21F5E4,
     .most_lives = 5,
     .most_bombs = 4,
     .most_pieces = 38,
     .most_power = 4,
     .most_medal = 18,
     .most_shield = 0,
     .guard = 0x269,
     .state_on = 0xDC,
     .redraw = 0,
     .redraw_bit = 0},
    {.game = "ibarablk",
     .stages = 6,
     .counter = 0x0C3C4170,
     .script = 0x0C2ABAA4,
     .places = 0x0C3C4378,
     .depth = 0x0C2A6D90,
     .scene = 0x0C23E0A6,
     .read_in_place = false,
     .counter_first = 2,
     // The weapon select: two types, the second one step of the stick to the right (+0x07: 0 or 4).
     .ships = 2,
     .ship = 0x07,
     .ship_step = 4,
     .ship_press_at = 100,
     .ship_press_every = 12,
     // Then the custom type, A to D (+0x07: the weapon * 4 + the type), the stick down once a type.
     .customs = 4,
     .custom_press_at = 220,
     .custom_press_every = 12,
     // The spawn 0x0C07CD80 (a free slot of the first 256 by 0x0C07C010), 0x0C07CC00 and 0x0C07BF80.
     .item_form = ItemForm::kBlack,
     .item_pool = 0x0C3BC7CC,
     .item_size = 0x60,
     .item_slots = 0x100,
     .item_first = 0,
     .item_end = 0,
     .item_kinds = 0x0C189B20,
     .ship_place = 0x10,
     // The options taken are counted in the long at 0x0C297498 (its low byte here), seven at the most; an option drop
     // (code 1, 0x0C07CCC0) gives the first type of the seven at 0x0C186870 whose long at 0x0C22E028 + 4 * type is 0.
     .options = 0x0C297498 + 3,
     .most_options = 7,
     .option_types = 0,
     .option_type_at = 0,
     .option_order = 0x0C186870,
     .option_held = 0x0C22E028,
     .power_items = false,
     .player = 0x0C29D1D8,
     .lives = 0x25A,
     .bombs = 0x25D,
     .pieces = 0x25E,
     .power = 0x25B,
     .power_count = 0x25C,
     .shield = 0,
     .medal = 0x0C3C53E0,
     .rank = 0x0C297A3C,
     .rank_ceiling = 0x0C237C0C,
     .most_lives = 5,
     .most_bombs = 4,
     .most_pieces = 39,
     .most_power = 6,
     .most_medal = 18,
     .most_shield = 0,
     .guard = 0x288,
     .state_on = 0xDC,
     .redraw = 0,
     .redraw_bit = 0},
    {.game = "pinkswts",
     .stages = 7,
     .counter = 0x0C5C00CA,
     .script = 0x0C4ABEDC,
     .places = 0x0C5C00F0,
     .depth = 0x0C4A3AB4,
     .scene = 0x0C3B64A6,
     .read_in_place = true,
     .counter_first = 0,
     // The character select: four, each a step of the stick to the right (+0x0B: 0, 4, 8, 12).
     .ships = 4,
     .ship = 0x0B,
     .ship_step = 4,
     .ship_press_at = 272,
     .ship_press_every = 10,
     .customs = 0,
     .custom_press_at = 0,
     .custom_press_every = 0,
     // The spawn 0x0C083CD0 (a free slot from the word at 0x0C5B026C to the one at 0x0C4535E8) and 0x0C082AB0.
     .item_form = ItemForm::kPink,
     .item_pool = 0x0C5B68EC,
     .item_size = 0x6C,
     .item_slots = 0x160,
     .item_first = 0x0C5B026C,
     .item_end = 0x0C4535E8,
     .item_kinds = 0x0C1087F4,
     .ship_place = 0x18,
     // The pickup (0x0C083220) makes an option (flags 0xC4000004) and counts it at +0x290; two at the most, a third
     // gives score instead.
     .options = 0x0C49C5DC + 0x290,
     .most_options = 2,
     .option_types = 0,
     .option_type_at = 0,
     .option_order = 0,
     .option_held = 0,
     .power_items = true,
     .player = 0x0C49C5DC,
     .lives = 0x27B,
     .bombs = 0,
     .pieces = 0,
     // The shot's level: a power item (0x0C082C60) adds one up to 3 (from 3, score instead); +0x27C its mode.
     .power = 0x27D,
     .power_count = 0,
     .shield = 0x286,
     .medal = 0,
     .rank = 0x0C453AB0,
     .rank_ceiling = 0x0C3B0B08,
     // Five at the most: with six in stock the game never takes a ship (findings.md, "Pink Sweets").
     .most_lives = 5,
     .most_bombs = 0,
     .most_pieces = 0,
     .most_power = 3,
     .most_medal = 0,
     .most_shield = 0x80,
     .guard = 0x28F,
     .state_on = 0xCE,
     // The HUD's loop (0x0C075872) draws the stock (0x0C0782F0) while bit 31 of the long at +4 is set; the draw clears it.
     .redraw = 0x04,
     .redraw_bit = 0x80},
};

// The credit's presses before its first stage, from power-on: long-play's (scenarios/long-play.toml), which reach
// every game's first stage, and the stick to the right for the ship before the press that takes it.
constexpr uint64_t kCoinAt = 1500;
constexpr uint64_t kReachBy = kCoinAt + 3000;  // the first stage has begun by then in all three (2111 the latest)

bool scripted_down(const PracticeGame &g, int ship, int custom, B b, uint64_t f) {
  if (f < kCoinAt) return false;
  const uint64_t t = f - kCoinAt;
  auto held = [t](uint64_t at, uint64_t hold) { return t >= at && t < at + hold; };
  switch (b) {
    case B::coin1: return held(0, 6);
    case B::start1: return held(60, 6);
    case B::p1_b1: return held(200, 6) || held(300, 6);
    case B::p1_right:
      for (int i = 0; i < ship; ++i)
        if (held(g.ship_press_at + g.ship_press_every * static_cast<uint64_t>(i), 4)) return true;
      return false;
    case B::p1_down:
      for (int i = 0; i < custom; ++i)
        if (held(g.custom_press_at + g.custom_press_every * static_cast<uint64_t>(i), 4)) return true;
      return false;
    default: return false;
  }
}

uint32_t r8(const ibara::Machine &m, uint32_t a) { return m.work_ram()[a - ibara::Machine::kWorkRamBase]; }
uint32_t r16(const ibara::Machine &m, uint32_t a) { return r8(m, a) << 8 | r8(m, a + 1); }
uint32_t r32(const ibara::Machine &m, uint32_t a) { return r16(m, a) << 16 | r16(m, a + 2); }

// Writes `bytes` before the next frame, and keeps the write in the recording.
void poke(ibara::Machine &m, Replay &rec, uint32_t address, std::vector<uint8_t> bytes) {
  ReplayPoke p{m.frame() + 1, address, std::move(bytes)};
  apply_poke(m, p);
  rec.pokes.push_back(std::move(p));
}
std::vector<uint8_t> be32(uint32_t v) {
  return {static_cast<uint8_t>(v >> 24), static_cast<uint8_t>(v >> 16), static_cast<uint8_t>(v >> 8),
          static_cast<uint8_t>(v)};
}

// The scene ids the game's list names from `place` on: entries of three words, a time, 0xFF02 and the id.
std::vector<int> scene_list(const ibara::Machine &m, uint32_t place, int most) {
  std::vector<int> out;
  for (int i = 0; i < most; ++i) {
    const uint32_t e = place + 6 * static_cast<uint32_t>(i);
    if (e < ibara::Machine::kWorkRamBase || e + 6 > ibara::Machine::kWorkRamBase + ibara::Machine::kWorkRamSize) break;
    if (r16(m, e + 2) != 0xFF02) break;
    out.push_back(static_cast<int>(r16(m, e + 4) & 0xFF));
  }
  return out;
}

std::unique_ptr<ibara::Machine> power_on(const PracticeBoard &b, const ibara::RtcTime &clock,
                                         const std::optional<Eeprom> &eeprom, ibara::Machine::CpuTiming timing) {
  auto m = std::make_unique<ibara::Machine>(b.roms, clock);
  m->set_sound_recording(true);
  m->set_cpu_timing(timing);
  if (b.engine) b.engine(*m);
  if (eeprom) m->set_eeprom(*eeprom);
  return m;
}

// The counter's value in stage `n` (1-based).
int stage_counter(const PracticeGame &g, int n) { return (g.counter_first + n - 1) & 0xFF; }

std::string board_key(const PracticeBoard &b, const std::string &game, int ship, int custom) {
  char k[160];
  std::snprintf(k, sizeof k, "%s|ship %d.%d|%04d-%02d-%02dT%02d:%02d:%02d|%08x|%s", game.c_str(), ship, custom,
                b.clock.year,
                b.clock.month, b.clock.day, b.clock.hour, b.clock.minute, b.clock.second,
                b.eeprom ? ibara::crc32(0, b.eeprom->data(), b.eeprom->size() * sizeof(uint16_t)) : 0u,
                b.timing == ibara::Machine::CpuTiming::cache ? "cache" : "interpreter");
  return k;
}

}  // namespace

bool boss_here(const BossWatch &w) {
  return w.state() == BossWatch::State::kHere && w.core().score >= 100000;
}

const char *practice_value_name(PracticeValue v) {
  switch (v) {
    case PracticeValue::kLives: return "lives";
    case PracticeValue::kBombs: return "bombs";
    case PracticeValue::kPieces: return "bomb pieces";
    case PracticeValue::kPower: return "shot power";
    case PracticeValue::kMedal: return "medal value";
    case PracticeValue::kShield: return "shield";
    case PracticeValue::kOptions: return "options";
    case PracticeValue::kOptionType: return "option type";
    case PracticeValue::kRank: return "rank";
    default: return "";
  }
}

bool PracticeGame::has(PracticeValue v) const {
  switch (v) {
    case PracticeValue::kLives: return lives != 0;
    case PracticeValue::kBombs: return bombs != 0;
    case PracticeValue::kPieces: return pieces != 0;
    case PracticeValue::kPower: return power != 0;
    case PracticeValue::kMedal: return medal != 0;
    case PracticeValue::kShield: return shield != 0;
    case PracticeValue::kOptions: return options != 0;
    case PracticeValue::kOptionType: return option_types != 0;
    case PracticeValue::kRank: return rank != 0;
    default: return false;
  }
}

int PracticeGame::most(PracticeValue v) const {
  switch (v) {
    case PracticeValue::kLives: return most_lives;
    case PracticeValue::kBombs: return most_bombs;
    case PracticeValue::kPieces: return most_pieces;
    case PracticeValue::kPower: return most_power;
    case PracticeValue::kMedal: return most_medal;
    case PracticeValue::kShield: return most_shield;
    case PracticeValue::kOptions: return most_options;
    case PracticeValue::kOptionType: return option_types - 1;
    case PracticeValue::kRank: return 0xFFFFFF;
    default: return 0;
  }
}

const PracticeGame *practice_game(std::string_view game_id) {
  for (const PracticeGame &g : kGames)
    if (game_id == g.game) return &g;
  return nullptr;
}

std::optional<int> PracticeSetup::value(PracticeValue v) const {
  switch (v) {
    case PracticeValue::kLives: return lives;
    case PracticeValue::kBombs: return bombs;
    case PracticeValue::kPieces: return pieces;
    case PracticeValue::kPower: return power;
    case PracticeValue::kMedal: return medal;
    case PracticeValue::kShield: return shield;
    case PracticeValue::kOptions: return options;
    case PracticeValue::kOptionType: return option_type;
    case PracticeValue::kRank: return rank ? std::optional<int>(static_cast<int>(*rank)) : std::nullopt;
    default: return std::nullopt;
  }
}

int PracticeValues::get(PracticeValue v) const {
  switch (v) {
    case PracticeValue::kLives: return lives;
    case PracticeValue::kBombs: return bombs;
    case PracticeValue::kPieces: return pieces;
    case PracticeValue::kPower: return power;
    case PracticeValue::kMedal: return medal;
    case PracticeValue::kShield: return shield;
    case PracticeValue::kOptions: return options;
    case PracticeValue::kOptionType: return option_type;
    case PracticeValue::kRank: return static_cast<int>(rank);
    default: return -1;
  }
}

PracticeValues practice_read(const ibara::Machine &m, const PracticeGame &g) {
  PracticeValues v;
  auto pl = [&](uint32_t off) { return off ? static_cast<int>(r8(m, g.player + off)) : -1; };
  v.lives = pl(g.lives);
  v.bombs = pl(g.bombs);
  v.pieces = pl(g.pieces);
  v.power = pl(g.power);
  v.shield = pl(g.shield);
  v.medal = g.medal ? static_cast<int>(r8(m, g.medal)) : -1;
  v.rank = g.rank ? r32(m, g.rank) : 0;
  v.options = g.options ? static_cast<int>(r8(m, g.options)) : -1;
  if (g.option_type_at) {
    // The first option's, in the slots' order (player 1: type * 2; 0xFF: none in that slot; the byte after the three is
    // not one). The pickup fills the slots in an order by where the item was, so a single option need not be first.
    for (uint32_t i = 0; i < static_cast<uint32_t>(g.most_options) && v.option_type < 0; ++i) {
      const uint32_t t = r8(m, g.player + g.option_type_at + i);
      if (t != 0xFF) v.option_type = static_cast<int>(t / 2);
    }
  }
  v.ship = g.ship_step ? static_cast<int>(r8(m, g.player + g.ship) / g.ship_step) : -1;
  v.custom = g.customs ? static_cast<int>(r8(m, g.player + g.ship) % g.ship_step) : -1;
  v.stage_counter = static_cast<int>(r8(m, g.counter));
  v.scene = static_cast<int>(r8(m, g.scene));
  return v;
}

std::string practice_set_values(ibara::Machine &m, Replay &rec, const PracticeGame &g, const PracticeSetup &s) {
  std::string said;
  auto note = [&](PracticeValue v, long long n) {
    said += std::string(said.empty() ? "" : ", ") + practice_value_name(v) + " " + std::to_string(n);
  };
  auto byte = [&](PracticeValue v, uint32_t address, const std::optional<int> &value) {
    if (!value || !g.has(v)) return;
    const int n = std::clamp(*value, 0, g.most(v));
    poke(m, rec, address, {static_cast<uint8_t>(n)});
    note(v, n);
  };
  byte(PracticeValue::kLives, g.player + g.lives, s.lives);
  if (s.lives && g.redraw)  // and asks the game to draw its stock again
    poke(m, rec, g.player + g.redraw, {static_cast<uint8_t>(r8(m, g.player + g.redraw) | g.redraw_bit)});
  byte(PracticeValue::kBombs, g.player + g.bombs, s.bombs);
  byte(PracticeValue::kPieces, g.player + g.pieces, s.pieces);
  if (s.power && g.has(PracticeValue::kPower) && !g.power_items) {
    // A whole level, none toward the next.
    byte(PracticeValue::kPower, g.player + g.power, s.power);
    if (g.power_count) poke(m, rec, g.player + g.power_count, {0});
  }
  byte(PracticeValue::kMedal, g.medal, s.medal);
  byte(PracticeValue::kShield, g.player + g.shield, s.shield);
  if (s.rank && g.has(PracticeValue::kRank)) {
    // Never easier than the ceiling the game holds now: a life lost puts the rank back up to it, not past it.
    const uint32_t ceiling = g.rank_ceiling ? r32(m, g.rank_ceiling) : 0xFFFFFF;
    const uint32_t raw = std::min({*s.rank, ceiling, 0xFFFFFFu});
    poke(m, rec, g.rank, be32(raw));
    char h[16];
    std::snprintf(h, sizeof h, "0x%06X", raw);
    said += std::string(said.empty() ? "" : ", ") + "rank " + h;
  }
  return said;
}

std::string practice_put_items(ibara::Machine &m, Replay &rec, const PracticeGame &g, const PracticeSetup &s,
                               int *put) {
  if (put) *put = 0;
  struct Item {
    uint32_t kind, type;
  };
  std::vector<Item> items;
  if (s.power && g.power_items) {
    const int now = static_cast<int>(r8(m, g.player + g.power));
    const int want = std::clamp(*s.power, 0, g.most_power);
    if (want < now) return "the shot's power is above the one chosen";
    for (int i = now; i < want; ++i) items.push_back({0, 0});
  }
  if (s.options && g.options) {
    const int now = static_cast<int>(r8(m, g.options));
    const int want = std::clamp(*s.options, 0, g.most_options);
    if (want < now) return "the ship has more options than chosen";
    std::vector<bool> held(8, false);
    for (int i = now; i < want; ++i) {
      uint32_t type = 0;
      if (g.option_types) {
        type = static_cast<uint32_t>(std::clamp(s.option_type.value_or(0), 0, g.option_types - 1));
      } else if (g.option_order) {
        // The type the game's own drop gives next, the one before it taken already.
        for (uint32_t k = 0; k < 7; ++k) {
          const uint32_t t = r32(m, g.option_order + 4 * k) & 7;
          if (!held[t] && r32(m, g.option_held + 4 * t) == 0) {
            type = t;
            break;
          }
        }
        held[type] = true;
      }
      items.push_back({1, type});
    }
  }
  if (items.empty()) return {};
  // A free slot holds 0 in its first long; Pink Sweets' items take the slots its words name.
  uint32_t first = 0, end = g.item_slots;
  if (g.item_first) {
    first = r16(m, g.item_first);
    end = std::min<uint32_t>(r16(m, g.item_end), g.item_slots);
  }
  const uint32_t place_a = r32(m, g.player + g.ship_place), place_b = r32(m, g.player + g.ship_place + 4);
  const uint32_t rank = r32(m, g.rank);
  size_t next = 0;
  for (uint32_t i = first; i < end && next < items.size(); ++i) {
    const uint32_t a = g.item_pool + i * g.item_size;
    if (r32(m, a) != 0) continue;
    const Item &it = items[next++];
    // The slot as it is, with the fields the game's spawn writes written (the others it leaves as they are, too).
    std::vector<uint8_t> b(g.item_size);
    for (uint32_t k = 0; k < g.item_size; ++k) b[k] = static_cast<uint8_t>(r8(m, a + k));
    auto l = [&](uint32_t off, uint32_t v) {
      for (int k = 0; k < 4; ++k) b[off + static_cast<uint32_t>(k)] = static_cast<uint8_t>(v >> (24 - 8 * k));
    };
    if (g.item_form == ItemForm::kPink) {
      const uint32_t d = g.item_kinds + 32 * it.kind, pictures = r32(m, d + 4), picture = r32(m, pictures + 16 * it.type);
      l(0x00, 0xC0800004);
      l(0x04, it.kind);
      l(0x08, it.type);
      l(0x0C, 0);
      l(0x10, pictures);
      l(0x14, picture);
      l(0x18, r32(m, picture));
      l(0x1C, r32(m, picture + 4));
      l(0x20, r32(m, picture));
      l(0x24, r32(m, d + 8));
      l(0x2C, place_a);
      l(0x30, place_b);
      l(0x34, 0);
      l(0x38, 0);
      l(0x3C, 0);
      l(0x40, 0x808080);
      l(0x44, 0xFFFF0000u - ((0x1000000u - rank) >> 12));  // its fall, by the rank
      b[0x54] = 0;
      b[0x56] = 0;
      b[0x57] = 60;
      b[0x5A] = b[0x5B] = 0;
      // The word the spawn copies from 0x0C3AE100 (0x0C082BAA).
      b[0x62] = static_cast<uint8_t>(r8(m, 0x0C3AE100));
      b[0x63] = static_cast<uint8_t>(r8(m, 0x0C3AE101));
      b[0x68] = b[0x69] = b[0x6A] = b[0x6B] = 0;
    } else {
      const uint32_t d = g.item_kinds + 8 * it.kind, pictures = r32(m, d), picture = r32(m, pictures + 16 * it.type);
      l(0x00, 0xD0000004);
      l(0x04, it.kind);
      l(0x08, it.type);
      l(0x0C, 0);
      l(0x10, pictures);
      l(0x14, picture);
      l(0x18, r32(m, picture));
      l(0x1C, r32(m, picture + 4));
      l(0x20, r32(m, d + 4));
      l(0x28, place_a);
      l(0x2C, place_b);
      l(0x30, 0);
      l(0x34, 0);
      l(0x38, 0);
      l(0x3C, 0x808080);
      // Its fall: Ibara's by the rank, Black Label's fixed.
      l(0x40, g.item_form == ItemForm::kIbara ? 0xFFF70000u + (rank >> 5) : 0xFFFD0000u);
      b[0x44] = 0;
      b[0x46] = 0;
      b[0x47] = 64;
      b[0x4E] = b[0x4F] = b[0x50] = 0;
    }
    poke(m, rec, a, std::move(b));
  }
  if (next < items.size()) return "no free item slot";
  if (put) *put = static_cast<int>(items.size());
  return {};
}

std::string PracticeCredit::again() {
  if (!machine || start_state_.empty()) return "nothing to go back to";
  try {
    machine->load_own_state(start_state_);
  } catch (const ibara::StateError &e) {
    return e.what();
  }
  machine->set_cpu_timing(start_recording_.cpu_timing);
  recording = start_recording_;
  return {};
}

void PracticeCredit::keep_start() {
  start_frame = machine->frame();
  start_state_ = machine->save_state();
  start_recording_ = recording;
}

const PracticeKeep::Kept *PracticeKeep::find(const std::string &key) const {
  const auto it = kept_.find(key);
  return it == kept_.end() ? nullptr : &it->second;
}

void PracticeKeep::put(const std::string &key, Kept k) { kept_[key] = std::move(k); }

std::string practice_take_over(const PracticeBoard &board, const Replay &r, uint64_t frame, PracticeCredit &out,
                               const std::string &what) {
  const auto t0 = Clock::now();
  if (frame == 0 || frame > r.frames) return "the frame is outside the replay";
  out = PracticeCredit{};
  out.game = r.game;
  out.machine = power_on(board, r.clock, r.eeprom, r.cpu_timing);
  ibara::Machine &m = *out.machine;
  ReplayPlayer player(r);
  Replay &rec = out.recording;
  rec.begin(r.game, r.clock, r.eeprom);
  rec.cpu_timing = r.cpu_timing;
  while (m.frame() < frame) {
    player.apply(m);
    rec.note(m);
    m.run_frame();
  }
  for (const ReplayPoke &p : r.pokes)
    if (p.frame <= frame) rec.pokes.push_back(p);
  rec.practice = what;
  rec.casual = true;
  out.keep_start();
  out.made_seconds = std::chrono::duration<double>(Clock::now() - t0).count();
  return {};
}

std::string practice_start(const PracticeBoard &board, const std::string &game_id, const PracticeSetup &setup,
                           PracticeCredit &out, PracticeReport *report, PracticeKeep *keep) {
  const auto t0 = Clock::now();
  const PracticeGame *gp = practice_game(game_id);
  if (!gp) return "practice does not know this game";
  const PracticeGame &g = *gp;
  if (setup.stage < 1 || setup.stage > g.stages) return "no such stage";
  if (setup.ship < 0 || setup.ship >= g.ships) return "no such ship";
  if (setup.custom < 0 || setup.custom >= std::max(g.customs, 1)) return "no such custom type";
  PracticeReport rep;
  out = PracticeCredit{};
  out.game = game_id;
  const std::string what = (setup.boss ? "boss " : "stage ") + std::to_string(setup.stage);
  const std::string key = board_key(board, game_id, setup.ship, setup.custom);
  const std::string boss_key = key + "|stage " + std::to_string(setup.stage);
  // From the board kItemFrames before the player takes over: the items put, the frames for the game to take them, then
  // the values written.
  auto finish = [&](ibara::Machine &m, Replay &rec) {
    rep.items_frame = m.frame() + 1;
    int put = 0;
    if (std::string e = practice_put_items(m, rec, g, setup, &put); !e.empty()) return e;
    rep.items = put;
    for (int b = 0; b < kButtons; ++b) m.set_button(static_cast<B>(b), false);
    const bool wants_options = setup.options && g.options;
    const bool wants_power = setup.power && g.power_items;
    auto options_now = [&] { return static_cast<int>(r8(m, g.options)); };
    auto power_now = [&] { return static_cast<int>(r8(m, g.player + g.power)); };
    auto taken = [&] {
      return (!wants_options || options_now() == std::clamp(*setup.options, 0, g.most_options)) &&
             (!wants_power || power_now() == std::clamp(*setup.power, 0, g.most_power));
    };
    // kItemFrames at least; a stage's start more while the game's pickup has not begun (Pink Sweets' characters 1
    // and 2 reach their first stage three frames before it does), a boss start never.
    int frames = 0;
    while (frames < kItemFrames || (!taken() && !setup.boss && frames < kItemFramesMost)) {
      rec.note(m);
      m.run_frame();
      ++frames;
    }
    rep.item_frames = frames;
    if (wants_options && !taken())
      return "the game took " + std::to_string(options_now()) + " options, not " + std::to_string(*setup.options);
    if (wants_power && !taken())
      return "the game's shot power is " + std::to_string(power_now()) + ", not " + std::to_string(*setup.power);
    rep.values_frame = m.frame() + 1;
    practice_set_values(m, rec, g, setup);
    // The boss met as a ship coming back meets play: the time without harm the run on held up ends a little later,
    // the game counting it down, so the shots it stood in pass.
    if (setup.boss) poke(m, rec, g.player + g.guard, {static_cast<uint8_t>(kBossGrace)});
    out.keep_start();
    out.made_seconds = std::chrono::duration<double>(Clock::now() - t0).count();
    if (report) *report = rep;
    return std::string();
  };
  // A boss start made before: its board as it was the frame before the boss came.
  if (setup.boss && keep) {
    if (const PracticeKeep::Kept *k = keep->find(boss_key)) {
      out.machine = power_on(board, board.clock, board.eeprom, board.timing);
      try {
        out.machine->load_own_state(k->state);
      } catch (const ibara::StateError &e) {
        return e.what();
      }
      out.machine->set_cpu_timing(board.timing);
      out.recording = k->recording;
      out.from_keep = true;
      rep = k->report;
      return finish(*out.machine, out.recording);
    }
  }
  out.machine = power_on(board, board.clock, board.eeprom, board.timing);
  ibara::Machine &m = *out.machine;
  Replay &rec = out.recording;
  rec.begin(game_id, board.clock, m.eeprom());
  rec.cpu_timing = board.timing;
  // The board at the first stage's entry, kept from a start before with the same ship.
  const std::string entry_key = "entry|" + key;
  bool from_entry = false;
  if (keep) {
    if (const PracticeKeep::Kept *k = keep->find(entry_key)) {
      try {
        m.load_own_state(k->state);
        m.set_cpu_timing(board.timing);
        rec = k->recording;
        from_entry = true;
      } catch (const ibara::StateError &) {
        // Played again from power-on below.
      }
    }
  }
  rec.practice = what;
  rec.casual = true;
  // To the first stage's entry in the scene list, by the credit's own presses; there the place is moved on, and the
  // game enters the stage.
  const int want = stage_counter(g, setup.stage);
  bool moved = false;
  int scene_want = -1;
  for (;;) {
    const uint32_t counter = r8(m, g.counter);
    if (!moved) {
      uint32_t place = 0, at = 0;
      if (!g.read_in_place && counter == 1 && r8(m, g.depth) == 1) {
        at = g.places;
        place = r32(m, g.places);
      } else if (g.read_in_place && counter == 0xFF && r16(m, r32(m, g.script) + 2) == 0xFF02) {
        at = g.script;
        place = r32(m, g.script);
      }
      if (at) {
        rep.scenes = scene_list(m, place, 16);
        if (static_cast<int>(rep.scenes.size()) < g.stages)
          return "the game's scene list names " + std::to_string(rep.scenes.size()) + " stages, not " +
                 std::to_string(g.stages);
        if (keep && !from_entry) keep->put(entry_key, {m.save_state(), rec, {}});
        scene_want = rep.scenes[static_cast<size_t>(setup.stage - 1)];
        if (setup.stage > 1) {
          rep.select_frame = m.frame();
          poke(m, rec, at, be32(place + 6 * static_cast<uint32_t>(setup.stage - 1)));
          // The game adds one as it enters the scene.
          poke(m, rec, g.counter, {static_cast<uint8_t>((want - 1) & 0xFF)});
        }
        moved = true;
      }
    } else if (static_cast<int>(counter) == want && static_cast<int>(r8(m, g.scene)) == scene_want) {
      rep.stage_frame = m.frame();
      break;
    }
    if (m.frame() >= kReachBy) break;
    const uint64_t f = m.frame() + 1;
    for (int b = 0; b < kButtons; ++b)
      m.set_button(static_cast<B>(b), scripted_down(g, setup.ship, setup.custom, static_cast<B>(b), f));
    rec.note(m);
    m.run_frame();
  }
  for (int b = 0; b < kButtons; ++b) m.set_button(static_cast<B>(b), false);
  if (!moved) return "the game did not reach its first stage's entry";
  if (!rep.stage_frame) return "the stage did not begin";
  if (g.ship_step) rep.ship_chosen = static_cast<int>(r8(m, g.player + g.ship) / g.ship_step);
  if (g.customs) rep.custom_chosen = static_cast<int>(r8(m, g.player + g.ship) % g.ship_step);
  if (!setup.boss) return finish(m, rec);

  // Run the stage on, nothing pressed, the ship kept from harm by the game's own time without harm (held up while it is
  // in play: set again only when it runs low, so the replay holds a write every few seconds), to the boss's coming;
  // then go back to the frame before it from the last state kept on the way. Should a hit come all the same, it is
  // counted and the life given back.
  const auto b0 = Clock::now();
  const GadgetMemory *gm = gadget_memory(game_id);
  if (!gm || !gm->enemies) return "the game's enemies are not known";
  // The last state kept on the way (one only: a state is some 40 MB): the board goes back to it once the boss came.
  struct Point {
    std::vector<uint8_t> state;
    Replay rec;
  } point;
  constexpr uint64_t kEvery = 300, kMost = 40000;
  // The game sets 236 to 240 as a ship comes back; 0xE0 is the state of a ship hit (findings.md, "Practice").
  constexpr uint8_t kGuard = 240, kGuardLow = 16, kHit = 0xE0;
  const uint64_t from = m.frame();
  const int lives = static_cast<int>(r8(m, g.player + g.lives));
  BossWatch watch;
  uint64_t came = 0;
  while (m.frame() < from + kMost) {
    if ((m.frame() - from) % kEvery == 0) point = {m.save_state(), rec};
    if (r8(m, g.player) == g.state_on && r8(m, g.player + g.guard) < kGuardLow) {
      poke(m, rec, g.player + g.guard, {kGuard});
      ++rep.guards;
    }
    const bool was_on = r8(m, g.player) != kHit;
    rec.note(m);
    m.run_frame();
    if (static_cast<int>(r8(m, g.counter)) != want) return "the stage ended before a boss came";
    if (was_on && r8(m, g.player) == kHit) ++rep.hits;
    if (static_cast<int>(r8(m, g.player + g.lives)) < lives) {
      poke(m, rec, g.player + g.lives, {static_cast<uint8_t>(lives)});
      ++rep.lives_kept;
    }
    watch.frame(read_enemies(m, gm), read_frame_counter(m, gm));
    if (boss_here(watch)) {
      came = m.frame();
      break;
    }
  }
  if (!came) return "no boss came";
  rep.boss_frame = came;
  // Back to the last point (before the frame before it: the boss is seen after a frame has run), and on from there as
  // the run went to kItemFrames before that: finish() lets the frames for the items run.
  const uint64_t stop = came - 1 - static_cast<uint64_t>(kItemFrames);
  const Replay full = rec;
  if (point.state.empty() || point.rec.frames > stop) return "no state was kept on the way";
  try {
    m.load_own_state(point.state);
  } catch (const ibara::StateError &e) {
    return e.what();
  }
  m.set_cpu_timing(board.timing);
  rec = std::move(point.rec);
  point.state.clear();
  size_t next = rec.pokes.size();
  while (m.frame() < stop) {
    const uint64_t f = m.frame() + 1;
    for (; next < full.pokes.size() && full.pokes[next].frame <= f; ++next) {
      apply_poke(m, full.pokes[next]);
      rec.pokes.push_back(full.pokes[next]);
    }
    rec.note(m);
    m.run_frame();
  }
  rep.boss_seconds = std::chrono::duration<double>(Clock::now() - b0).count();
  if (keep) keep->put(boss_key, {m.save_state(), rec, rep});
  return finish(m, rec);
}

// --- The rank to offer -------------------------------------------------------------------------------------------

std::vector<RankMoment> replay_rank_moments(const PracticeBoard &board, const Replay &r,
                                            const std::function<bool()> &stop) {
  std::vector<RankMoment> out;
  const PracticeGame *g = practice_game(r.game);
  const GadgetMemory *gm = gadget_memory(r.game);
  if (!g || !gm || !r.practice.empty() || !r.credit) return out;
  auto m = power_on(board, r.clock, r.eeprom, r.cpu_timing);
  ReplayPlayer player(r);
  int last = static_cast<int>(r8(*m, g->counter)), stage = 0;
  bool boss_read = false;
  BossWatch watch;
  while (m->frame() < r.frames) {
    if (stop && (m->frame() & 1023) == 0 && stop()) break;
    player.apply(*m);
    m->run_frame();
    const int counter = static_cast<int>(r8(*m, g->counter));
    if (counter != last) {
      // A stage begins as the counter moves on to it (from the one before, or from 0xFF for Pink Sweets' first).
      const int n = ((counter - g->counter_first) & 0xFF) + 1;
      if (n >= 1 && n <= g->stages && last == ((counter - 1) & 0xFF)) {
        stage = n;
        boss_read = false;
        watch.reset();
        out.push_back({stage, false, r32(*m, g->rank)});
      }
      last = counter;
    }
    if (stage && !boss_read) {
      watch.frame(read_enemies(*m, gm), read_frame_counter(*m, gm));
      if (boss_here(watch)) {
        boss_read = true;
        out.push_back({stage, true, r32(*m, g->rank)});
      }
    }
  }
  return out;
}

namespace {

// The fixed table: the rank of a plain credit in a scripted run at each stage's first frame and each boss's coming,
// raw, as the game holds it (0: no stage). The run (findings.md, "Practice", says how it was made): the factory-fresh
// EEPROM, the self-test's clock, cache timing; coin at 1500, Start, the ship taken, then the shot held 50 frames of
// every 60 with the stick moved at random, its lives set to 2 every 300 frames so it goes through every stage. Such a
// player is often hit, and each hit puts the rank back up to its ceiling: these are an easy credit's ranks.
struct TableRow {
  const char *game;
  uint32_t start[7], boss[7];
};
constexpr TableRow kTable[] = {
    {"ibara",
     {0xCFEB58, 0xDDA6A0, 0xDFB24C, 0xDDF4D6, 0xDE9918, 0xDF874C, 0},
     {0xDFCEB0, 0xDEA913, 0xDFE7D4, 0xDE75C7, 0xDFD8AC, 0xDC9D23, 0}},
    {"ibarablk",
     {0xFFFFFF, 0xFFFFFF, 0xFFFFFF, 0xBBDA7F, 0xFFFFFF, 0xFFFFFF, 0},
     {0xEBFFFF, 0xFFFFFF, 0xFFFFFF, 0xFFFFFF, 0xE2A0FF, 0xFFFFFF, 0}},
    {"pinkswts",
     {0xCFE8D4, 0xDF42EA, 0xDF1F6D, 0xDF410D, 0xDF3CA8, 0xDF6346, 0xDF5899},
     {0xDFF4C0, 0xDF00B4, 0xDF5B9A, 0xDF1DBE, 0xDE3FAB, 0xDF6869, 0xDECD7E}},
};

}  // namespace

std::optional<uint32_t> rank_table(const std::string &game_id, int stage, bool boss) {
  for (const TableRow &t : kTable) {
    if (game_id != t.game || stage < 1 || stage > 7) continue;
    const uint32_t v = (boss ? t.boss : t.start)[stage - 1];
    if (v) return v;
  }
  return std::nullopt;
}

RankOffer rank_offer(const std::vector<RankMoment> &moments, const std::string &game_id, int stage, bool boss) {
  RankOffer o;
  std::vector<uint32_t> v;
  for (const RankMoment &m : moments)
    if (m.stage == stage && m.boss == boss) v.push_back(m.rank);
  if (!v.empty()) {
    std::sort(v.begin(), v.end());
    o.known = o.from_replays = true;
    o.replays = static_cast<int>(v.size());
    o.lowest = v.back();   // the easiest: the highest raw value
    o.highest = v.front();  // the hardest
    o.usual = v[v.size() / 2];
    return o;
  }
  if (const auto t = rank_table(game_id, stage, boss)) {
    o.known = true;
    o.lowest = o.usual = o.highest = *t;
  }
  return o;
}

std::filesystem::path RankFile::path(const std::filesystem::path &data, const std::string &game_id) {
  return game_dir(data, game_id) / "practice-ranks.txt";
}

std::string RankFile::load(const std::filesystem::path &file) {
  by_replay_.clear();
  std::ifstream in(file, std::ios::binary);
  // There but held a moment by another program (as in save): tried again a few times.
  std::error_code ec;
  for (int tries = 0; !in && tries < 10 && std::filesystem::exists(file, ec); ++tries) {
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    in.clear();
    in.open(file, std::ios::binary);
  }
  if (!in) return {};  // none yet
  std::string problems;
  int n = 0;
  for (std::string line; std::getline(in, line);) {
    ++n;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.empty() || line[0] == '#') continue;
    std::istringstream words(line);
    std::string name, item;
    words >> name;
    std::vector<RankMoment> v;
    bool ok = true;
    while (words >> item) {
      int stage = 0;
      char kind = 0;
      unsigned rank = 0;
      if (std::sscanf(item.c_str(), "%d:%c:%x", &stage, &kind, &rank) != 3 || (kind != 's' && kind != 'b')) {
        ok = false;
        break;
      }
      v.push_back({stage, kind == 'b', rank});
    }
    if (!ok) {
      problems += (problems.empty() ? "" : "; ") + std::string("line ") + std::to_string(n) + " is not understood";
      continue;
    }
    by_replay_[name] = std::move(v);
  }
  return problems;
}

std::string RankFile::save(const std::filesystem::path &file) const {
  std::error_code ec;
  std::filesystem::create_directories(file.parent_path(), ec);
  std::filesystem::path temp = file;
  temp += ".new";
  {
    std::ofstream out(temp, std::ios::binary | std::ios::trunc);
    out << "# The rank at each stage's start (s) and boss (b) in each replay, read by practice (practice.h).\n";
    for (const auto &[name, v] : by_replay_) {
      out << name;
      for (const RankMoment &m : v) {
        char item[32];
        std::snprintf(item, sizeof item, " %d:%c:%06X", m.stage, m.boss ? 'b' : 's', m.rank);
        out << item;
      }
      out << "\n";
    }
    if (!out) return "cannot write " + path_to_utf8(temp);
  }
  replace_file(temp, file, ec);
  if (ec) return "cannot replace " + path_to_utf8(file) + ": " + ec.message();
  return {};
}

void RankFile::keep_only(const std::vector<std::string> &names) {
  for (auto it = by_replay_.begin(); it != by_replay_.end();)
    it = std::find(names.begin(), names.end(), it->first) == names.end() ? by_replay_.erase(it) : std::next(it);
}

std::vector<RankMoment> RankFile::all() const {
  std::vector<RankMoment> out;
  for (const auto &[name, v] : by_replay_) out.insert(out.end(), v.begin(), v.end());
  return out;
}

std::string update_rank_file(const std::filesystem::path &data, const std::string &game_id, const PracticeBoard &board,
                             RankFile &file, const std::function<bool()> &stop) {
  const std::filesystem::path where = RankFile::path(data, game_id);
  std::string problems = file.load(where);
  std::vector<std::string> names;
  for (const ReplayEntry &e : list_replays(replays_dir(data, game_id))) {
    if (!e.problem.empty()) continue;
    const std::string name = path_to_utf8(e.file.filename());
    names.push_back(name);
    if (file.has(name)) continue;
    if (stop && stop()) break;
    Replay r;
    if (std::string err = load_replay(e.file, r); !err.empty() || r.game != game_id) continue;
    std::vector<RankMoment> moments = replay_rank_moments(board, r, stop);
    if (stop && stop()) break;  // read only in part: read again next time
    file.put(name, std::move(moments));
  }
  if (!(stop && stop())) file.keep_only(names);
  if (std::string e = file.save(where); !e.empty()) problems += (problems.empty() ? "" : "; ") + e;
  return problems;
}

}  // namespace rg
