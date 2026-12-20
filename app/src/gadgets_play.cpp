// The play gadgets (gadgets.h): rank, medal, items and bombs, read from the game's own memory at the addresses in
// gadgets.cpp's table (docs/notes/findings.md, "Rank, medals, items and bombs"), and drawn in the gadgets' style.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "art.h"
#include "draw.h"
#include "gadgets.h"
#include "machine.h"
#include "text.h"

namespace rg {

using namespace palette;

namespace {

// Player 1's states in a credit (the top byte of its block's first long): on, hit, coming back.
constexpr uint8_t kStateOn = 0xDC, kStateHit = 0xE0, kStateBack = 0xA0;
constexpr int kMedalSteps = 19;  // steps 0 to 18
constexpr int kMaxBombs = 4, kPiecesForBomb = 40;
constexpr int kItemMedal = 3;

class Ram {
 public:
  explicit Ram(const ibara::Machine &m) : ram_(m.work_ram()) {}
  bool has(uint32_t a, uint32_t n) const {
    return a >= ibara::Machine::kWorkRamBase && a - ibara::Machine::kWorkRamBase + n <= ram_.size();
  }
  uint32_t u8(uint32_t a) const { return has(a, 1) ? ram_[a - ibara::Machine::kWorkRamBase] : 0; }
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

const char *gadget_item_name(int kind) {
  // What each kind does when taken (the pickup handlers from 0x0C06D0B0, findings.md).
  static const char *const names[8] = {"POWER", "OPTION", "PIECE", "MEDAL", "LEVEL", "BOMB", "1UP", "BONUS"};
  return kind >= 0 && kind < 8 ? names[kind] : "?";
}

PlayReading read_play(const ibara::Machine &m, const GadgetMemory *mem) {
  PlayReading p;
  if (!mem || !mem->plays()) return p;
  const Ram ram(m);
  p.known = true;
  const uint32_t state = ram.u8(mem->player);
  p.in_play = state == kStateOn || state == kStateHit || state == kStateBack;
  p.rank_raw = ram.u32(mem->rank);
  p.rank = rank_shown(p.rank_raw);
  p.lives = static_cast<int>(ram.u8(mem->player + 0x253));
  p.bombs = static_cast<int>(ram.u8(mem->player + 0x256));
  p.pieces = static_cast<int>(ram.u8(mem->player + 0x257));
  p.score = ram.u32(mem->player + 0x270);
  p.medal_step = std::min(static_cast<int>(ram.u8(mem->medal_step)), kMedalSteps - 1);
  // The medal's steps: the table of item kind 3, 16 bytes a step, the score at +4.
  const uint32_t steps = ram.u32(mem->item_scores + 8 * kItemMedal);
  const uint32_t at = steps + 16 * static_cast<uint32_t>(p.medal_step) + 4;
  p.medal_value = ram.has(at, 4) ? ram.u32(at) : 0;
  p.items_out.assign(GadgetMemory::kItemSlots, -1);
  p.items_sub.assign(GadgetMemory::kItemSlots, 0);
  for (uint32_t i = 0; i < GadgetMemory::kItemSlots; ++i) {
    const uint32_t a = mem->item_pool + i * GadgetMemory::kItemSize;
    const uint32_t flags = ram.u32(a), kind = ram.u32(a + 4);
    // In the air: flags 0xD....... (0xC....... is one being taken, 0 a free slot); kinds 11 and up are taken ones.
    if ((flags >> 28) == 0xD && kind < 8) {
      p.items_out[i] = static_cast<int>(kind);
      p.items_sub[i] = static_cast<int>(ram.u32(a + 8));
      p.medals_out += kind == kItemMedal;
    }
  }
  p.stage = static_cast<int>(ram.u8(mem->stage));
  p.drop_place = static_cast<int>(ram.u8(mem->drop_place + static_cast<uint32_t>(p.stage)));
  // The order, to its 0xFF; at the end the game starts it again from the first.
  std::vector<uint8_t> order;
  for (uint32_t i = 0; i < 64; ++i) {
    const uint32_t c = ram.u8(mem->drop_order + i);
    if (c == 0xFF) break;
    order.push_back(static_cast<uint8_t>(c));
  }
  if (!order.empty()) {
    size_t i = static_cast<size_t>(p.drop_place);
    for (int k = 0; k < 6; ++k, ++i) {
      if (i >= order.size()) i = 0;
      p.next_codes.push_back(order[i]);
    }
  }
  return p;
}

void RankHistory::add(int rank, bool life_lost) {
  ++frames_;
  if (points_.empty() || in_last_ >= per_) {
    if (static_cast<int>(points_.size()) >= kPoints) {
      // Full: two points become one, each holding twice the frames.
      std::vector<Point> half;
      for (size_t i = 0; i + 1 < points_.size(); i += 2)
        half.push_back({std::min(points_[i].lo, points_[i + 1].lo), std::max(points_[i].hi, points_[i + 1].hi),
                        points_[i].life_lost || points_[i + 1].life_lost});
      points_ = std::move(half);
      per_ *= 2;
    }
    points_.push_back({rank, rank, life_lost});
    in_last_ = 1;
    return;
  }
  Point &p = points_.back();
  p.lo = std::min(p.lo, rank);
  p.hi = std::max(p.hi, rank);
  p.life_lost = p.life_lost || life_lost;
  ++in_last_;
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

void Gadgets::draw_rank(const SDL_FRect &box, bool full) {
  const float u = u_;
  header(box, "RANK", full ? 46.0f : 42.0f);
  const PlayReading &p = play_;
  const float left = box.x + std::round(24 * u), right = box.x + box.w - std::round(24 * u);
  const SDL_FColor dim = rgb(kCream, 0.62f);
  const int nk = full ? 4 : 3;
  const float y0 = box.y + std::round((full ? 64 : 56) * u), nh = type_h(2, nk);
  const bool live = p.in_play || !history_.points().empty();
  if (live) {
    // Five figures at most (65536): smaller when they would not fit the line, on the same foot.
    const std::string num = std::to_string(p.rank);
    const int k = fit_k(num, 2, nk, right - left);
    type(num, left, y0 + nh - type_h(2, k), 2, k, rgb(0xffffff));
  } else {
    waiting(box, y0, nk);
  }
  // The value as the game holds it (lower is harder), small, at the right of the title band.
  {
    const float hh = std::round((full ? 46 : 42) * u);
    const std::string raw = live ? hex6(p.rank_raw) : "------";
    const float ty = box.y + std::round((hh - type_h(0, 3)) / 2) + type_h(0, 3) - type_h(0, 2);
    type(raw, right - type_w(raw, 0, 2), ty, 0, 2, rgb(kCream, 0.75f));
  }
  // The credit so far: a bar for each point from its lowest to its highest, the lives lost marked in crimson.
  const SDL_FRect g{left, y0 + nh + std::round((full ? 18 : 12) * u), right - left, std::round((full ? 100 : 46) * u)};
  fill_rect(r_, g, rgb(0x000000, 0.38f));
  const float line = std::max(1.0f, std::round(u));
  fill_rect(r_, {g.x, g.y + g.h - line, g.w, line}, rgb(kCream, 0.22f));
  const auto &pts = history_.points();
  int lo = 0, hi = 0;
  if (!pts.empty()) {
    lo = pts[0].lo;
    hi = pts[0].hi;
    for (const RankHistory::Point &q : pts) {
      lo = std::min(lo, q.lo);
      hi = std::max(hi, q.hi);
    }
    // Some room above and below, and never a span so small that the game's own steps look like cliffs.
    const int span = std::max(hi - lo, 24);
    const int mid = (hi + lo) / 2;
    const int top = mid + span / 2 + span / 8, bottom = mid - span / 2 - span / 8;
    const float bw = g.w / static_cast<float>(RankHistory::kPoints);
    auto y_of = [&](int v) {
      return g.y + g.h - (g.h - 2 * line) * static_cast<float>(v - bottom) / static_cast<float>(top - bottom) - line;
    };
    for (size_t i = 0; i < pts.size(); ++i) {
      const float bx = std::round(g.x + bw * static_cast<float>(i));
      const float bwi = std::max(1.0f, std::round(g.x + bw * static_cast<float>(i + 1)) - bx);
      if (pts[i].life_lost) {
        const float mw = std::max(3 * line, bwi);
        fill_rect(r_, {std::round(bx + (bwi - mw) / 2), g.y, mw, g.h}, rgb(kCrimson, 0.6f));
        fill_rect(r_, {std::round(bx + (bwi - mw) / 2) - 2 * line, g.y, mw + 4 * line, 4 * line}, rgb(kCrimson));
      }
      const float y_hi = std::round(y_of(pts[i].hi)), y_lo = std::round(y_of(pts[i].lo));
      // Filled under the line, lighter, so the shape reads at a glance.
      fill_rect(r_, {bx, y_hi, bwi, g.y + g.h - y_hi}, rgb(kPaleRose, 0.16f));
      fill_rect(r_, {bx, y_hi, bwi, std::max(2 * line, y_lo - y_hi + line)}, rgb(kPaleRose, 0.9f));
    }
    // Now: a gold mark at the newest point.
    const size_t n = pts.size() - 1;
    const float nx = std::round(g.x + bw * static_cast<float>(n));
    fill_rect(r_, {nx - line, std::round(y_of(pts[n].hi)) - 2 * line, std::max(3.0f, std::round(bw)) + 2 * line,
                   5 * line},
              rgb(kGold));
  }
  // Under it: how long the credit has run, and the highest rank in it.
  const float ly = g.y + g.h + std::round((full ? 12 : 10) * u);
  const int secs = history_.frames() / 60;
  char t[32];
  std::snprintf(t, sizeof t, "%d:%02d", secs / 60, secs % 60);
  const float e = type("TIME", left, ly, 0, 2, dim);
  type(pts.empty() ? "-:--" : t, e + std::round(10 * u), ly, 0, 2, rgb(0xffffff, 0.9f));
  if (full && !pts.empty()) {
    const std::string peak = std::to_string(hi);
    const float rx = right - type_w(peak, 0, 2);
    type(peak, rx, ly, 0, 2, rgb(0xffffff, 0.9f));
    type("PEAK", rx - std::round(10 * u) - type_w("PEAK", 0, 2), ly, 0, 2, dim);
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

void Gadgets::draw_items(const SDL_FRect &box, bool full) {
  const float u = u_;
  header(box, "NEXT DROP", full ? 46.0f : 42.0f);
  const PlayReading &p = play_;
  const float left = box.x + std::round(24 * u), right = box.x + box.w - std::round(24 * u);
  const SDL_FColor dim = rgb(kCream, 0.62f);
  const float y0 = box.y + std::round((full ? 66 : 56) * u);
  const int nk = full ? 4 : 3;
  if (!p.in_play || p.next_codes.empty()) {
    waiting(box, y0, nk);
    return;
  }
  // The next carrier's drop, large, in its colour; a medal's worth beside it.
  const GadgetDrop next = gadget_drop(p.next_codes[0], p.medal_step);
  float x = type(gadget_item_name(next.kind), left, y0, 0, nk, rgb(item_colour(next.kind)));
  const float base = y0 + type_h(0, nk) - type_h(0, 2);
  if (next.kind == kItemMedal && p.medal_value) type(std::to_string(p.medal_value), x + std::round(14 * u), base, 0, 2, rgb(0xffffff, 0.9f));
  if (full) {
    const std::string place = "#" + std::to_string(p.drop_place + 1);
    type(place, right - type_w(place, 0, 2), base, 0, 2, dim);
  }
  // After it, in order, as chips.
  const float cy = y0 + type_h(0, nk) + std::round((full ? 22 : 12) * u), ch = std::round((full ? 34 : 26) * u);
  x = type("THEN", left, cy + std::round((ch - type_h(0, 2)) / 2), 0, 2, dim) + std::round(14 * u);
  const float pad = std::round((full ? 10 : 7) * u), gap = std::round((full ? 8 : 6) * u);
  for (size_t i = 1; i < p.next_codes.size(); ++i) {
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

}  // namespace rg
