// The play gadgets (gadgets.h): rank, shot power, medal, ships, items, bombs and shield, read from the game's own memory
// at the addresses in gadgets.cpp's table (docs/notes/findings.md, "Rank, medals, items and bombs" and "Gadgets for
// Black Label and Pink Sweets"), and drawn in the gadgets' style.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <utility>

#include "art.h"
#include "draw.h"
#include "gadgets.h"
#include "machine.h"
#include "text.h"

namespace rg {

using namespace palette;

namespace {

// Player 1's states in a credit (the top byte of its block's first long): on, hit, coming back.
// `on` is the game's (GadgetMemory::state_on).
constexpr uint8_t kStateHit = 0xE0, kStateBack = 0xA0;
constexpr int kMedalSteps = 19;  // steps 0 to 18
constexpr int kMaxBombs = 4, kPiecesForBomb = 40;
constexpr int kItemMedal = 3, kItemExtend = 6;
// Pink Sweets' item kinds (its handlers' table at 0x0C1087F4) in the numbers the gadgets use, and the places its drop
// order goes round.
constexpr int kPinkKinds[5] = {0, 1, kItemMedal, kItemExtend, 7};
constexpr int kPinkDrops = 8;

class Ram {
 public:
  explicit Ram(const ibara::Machine &m) : ram_(m.work_ram()) {}
  bool has(uint32_t a, uint32_t n) const {
    return a >= ibara::Machine::kWorkRamBase && a - ibara::Machine::kWorkRamBase + n <= ram_.size();
  }
  uint32_t u8(uint32_t a) const { return has(a, 1) ? ram_[a - ibara::Machine::kWorkRamBase] : 0; }
  uint32_t u16(uint32_t a) const { return u8(a) << 8 | u8(a + 1); }
  uint32_t u32(uint32_t a) const {
    if (!has(a, 4)) return 0;
    const size_t i = a - ibara::Machine::kWorkRamBase;
    return (static_cast<uint32_t>(ram_[i]) << 24) | (static_cast<uint32_t>(ram_[i + 1]) << 16) |
           (static_cast<uint32_t>(ram_[i + 2]) << 8) | ram_[i + 3];
  }

 private:
  const std::vector<uint8_t> &ram_;
};

// Each item kind's colour in the panels.
uint32_t item_colour(int kind) {
  switch (kind) {
    case 0: return kCrimson;
    case 1: return kViolet;
    case 2:
    case 5: return kTealLight;
    case 3: return kGold;
    case 4: return kPaleRose;
    case kItemExtend: return kGold;
    default: return kCream;
  }
}

// A thin frame inside `rect`.
void outline(SDL_Renderer *r, const SDL_FRect &rect, float w, SDL_FColor c) {
  fill_rect(r, {rect.x, rect.y, rect.w, w}, c);
  fill_rect(r, {rect.x, rect.y + rect.h - w, rect.w, w}, c);
  fill_rect(r, {rect.x, rect.y + w, w, rect.h - 2 * w}, c);
  fill_rect(r, {rect.x + rect.w - w, rect.y + w, w, rect.h - 2 * w}, c);
}

std::string hex6(uint32_t v) {
  char b[16];
  std::snprintf(b, sizeof b, "%06X", v & 0xFFFFFFu);
  return b;
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// Reading

GadgetDrop gadget_drop(uint8_t code, int medal_step) {
  // The game's item spawn (0x0C06B730, its switch at 0x0C06B76E): the code is the kind for 0 to 7, an option of a
  // type picked by chance for 1, a medal at the chain's step for 3; 8 to 14 are options of type code - 8.
  GadgetDrop d;
  if (code <= 7) {
    d.kind = code;
    if (code == 1) d.sub_known = false;
    if (code == kItemMedal) d.sub = medal_step;
  } else if (code <= 14) {
    d.kind = 1;
    d.sub = code - 8;
  } else {
    d.kind = -1;
    d.sub_known = false;
  }
  return d;
}

uint32_t gadget_item_colour(int kind) { return item_colour(kind); }

const char *gadget_item_name(int kind) {
  // What each kind does when taken (the pickup handlers from 0x0C06D0B0, findings.md).
  static const char *const names[8] = {"POWER", "OPTION", "PIECE", "MEDAL", "LEVEL", "BOMB", "1UP", "BONUS"};
  return kind >= 0 && kind < 8 ? names[kind] : "?";
}

PlayReading read_play(const ibara::Machine &m, const GadgetMemory *mem) {
  PlayReading p;
  read_play(m, mem, p);
  return p;
}

void read_play(const ibara::Machine &m, const GadgetMemory *mem, PlayReading &p) {
  // All of it read again; its lists keep the room they had (the gadgets read every board frame: no memory taken).
  std::vector<uint8_t> codes = std::move(p.next_codes);
  std::vector<int> out = std::move(p.items_out), sub = std::move(p.items_sub);
  codes.clear();
  out.clear();
  sub.clear();
  p = PlayReading{};
  p.next_codes = std::move(codes);
  p.items_out = std::move(out);
  p.items_sub = std::move(sub);
  if (!mem || !mem->plays()) return;
  const Ram ram(m);
  p.known = true;
  // Where a scene byte says which screen runs, the title's demonstration and the ship select are not play.
  const bool scene = !mem->scene || ram.u8(mem->scene) != 0;
  auto in_play = [&](uint32_t state) {
    return scene && (state == mem->state_on || state == kStateHit || state == kStateBack);
  };
  const uint32_t me = mem->player, state = ram.u8(me);
  p.in_play = in_play(state);
  p.out = state == 0;
  p.p2_in_play = in_play(ram.u8(me + mem->player_size));
  p.stage_counter = mem->stage_counter ? static_cast<int>(ram.u8(mem->stage_counter))
                    : scene            ? static_cast<int>((ram.u8(mem->stage) + 2) & 0xFF)
                                       : 0;
  p.lives = static_cast<int>(ram.u8(me + mem->lives));
  p.score = ram.u32(me + mem->score);
  if (mem->rank) {
    p.rank_raw = ram.u32(mem->rank);
    p.rank = rank_shown(p.rank_raw);
    p.rank_ceiling = ram.u32(mem->rank_ceiling);
    // The difficulty is one of eight.
    p.rank_top = ram.u32(mem->rank_tops + mem->rank_top_step * (ram.u8(mem->difficulty) & 7));
  }
  if (mem->bombs) {
    p.bombs = static_cast<int>(ram.u8(me + mem->bombs));
    p.pieces = static_cast<int>(ram.u8(me + mem->pieces));
  }
  if (mem->power) {
    p.power = std::min(static_cast<int>(ram.u8(me + mem->power)), kMaxPower);
    p.power_count = static_cast<int>(ram.u8(me + mem->power_count));
    p.power_need = p.power < kMaxPower ? static_cast<int>(ram.u8(mem->power_needs + static_cast<uint32_t>(p.power))) : 0;
  }
  if (mem->charge) {
    p.charge = std::min(static_cast<int>(ram.u8(me + mem->charge)), kFullCharge);
    // The speed goes round 0 1 2 3 2 1: up through four speeds and down again (the table at 0x0C108330).
    const int round = static_cast<int>(ram.u8(me + mem->ship_speed)) % 6;
    p.ship_speed = round <= 3 ? round : 6 - round;
    p.speeds_up = round < 3;
  }
  if (mem->hits) {
    // The spawn (0x0C082AB0) gives the 1UP past 2,500 hits, in any mode but 3, to an item made higher than 0xA0.
    p.hits = static_cast<int>(ram.u16(mem->hits)) - static_cast<int>(ram.u16(mem->hits_less));
    p.extend_next = p.hits >= kExtendHits && !(mem->extend_mode && ram.u8(mem->extend_mode) == 3);
  }
  if (mem->medal_step) {
    p.medal_step = std::min(static_cast<int>(ram.u8(mem->medal_step)), kMedalSteps - 1);
    // The medal's steps: the table of item kind 3, 16 bytes a step, the score at +4.
    const uint32_t steps = ram.u32(mem->item_scores + 8 * kItemMedal);
    const uint32_t at = steps + 16 * static_cast<uint32_t>(p.medal_step) + 4;
    p.medal_value = ram.has(at, 4) ? ram.u32(at) : 0;
  }
  p.items_out.assign(mem->item_slots, -1);
  p.items_sub.assign(mem->item_slots, 0);
  for (uint32_t i = 0; i < mem->item_slots; ++i) {
    const uint32_t a = mem->item_pool + i * mem->item_size;
    const uint32_t flags = ram.u32(a), kind = ram.u32(a + 4);
    // The kinds past these are taken items' words and other things that share the pool.
    if ((flags & mem->item_mask) != mem->item_live || kind >= (mem->drop_pairs ? 5u : 8u)) continue;
    p.items_out[i] = mem->drop_pairs ? kPinkKinds[kind] : static_cast<int>(kind);
    p.items_sub[i] = static_cast<int>(ram.u32(a + 8));
    p.medals_out += p.items_out[i] == kItemMedal;
  }
  // The spawn's own reading (Ibara's 0x0C06B742): the place is the byte at drop_place + the index byte's value, which is
  // 0 in a credit of player 1 and 1 in the demonstration; the kills it counts toward the next, at kills + that value.
  const uint32_t index = ram.u8(mem->drop_index);
  p.drop_place = static_cast<int>(ram.u8(mem->drop_place + index));
  if (mem->kills && !(mem->kills_off && ram.u8(mem->kills_off) != 0)) {
    p.kills_every = mem->kills_every;
    p.kills = std::min(static_cast<int>(ram.u8(mem->kills + index)), mem->kills_every - 1);
    p.every_kill = mem->every_kill && static_cast<int32_t>(ram.u32(mem->every_kill)) > 6;
  }
  std::array<uint8_t, 64> order{};
  size_t orders = 0;
  if (mem->drop_pairs) {
    static_assert(kPinkDrops <= 64);
    for (uint32_t i = 0; i < kPinkDrops; ++i)
      order[orders++] = static_cast<uint8_t>(kPinkKinds[std::min<uint32_t>(ram.u8(mem->drop_order + 2 * i), 4)]);
    // Enough hits: the 1UP comes first (from a carrier high enough), and the order goes on from where it was.
    if (p.extend_next) p.next_codes.push_back(kItemExtend);
  } else {
    // The order, to its 0xFF; at the end the game starts it again from the first.
    for (uint32_t i = 0; i < 64; ++i) {
      const uint32_t c = ram.u8(mem->drop_order + i);
      if (c == 0xFF) break;
      order[orders++] = static_cast<uint8_t>(c);
    }
  }
  p.drop_length = static_cast<int>(orders);
  if (orders)
    for (size_t i = static_cast<size_t>(p.drop_place); p.next_codes.size() < 6; ++i) {
      if (i >= orders) i = 0;
      p.next_codes.push_back(order[i]);
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Drawing

int Gadgets::fit_k(std::string_view s, int face, int k, float room) const {
  while (k > 1 && type_w(s, face, k) > room) --k;
  return k;
}

void Gadgets::waiting(const SDL_FRect &box, float top, int k) {
  type("--", box.x + std::round(24 * u_), top, 2, k, rgb(kCream, 0.45f));
}

// The rank as Black Label's own gauge shows it (findings.md, "Black Label's own rank gauge"): empty at the easiest,
// filling to the right as the game gets harder, one colour over the whole of it that turns with the value, without
// steps, and flashing at the hardest. Here in the poster's teal, gold and crimson.
void Gadgets::draw_rank(const SDL_FRect &box, bool full) {
  const float u = u_;
  header(box, "RANK", full ? 46.0f : 42.0f);
  const PlayReading &p = play_;
  const float left = box.x + std::round(24 * u), right = box.x + box.w - std::round(24 * u);
  const SDL_FColor dim = rgb(kCream, 0.62f);
  const float line = std::max(1.0f, std::round(u));
  const auto &pts = history_.points();
  const bool live = p.rank_top > 0 && (p.in_play || !pts.empty());
  const float v = live ? rank_fill(p.rank_raw, p.rank_top) : 0.0f;
  auto mix = [](uint32_t a, uint32_t b, float t) {
    const SDL_FColor x = rgb(a), y = rgb(b);
    return SDL_FColor{x.r + (y.r - x.r) * t, x.g + (y.g - x.g) * t, x.b + (y.b - x.b) * t, 1.0f};
  };
  auto colour = [&](float t) { return t < 0.5f ? mix(kTealLight, kGold, t * 2) : mix(kGold, kCrimson, t * 2 - 1); };

  // The gauge.
  const SDL_FRect g{left, box.y + std::round((full ? 64 : 54) * u), right - left, std::round((full ? 46 : 32) * u)};
  fill_rect(r_, g, rgb(0x000000, 0.45f));
  const float rim = std::max(1.0f, std::round(2 * u));
  const SDL_FRect in{g.x + rim, g.y + rim, g.w - 2 * rim, g.h - 2 * rim};
  rank_gauge_ = in;
  if (v > 0) {
    SDL_FColor c = colour(v);
    if (v >= 1 && (counter_ & 8)) c = mix(kCrimson, 0xffffff, 0.45f);
    // To a fraction of a pixel, so that it is seen to creep up.
    const float w = in.w * v, whole = std::floor(w);
    auto column = [&](float x, float cw, float a) {
      fill_gradient_v(r_, {x, in.y, cw, in.h}, {c.r, c.g, c.b, a}, {c.r * 0.72f, c.g * 0.72f, c.b * 0.72f, a});
      fill_rect(r_, {x, in.y, cw, std::max(1.0f, std::round(in.h * 0.28f))}, rgb(0xffffff, 0.26f * a));
    };
    if (whole > 0) column(in.x, whole, 1);
    if (w > whole) column(in.x + whole, 1, w - whole);
  }
  // Quarters, and the easiest it can still be when the game has moved that up from where the credit began.
  for (int i = 1; i < 4; ++i)
    fill_rect(r_, {std::round(in.x + in.w * static_cast<float>(i) / 4), in.y + in.h - std::round(in.h * 0.25f), line,
                   std::round(in.h * 0.25f)},
              rgb(kCream, 0.4f));
  if (live && p.rank_ceiling < p.rank_top)
    fill_rect(r_, {std::round(in.x + in.w * rank_fill(p.rank_ceiling, p.rank_top)), in.y, 2 * line, in.h}, rgb(kCream, 0.85f));
  fill_rect(r_, {g.x, g.y, g.w, rim}, rgb(kCream, 0.34f));
  fill_rect(r_, {g.x, g.y + g.h - rim, g.w, rim}, rgb(kCream, 0.34f));
  fill_rect(r_, {g.x, in.y, rim, in.h}, rgb(kCream, 0.34f));
  fill_rect(r_, {g.x + g.w - rim, in.y, rim, in.h}, rgb(kCream, 0.34f));
  // Its share in the title band.
  if (live) {
    const bool most = v >= 1;
    band_right(box, most ? "MAX" : std::to_string(static_cast<int>(v * 100)) + "%", full, most ? rgb(kGold) : rgb(0xffffff, 0.9f));
  }

  // Under it, small: the value as the game holds it (lower is harder) and the credit's time, and beside them the credit
  // so far on the gauge's own scale, the lives lost marked in crimson.
  const float ly = g.y + g.h + std::round((full ? 18 : 12) * u);
  const float gh = std::round((full ? 66 : 40) * u);
  const float th = type_h(0, 2);
  type(live ? hex6(p.rank_raw) : "------", left, ly, 0, 2, rgb(0xffffff, 0.85f));
  const int secs = history_.frames() / 60;
  char t[32];
  std::snprintf(t, sizeof t, "%d:%02d", secs / 60, secs % 60);
  type(pts.empty() ? "-:--" : t, left, ly + gh - th, 0, 2, dim);
  const float hx = left + type_w("DDDDDD", 0, 2) + std::round((full ? 20 : 14) * u);
  rank_graph({hx, ly, right - hx, gh});
}

void Gadgets::rank_graph(const SDL_FRect &h) {
  const PlayReading &p = play_;
  const float line = std::max(1.0f, std::round(u_));
  const auto &pts = history_.points();
  auto mix = [](uint32_t a, uint32_t b, float t) {
    const SDL_FColor x = rgb(a), y = rgb(b);
    return SDL_FColor{x.r + (y.r - x.r) * t, x.g + (y.g - x.g) * t, x.b + (y.b - x.b) * t, 1.0f};
  };
  auto colour = [&](float t) { return t < 0.5f ? mix(kTealLight, kGold, t * 2) : mix(kGold, kCrimson, t * 2 - 1); };
  fill_rect(r_, h, rgb(0x000000, 0.38f));
  fill_rect(r_, {h.x, h.y + h.h - line, h.w, line}, rgb(kCream, 0.22f));
  if (pts.empty() || p.rank_top == 0) return;
  // The points hold the shown number (rank_shown), low to high.
  auto share = [&](int shown) {
    return rank_fill(static_cast<uint32_t>(std::max(0, 0x1000000 - (shown << kRankShift))), p.rank_top);
  };
  float most = 0;
  for (const RankHistory::Point &q : pts) most = std::max(most, share(q.hi));
  const float top = std::clamp(most * 1.15f, 0.25f, 1.0f);  // a fourth of the gauge at the least
  const float bw = h.w / static_cast<float>(RankHistory::kPoints);
  auto y_of = [&](float s) { return std::round(h.y + h.h - line - (h.h - 3 * line) * std::min(1.0f, s / top)); };
  for (size_t i = 0; i < pts.size(); ++i) {
    const float bx = std::round(h.x + bw * static_cast<float>(i));
    const float bwi = std::max(1.0f, std::round(h.x + bw * static_cast<float>(i + 1)) - bx);
    if (pts[i].life_lost) {
      fill_rect(r_, {bx, h.y, 2 * line, h.h}, rgb(kCrimson, 0.6f));
      fill_rect(r_, {bx - line, h.y, 4 * line, 3 * line}, rgb(kCrimson));
    }
    const float hi = share(pts[i].hi), y_hi = y_of(hi), y_lo = y_of(share(pts[i].lo));
    const SDL_FColor c = colour(hi);
    fill_rect(r_, {bx, y_hi, bwi, h.y + h.h - y_hi}, {c.r, c.g, c.b, 0.22f});
    fill_rect(r_, {bx, y_hi, bwi, std::max(2 * line, y_lo - y_hi + line)}, {c.r, c.g, c.b, 0.95f});
  }
}

// Black Label's shot: its level of six, and the power items toward the next, which the game shows nowhere.
void Gadgets::draw_power(const SDL_FRect &box, bool full) {
  const float u = u_;
  header(box, "SHOT POWER", full ? 46.0f : 42.0f);
  const PlayReading &p = play_;
  const float left = box.x + std::round(24 * u), right = box.x + box.w - std::round(24 * u);
  const float line = std::max(1.0f, std::round(u));
  const bool live = p.in_play, most = live && p.power >= kMaxPower;
  // The level: six bars that stand taller as they go up, those reached in crimson.
  const float y0 = box.y + std::round((full ? 60 : 52) * u), h = std::round((full ? 44 : 30) * u);
  const float gap = std::round((full ? 8 : 6) * u);
  const std::string level = live ? "LV " + std::to_string(p.power) : "LV -";
  const float lw = type_w("LV 6", 0, full ? 3 : 2) + std::round(18 * u);
  type(level, left, y0 + h - type_h(0, full ? 3 : 2), 0, full ? 3 : 2, rgb(0xffffff, live ? 0.95f : 0.45f));
  const float cw = (right - left - lw + gap) / static_cast<float>(kMaxPower);
  for (int i = 0; i < kMaxPower; ++i) {
    const float x0 = std::round(left + lw + cw * static_cast<float>(i)), x1 = std::round(left + lw + cw * static_cast<float>(i + 1) - gap);
    const float bh = std::round(h * (0.45f + 0.11f * static_cast<float>(i)));
    const SDL_FRect b{x0, y0 + h - bh, x1 - x0, bh};
    if (live && i < p.power) {
      fill_gradient_v(r_, b, rgb(kPaleRose), rgb(kCrimson));
    } else {
      fill_rect(r_, b, rgb(kCream, 0.12f));
      if (live && i == p.power) outline(r_, b, std::max(1.0f, std::round(2 * u)), rgb(kPaleRose, 0.9f));
    }
  }
  // The items toward the next level: a cell for each it needs.
  const float ty = y0 + h + std::round((full ? 18 : 12) * u), ch = std::round((full ? 18 : 14) * u);
  const std::string count = !live ? "-/-" : most ? "MAX" : std::to_string(p.power_count) + "/" + std::to_string(p.power_need);
  const float ny = ty + std::round((ch - type_h(0, 2)) / 2);
  const float nx = type("NEXT", left, ny, 0, 2, rgb(kCream, 0.62f)) + std::round(14 * u);
  type(count, right - type_w(count, 0, 2), ny, 0, 2, most ? rgb(kGold) : rgb(0xffffff, 0.9f));
  const float ex = right - type_w("MAX", 0, 2) - std::round(14 * u);
  const int cells = std::max(1, live && !most ? p.power_need : 1);
  const float sw = (ex - nx) / static_cast<float>(cells);
  for (int i = 0; i < cells; ++i) {
    const float x0 = std::round(nx + sw * static_cast<float>(i)), x1 = std::round(nx + sw * static_cast<float>(i + 1));
    const bool have = most || (live && i < p.power_count);
    fill_rect(r_, {x0, ty, std::max(line, x1 - x0 - std::round(4 * u)), ch}, have ? rgb(kGold) : rgb(kCream, 0.12f));
  }
}

void Gadgets::draw_medal(const SDL_FRect &box, bool full) {
  const float u = u_;
  header(box, "MEDAL", full ? 46.0f : 42.0f);
  const PlayReading &p = play_;
  const float left = box.x + std::round(24 * u), right = box.x + box.w - std::round(24 * u);
  const SDL_FColor dim = rgb(kCream, 0.62f);
  // One size whatever the value, chosen so the largest (10000) fits beside what stands at the right of its line.
  const int nk = full ? 3 : 2;
  const float y0 = box.y + std::round((full ? 64 : 56) * u), nh = type_h(2, nk);
  const bool live = p.in_play && p.medal_value > 0;
  if (live)
    type(std::to_string(p.medal_value), left, y0, 2, nk, rgb(kGold));
  else
    waiting(box, y0, nk);
  // The chain's step, and the medals in the air (one let fall while none other is out ends the chain).
  const std::string step = std::to_string(p.medal_step + 1) + "/" + std::to_string(kMedalSteps);
  const float hh = std::round((full ? 46 : 42) * u);
  const float band = box.y + std::round((hh - type_h(0, 3)) / 2) + type_h(0, 3) - type_h(0, 2);
  if (!live) {
    // Out of play: the chain's place stays empty.
  } else if (full) {
    // The step at the right of the value's line, the medals in the air in the title band.
    const float line2 = y0 + nh - type_h(0, 2);
    const float line1 = line2 - type_h(0, 2) - std::round(6 * u);
    type(step, right - type_w(step, 0, 2), line1, 0, 2, rgb(0xffffff, 0.9f));
    type("STEP", right - type_w("STEP", 0, 2), line2, 0, 2, dim);
    if (p.medals_out) {
      const std::string out = std::to_string(p.medals_out) + " IN AIR";
      type(out, right - type_w(out, 0, 2), band, 0, 2, rgb(kGold));
    }
  } else {
    // The step in the title band; the medals in the air as a gold medal and their count at the value's right.
    type(step, right - type_w(step, 0, 2), band, 0, 2, rgb(0xffffff, 0.9f));
    if (p.medals_out) {
      const std::string n = std::to_string(p.medals_out);
      const float cy = y0 + nh / 2, mr = std::round(8 * u);
      const float nx = right - type_w(n, 0, 2);
      type(n, nx, cy - type_h(0, 2) / 2, 0, 2, rgb(kGold));
      fill_circle(r_, nx - std::round(8 * u) - mr, cy, mr, rgb(kGold));
      fill_circle(r_, nx - std::round(8 * u) - mr, cy, mr * 0.5f, rgb(kDeepNavy, 0.6f));
    }
  }
  // The chain: a pip for each step, those reached in gold, the next medal's ringed.
  const float py = y0 + nh + std::round((full ? 18 : 12) * u), ph = std::round((full ? 16 : 10) * u);
  const float pw = (right - left) / static_cast<float>(kMedalSteps), line = std::max(1.0f, std::round(u));
  for (int i = 0; i < kMedalSteps; ++i) {
    const float x0 = std::round(left + pw * static_cast<float>(i)), x1 = std::round(left + pw * static_cast<float>(i + 1));
    const SDL_FRect pip{x0 + line, py, x1 - x0 - 2 * line - std::round(2 * u), ph};
    if (live && i < p.medal_step) {
      fill_rect(r_, pip, rgb(kGold, 0.95f));
    } else if (live && i == p.medal_step) {
      fill_rect(r_, pip, rgb(kGold, 0.25f));
      outline(r_, pip, std::max(1.0f, std::round(2 * u)), rgb(kGold));
    } else {
      fill_rect(r_, pip, rgb(kCream, 0.12f));
    }
  }
}

// Pink Sweets' ships in stock: the number the game holds. Its own display has a picture for five at the most and shows
// two for six, so the number is written out, whatever it is. With six a ship lost is not taken from the stock (the table
// at 0x0C07EB68), which the title band says. Under it the hits toward the next 1UP (findings.md).
void Gadgets::draw_lives(const SDL_FRect &box, bool full) {
  const float u = u_;
  header(box, "SHIPS", full ? 46.0f : 42.0f);
  const PlayReading &p = play_;
  const float left = box.x + std::round(24 * u), right = box.x + box.w - std::round(24 * u);
  const int nk = full ? 3 : 2;
  const float y0 = box.y + std::round((full ? 60 : 52) * u), nh = type_h(2, nk);
  const bool live = p.in_play;
  constexpr int kDrawn = kEndlessShips;  // as many as 1UPs give
  const bool endless = live && p.lives == kEndlessShips;
  if (endless && full) band_right(box, "ENDLESS", full, rgb(kGold));
  float x = left;
  if (live)
    x = type(std::to_string(p.lives), left, y0, 2, nk, rgb(0xffffff));
  else
    waiting(box, y0, nk);
  // The ships themselves to the right: six places, those held in rose; more than six as a plus.
  const float sw = std::round((full ? 30 : 20) * u), step = std::round((full ? 38 : 25) * u), cy = y0 + nh / 2;
  float sx = right - step * static_cast<float>(kDrawn) + (step - sw);
  if (live && x + std::round(16 * u) <= sx)
    for (int i = 0; i < kDrawn; ++i, sx += step) {
      const SDL_FColor c = i < p.lives ? rgb(kPaleRose) : rgb(kCream, 0.16f);
      const float mx = sx + sw / 2, h = sw * 0.95f;
      // A body and swept wings.
      const SDL_Vertex v[7] = {{{mx, cy - h / 2}, c, {}},          {{mx - sw * 0.16f, cy + h / 2}, c, {}},
                               {{mx + sw * 0.16f, cy + h / 2}, c, {}}, {{mx, cy - h * 0.18f}, c, {}},
                               {{mx - sw / 2, cy + h * 0.34f}, c, {}}, {{mx + sw / 2, cy + h * 0.34f}, c, {}},
                               {{mx, cy + h * 0.2f}, c, {}}};
      const int at[9] = {0, 1, 2, 3, 4, 6, 3, 6, 5};
      SDL_RenderGeometry(r_, nullptr, v, 7, at, 9);
    }
  // The next 1UP.
  const float ty = y0 + nh + std::round((full ? 16 : 10) * u), bh = std::round((full ? 14 : 10) * u);
  const int need = kExtendHits, have = std::clamp(p.hits, 0, need);
  // Compact, the band has no room for the word: it stands here, where a 1UP would add no ship.
  type(endless && !full ? "ENDLESS" : "NEXT 1UP", left, ty, 0, 2, endless && !full ? rgb(kGold) : rgb(kCream, 0.62f));
  const std::string count = !live ? "--" : p.extend_next ? "READY" : full ? std::to_string(need - have) + " HITS" : std::to_string(need - have);
  type(count, right - type_w(count, 0, 2), ty, 0, 2, live && p.extend_next ? rgb(kGold) : rgb(0xffffff, 0.9f));
  const SDL_FRect b{left, ty + type_h(0, 2) + std::round(8 * u), right - left, bh};
  fill_rect(r_, b, rgb(kCream, 0.12f));
  if (live && have > 0)
    fill_rect(r_, {b.x, b.y, std::max(1.0f, std::round(b.w * static_cast<float>(have) / static_cast<float>(need))), b.h}, rgb(kGold));
}

// The drop order (findings.md, "What takes from the drop order"): what it gives next, large; who takes it (an item
// carrier shot down, or the last kill of a count, whose kills so far stand as pips); and what it gives after. Items from
// anything else never move it, so the panel neither claims nor follows them. Pink Sweets' 1UP, when the hits are there,
// comes instead of whatever is made next in the upper half: the panel then says both, the 1UP up there and the order's
// item lower down.
void Gadgets::draw_items(const SDL_FRect &box, bool full) {
  const float u = u_;
  header(box, "DROP ORDER", full ? 46.0f : 42.0f);
  const PlayReading &p = play_;
  const float left = box.x + std::round(24 * u), right = box.x + box.w - std::round(24 * u);
  const SDL_FColor dim = rgb(kCream, 0.62f);
  const float y0 = box.y + std::round((full ? 60 : 52) * u);
  const int nk = full ? 4 : 3;
  if (!p.in_play || p.next_codes.empty()) {
    waiting(box, y0, nk);
    return;
  }
  // Where the order stands, in the title band (Compact's band has room for the title alone). A place at or past the
  // order's end gives the first next (read_play wraps the codes the same way), so it is shown as the first.
  if (full && p.drop_length > 0) {
    const int at = p.drop_place >= 0 && p.drop_place < p.drop_length ? p.drop_place : 0;
    band_right(box, std::to_string(at + 1) + "/" + std::to_string(p.drop_length), full, rgb(0xffffff, 0.85f));
  }
  // What comes next, large, in its colour.
  const bool extend = p.extend_next && p.next_codes.size() > 1;
  const GadgetDrop next = gadget_drop(p.next_codes[0], p.medal_step);
  float x = type(gadget_item_name(next.kind), left, y0, 0, nk, rgb(item_colour(next.kind)));
  const float base = y0 + type_h(0, nk) - type_h(0, 2);
  const float ly = y0 + type_h(0, nk) + std::round((full ? 12 : 9) * u), lh = type_h(0, 2);
  if (extend) type("TOP HALF", right - type_w("TOP HALF", 0, 2), base, 0, 2, rgb(kGold));

  // The kills counted toward the next, as pips at the right: beside the item, or (under Pink Sweets' 1UP) on the line
  // below, wherever the words on that line leave them room. The last pip is the kill that takes from the order.
  float pips_x = right, pw = 0, pg = 0;
  if (p.kills_every > 0) {
    pw = std::round((p.kills_every > 5 ? (full ? 9 : 5) : (full ? 16 : 11)) * u);
    pg = std::round((p.kills_every > 5 ? (full ? 4 : 2) : (full ? 5 : 4)) * u);
    pips_x = right - (pw + pg) * static_cast<float>(p.kills_every) + pg;
  }
  const float clear = std::round(12 * u);
  float words_end = extend ? left : x;  // where the words on the pips' line end
  // A medal's worth beside it, where it has room before the pips.
  if (!extend && next.kind == kItemMedal && p.medal_value) {
    const std::string worth = std::to_string(p.medal_value);
    if (x + std::round(14 * u) + type_w(worth, 0, 2) + clear <= pips_x)
      words_end = type(worth, x + std::round(14 * u), base, 0, 2, rgb(0xffffff, 0.9f));
  }
  const float room = right - left;
  if (extend) {
    // Lower down the order's own.
    const GadgetDrop low = gadget_drop(p.next_codes[1], p.medal_step);
    const float lx = type("LOWER", left, ly, 0, 2, dim) + std::round(10 * u);
    words_end = type(gadget_item_name(low.kind), lx, ly, 0, 2, rgb(item_colour(low.kind)));
  } else {
    // In the panel's own words: an item carrier, or the last of the count of other kills.
    const std::string nth = std::to_string(p.kills_every) + "TH KILL";
    std::vector<std::string> says;
    if (p.kills_every == 0)
      says = {"ITEM CARRIER", "CARRIER"};
    else if (p.every_kill)
      says = {"CARRIER OR ANY KILL", "ANY KILL"};
    else
      says = {"CARRIER OR " + nth, "CARRIER/" + nth, "CARRIER/KILL " + std::to_string(p.kills_every), nth};
    for (const std::string &s : says)
      if (type_w(s, 0, 2) <= room || &s == &says.back()) {
        type(s, left, ly, 0, 2, dim);
        break;
      }
  }
  if (p.kills_every > 0 && words_end + clear <= pips_x) {
    const float ph = std::round(lh * 0.75f);
    const float py = (extend ? ly : base) + std::round((lh - ph) / 2);
    for (int i = 0; i < p.kills_every; ++i) {
      const SDL_FRect pip{pips_x + (pw + pg) * static_cast<float>(i), py, pw, ph};
      if (p.every_kill || i < p.kills)
        fill_rect(r_, pip, rgb(kGold, 0.95f));
      else if (i == p.kills_every - 1)
        outline(r_, pip, std::max(1.0f, std::round(2 * u)), rgb(kGold, 0.8f));
      else
        fill_rect(r_, pip, rgb(kCream, 0.16f));
    }
  }

  // After it, in order, as chips.
  const float cy = ly + lh + std::round((full ? 12 : 9) * u), ch = std::round((full ? 32 : 24) * u);
  x = type("THEN", left, cy + std::round((ch - type_h(0, 2)) / 2), 0, 2, dim) + std::round(14 * u);
  const float pad = std::round((full ? 10 : 7) * u), gap = std::round((full ? 8 : 6) * u);
  for (size_t i = extend ? 2 : 1; i < p.next_codes.size(); ++i) {
    const GadgetDrop d = gadget_drop(p.next_codes[i], p.medal_step);
    const char *name = gadget_item_name(d.kind);
    const float cw = type_w(name, 0, 2) + 2 * pad;
    if (x + cw > right) break;
    const SDL_FRect chip{x, cy, cw, ch};
    fill_rounded(r_, chip, std::round(5 * u), rgb(item_colour(d.kind), 0.22f));
    stroke_rounded(r_, chip, std::round(5 * u), std::max(1.0f, std::round(1.5f * u)), rgb(item_colour(d.kind), 0.8f));
    type(name, x + pad, cy + std::round((ch - type_h(0, 2)) / 2), 0, 2, rgb(0xffffff, 0.92f));
    x += cw + gap;
  }
}

void Gadgets::draw_bombs(const SDL_FRect &box, bool full) {
  const float u = u_;
  header(box, "BOMBS", full ? 46.0f : 42.0f);
  const PlayReading &p = play_;
  const float left = box.x + std::round(24 * u), right = box.x + box.w - std::round(24 * u);
  const SDL_FColor dim = rgb(kCream, 0.62f);
  const float y0 = box.y + std::round((full ? 64 : 56) * u);
  const bool live = p.in_play;
  // The whole bombs: four places, those held filled.
  const float r = std::round((full ? 17 : 12) * u), step = std::round((full ? 50 : 34) * u);
  const float cy = y0 + r + std::round(2 * u);
  for (int i = 0; i < kMaxBombs; ++i) {
    const float cx = left + r + step * static_cast<float>(i);
    const bool held = live && i < p.bombs;
    const float w = std::max(1.5f, 2 * u);
    // The fuse, up and to the right, with its spark when held.
    thick_line(r_, cx + r * 0.55f, cy - r * 0.55f, cx + r * 1.0f, cy - r * 1.05f, w, rgb(kCream, held ? 0.9f : 0.25f));
    if (held) {
      fill_circle(r_, cx, cy, r, rgb(kCrimson));
      fill_circle(r_, cx - r * 0.3f, cy - r * 0.3f, r * 0.32f, rgb(0xffffff, 0.35f));
      fill_circle(r_, cx + r * 1.05f, cy - r * 1.1f, std::max(2.0f, r * 0.2f), rgb(kGold));
    } else {
      fill_circle(r_, cx, cy, r, rgb(0x000000, 0.35f));
      stroke_arc(r_, cx, cy, r, w, 0, 6.2832f, rgb(kCream, 0.28f));
    }
  }
  // The pieces toward the next bomb, as a count and a bar of 40.
  const std::string count = live ? std::to_string(p.pieces) + "/" + std::to_string(kPiecesForBomb) : "--/--";
  if (full) {
    const float line2 = cy + r - type_h(0, 2);
    const float line1 = line2 - type_h(0, 2) - std::round(8 * u);
    type(count, right - type_w(count, 0, 2), line1, 0, 2, rgb(0xffffff, 0.9f));
    type("PIECES", right - type_w("PIECES", 0, 2), line2, 0, 2, dim);
  } else {
    type(count, right - type_w(count, 0, 2), cy - type_h(0, 2) / 2, 0, 2, rgb(0xffffff, 0.9f));
  }
  const float by = cy + r + std::round((full ? 18 : 12) * u), bh = std::round((full ? 18 : 12) * u);
  const float sw = (right - left) / static_cast<float>(kPiecesForBomb);
  for (int i = 0; i < kPiecesForBomb; ++i) {
    const float x0 = std::round(left + sw * static_cast<float>(i)), x1 = std::round(left + sw * static_cast<float>(i + 1));
    const bool have = live && i < p.pieces;
    // A little gap every ten, so the count reads without counting.
    const float gap = std::max(1.0f, std::round((i % 10 == 9 ? 4.0f : 2.0f) * u));
    fill_rect(r_, {x0, by, std::max(1.0f, x1 - x0 - gap), bh}, have ? rgb(kTealLight) : rgb(kCream, 0.12f));
  }
}

// Pink Sweets' ship: the shield's charge, which grows while the shot is let go and goes with a full one's release, and
// which of the four speeds it flies at.
void Gadgets::draw_shield(const SDL_FRect &box, bool full) {
  const float u = u_;
  header(box, "SHIELD", full ? 46.0f : 42.0f);
  const PlayReading &p = play_;
  const float left = box.x + std::round(24 * u), right = box.x + box.w - std::round(24 * u);
  const SDL_FColor dim = rgb(kCream, 0.62f);
  const float rim = std::max(1.0f, std::round(2 * u));
  const bool live = p.in_play, ready = live && p.charge >= kFullCharge;
  if (live)
    band_right(box, ready ? "READY" : std::to_string(p.charge * 100 / kFullCharge) + "%", full,
               ready ? rgb(kGold) : rgb(0xffffff, 0.9f));
  const SDL_FRect g{left, box.y + std::round((full ? 62 : 54) * u), right - left, std::round((full ? 34 : 24) * u)};
  fill_rect(r_, g, rgb(0x000000, 0.45f));
  if (live && p.charge > 0) {
    const float w = std::max(1.0f, std::round((g.w - 2 * rim) * static_cast<float>(p.charge) / kFullCharge));
    fill_gradient_v(r_, {g.x + rim, g.y + rim, w, g.h - 2 * rim}, rgb(ready ? kGold : kTealLight), rgb(ready ? 0xb8862e : kTealDark));
    fill_rect(r_, {g.x + rim, g.y + rim, w, std::max(1.0f, std::round((g.h - 2 * rim) * 0.28f))}, rgb(0xffffff, 0.25f));
  }
  outline(r_, g, rim, rgb(kCream, 0.34f));
  // The speed: a chevron for each of the four, those it has filled, pointing where the next change takes it.
  const float y1 = g.y + g.h + std::round((full ? 22 : 14) * u), h = std::round((full ? 34 : 22) * u);
  const float cy = y1 + h / 2;
  const float x = type("SPEED", left, cy - type_h(0, 2) / 2, 0, 2, dim) + std::round((full ? 22 : 14) * u);
  // The share of the chosen ship's own speed: the game's table at 0x0C108336 (0xC0, 0x100, 0x180, 0x200 of 256).
  static const char *const kShare[4] = {"75%", "100%", "150%", "200%"};
  const std::string share = live ? kShare[p.ship_speed] : "--";
  type(share, right - type_w(share, 0, full ? 3 : 2), cy - type_h(0, full ? 3 : 2) / 2, 0, full ? 3 : 2, rgb(0xffffff, live ? 0.95f : 0.45f));
  const float cw = std::round((full ? 22 : 12) * u), step = std::round((full ? 32 : 17) * u);
  for (int i = 0; i < 4; ++i) {
    const float x0 = x + step * static_cast<float>(i);
    const bool on = live && i <= p.ship_speed;
    const SDL_FColor c = on ? rgb(i < 2 ? kTealLight : i == 2 ? kGold : kCrimson) : rgb(kCream, 0.18f);
    const float a = !live || p.speeds_up ? x0 : x0 + cw, b = !live || p.speeds_up ? x0 + cw : x0;
    const float w = std::max(2.0f, std::round((full ? 7 : 5) * u));
    thick_line(r_, a, y1 + w / 2, b, cy, w, c);
    thick_line(r_, b, cy, a, y1 + h - w / 2, w, c);
  }
}

}  // namespace rg
