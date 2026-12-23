// The gadgets as tiles (gadgets.h, GadgetPlan::tiles): on an upright screen the room above and below the game is wide
// and low, and the panels made for the side of a wide screen stand in it as a thin strip at a scale where their words
// drop to the game's letters at their own size. The tiles are made for that room: as tall as it, narrower, what a
// panel says on one line set over two or three, so that they stand larger and their words stay twice the letters'
// size and more. Those that matter most in play are wider (kTileMainW in gadgets.cpp). They read what the panels read
// and say the same; where a line has no room for a word beside a value, the value stays.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "art.h"
#include "draw.h"
#include "gadgets.h"
#include "text.h"

namespace rg {

using namespace palette;

namespace {

constexpr float kHeader = 46;  // the title band, as Full's
constexpr float kPad = 16;     // the words' room from a tile's sides
constexpr float kTop = 58;     // the first line under the title band
constexpr float kFoot = 16;    // the room under the last
constexpr int kMedalSteps = 19, kMaxBombs = 4, kPiecesForBomb = 40;
constexpr int kItemMedal = 3;
constexpr uint32_t kBehind = 0xff8a9a;  // the light crimson that reads on the panel

// Where a tile's lines run: from its first under the title band to its foot. A tile stands taller than it was made where
// the band is deeper; one with a graph gives the graph the height, the others keep their lines together in the middle.
struct Rows {
  float top, foot;
};
constexpr float kMadeH = 200;  // the height a tile is made for (gadgets.cpp, kTileH)
Rows rows_of(const SDL_FRect &box, float u, bool graph) {
  const float slack = graph ? 0 : std::max(0.0f, std::round((box.h - std::round(kMadeH * u)) / 2));
  return {box.y + std::round(kTop * u) + slack, box.y + box.h - std::round(kFoot * u) - slack};
}

void outline(SDL_Renderer *r, const SDL_FRect &rect, float w, SDL_FColor c) {
  fill_rect(r, {rect.x, rect.y, rect.w, w}, c);
  fill_rect(r, {rect.x, rect.y + rect.h - w, rect.w, w}, c);
  fill_rect(r, {rect.x, rect.y + w, w, rect.h - 2 * w}, c);
  fill_rect(r, {rect.x + rect.w - w, rect.y + w, w, rect.h - 2 * w}, c);
}

SDL_FColor mix(uint32_t a, uint32_t b, float t) {
  const SDL_FColor x = rgb(a), y = rgb(b);
  return SDL_FColor{x.r + (y.r - x.r) * t, x.g + (y.g - x.g) * t, x.b + (y.b - x.b) * t, 1.0f};
}

}  // namespace

float Gadgets::tile_line_h(const SDL_FRect &box, std::string_view label, std::string_view widest) const {
  const float room = box.w - 2 * std::round(kPad * u_);
  const bool beside = label.empty() || type_w(label, 0, 2) + std::round(12 * u_) + type_w(widest, 0, 2) <= room;
  return beside ? type_h(0, 2) : 2 * type_h(0, 2) + std::round(4 * u_);
}

float Gadgets::tile_line(const SDL_FRect &box, float top, std::string_view label, std::string_view value, SDL_FColor c,
                         std::string_view widest) {
  const float left = box.x + std::round(kPad * u_), right = box.x + box.w - std::round(kPad * u_);
  const float h = tile_line_h(box, label, widest.empty() ? value : widest);
  if (!label.empty()) type(label, left, top, 0, 2, rgb(kCream, 0.62f));
  type(value, right - type_w(value, 0, 2), top + h - type_h(0, 2), 0, 2, c);
  return top + h;
}

void Gadgets::tile_speed(const SDL_FRect &box, uint64_t now_ns) {
  const float u = u_;
  header(box, "SPEED", kHeader);
  const bool known = mem_ != nullptr;
  const int pct = std::clamp(speed_.percent(), 0, 100);
  const bool slow = known && pct < 100;
  const double pace = speed_.pace(now_ns);
  char pace_text[16];
  if (pace > 0)
    std::snprintf(pace_text, sizeof pace_text, "%.2f", pace);
  else
    std::snprintf(pace_text, sizeof pace_text, "--.--");
  const std::string num = known ? std::to_string(pct) : "--";
  const float left = box.x + std::round(kPad * u), right = box.x + box.w - std::round(kPad * u);
  const Rows at = rows_of(box, u, true);
  const float y0 = at.top, foot = at.foot;
  // The speed in the game's numerals, as large as the tile holds it with its %.
  int k = 3;
  auto wide = [&](int kk) { return type_w(num, 2, kk) + std::round(6 * u) + type_w("%", 0, kk); };
  while (k > 1 && wide(k) > right - left) --k;
  const float nh = type_h(2, k);
  const float x = type(num, left, y0, 2, k, rgb(0xffffff));
  type("%", x + std::round(6 * u), y0 + nh - type_h(0, k), 0, k, slow ? rgb(0xff8a9a) : rgb(kGold));
  // The pace by the clock at the foot, its word on a line of its own above it where the two have no room side by side;
  // the history between.
  // (Its widest: fast-forward's three times the board's rate.)
  constexpr std::string_view kWidest = "180.06";
  const float ly = foot - tile_line_h(box, "PACE", kWidest);
  const float gy = y0 + nh + std::round(10 * u);
  speed_graph({left, gy, right - left, std::max(std::round(12 * u), ly - std::round(10 * u) - gy)});
  tile_line(box, ly, "PACE", pace_text, rgb(0xffffff), kWidest);
}

void Gadgets::tile_button(const SDL_FRect &box, float u, int rows, int p, int b, float &x, float &y, float &radius) {
  // A row for each player, in the middle of the room under the title band; the four buttons two by two at its right.
  // Larger while one plays.
  const float k = rows == 1 ? 1.2f : 1.0f;
  const float row_h = std::round(64 * u * k);
  const float room = box.h - std::round((kHeader + 8) * u);
  const float top = box.y + std::round(kHeader * u) + std::round((room - row_h * static_cast<float>(rows)) / 2);
  const float cy = std::round(top + row_h * (static_cast<float>(p) + 0.5f));
  radius = std::round(13 * u * k);
  const float col = std::round(32 * u * k), row = std::round(30 * u * k);
  const float x1 = box.x + box.w - std::round(kPad * u) - radius;
  x = b % 2 ? x1 : x1 - col;
  y = b < 2 ? cy - std::round(row / 2) : cy + std::round(row / 2);
}

void Gadgets::tile_inputs(const SDL_FRect &box) {
  const float u = u_;
  header(box, "INPUT", kHeader);
  const int rows = two_ ? 2 : 1;
  struct Btn {
    const char *l;
    uint32_t c;
  };
  const Btn btns[4] = {{"A", kCrimson}, {"B", 0xc08a2e}, {"C", kTealDark}, {"D", kViolet}};
  for (int p = 0; p < rows; ++p) {
    const uint8_t port = ports_[p == 0 ? 1 : 2];
    auto down = [&](int bit) { return !(port & (1u << bit)); };
    float bx = 0, by = 0, br = 0, lx = 0, ly = 0;
    tile_button(box, u, rows, p, 0, bx, by, br);
    tile_button(box, u, rows, p, 2, lx, ly, br);
    const float cy = std::round((by + ly) / 2);
    if (p) fill_rect(r_, {box.x + std::round(16 * u), cy - std::round(32 * u), box.w - std::round(32 * u), 1}, rgb(kCream, 0.10f));
    type(p == 0 ? "1P" : "2P", box.x + std::round(kPad * u), cy - type_h(0, 2) / 2, 0, 2, rgb(kCream, 0.9f));
    // The stick: a gate, and the knob leaning where it is pushed, between the label and the buttons.
    const float sr = std::round((rows == 1 ? 26 : 24) * u), scx = bx - br - std::round(12 * u) - sr;
    fill_circle(r_, scx, cy, sr, rgb(0x000000, 0.45f));
    stroke_arc(r_, scx, cy, sr, std::max(1.5f, 2 * u), 0, 6.2832f, rgb(kCream, 0.30f));
    const int dx = (down(3) ? 1 : 0) - (down(2) ? 1 : 0), dy = (down(1) ? 1 : 0) - (down(0) ? 1 : 0);
    const bool moved = dx || dy;
    const float reach = sr * 0.58f * (dx && dy ? 0.7071f : 1.0f);
    const float kx = scx + static_cast<float>(dx) * reach, ky = cy + static_cast<float>(dy) * reach;
    if (moved) thick_line(r_, scx, cy, kx, ky, std::max(2.0f, 5 * u), rgb(kGold, 0.7f));
    fill_circle(r_, kx, ky, sr * 0.38f, moved ? rgb(kGold) : rgb(kCream, 0.35f));
    for (int b = 0; b < 4; ++b) {
      const bool on = down(4 + b);
      float x = 0, y = 0, r = 0;
      tile_button(box, u, rows, p, b, x, y, r);
      fill_circle(r_, x, y, r, rgb(btns[b].c, on ? 1.0f : 0.20f));
      if (!on) stroke_arc(r_, x, y, r, std::max(1.0f, 1.5f * u), 0, 6.2832f, rgb(btns[b].c, 0.75f));
      // The letter at the size the button holds.
      const int bk = type_h(0, 2) <= 1.6f * r ? 2 : 1;
      type(btns[b].l, x - type_w(btns[b].l, 0, bk) / 2 + std::round(u), y - type_h(0, bk) / 2, 0, bk,
           on ? rgb(0xffffff) : rgb(kCream, 0.45f));
    }
  }
}

void Gadgets::tile_rank(const SDL_FRect &box) {
  const float u = u_;
  header(box, "RANK", kHeader);
  const PlayReading &p = play_;
  const float left = box.x + std::round(kPad * u), right = box.x + box.w - std::round(kPad * u);
  const Rows at = rows_of(box, u, true);
  const float y0 = at.top, foot = at.foot;
  const float line = std::max(1.0f, std::round(u));
  const auto &pts = history_.points();
  const bool live = p.rank_top > 0 && (p.in_play || !pts.empty());
  const float v = live ? rank_fill(p.rank_raw, p.rank_top) : 0.0f;
  auto colour = [&](float t) { return t < 0.5f ? mix(kTealLight, kGold, t * 2) : mix(kGold, kCrimson, t * 2 - 1); };
  // The gauge, as the panel's.
  const SDL_FRect g{left, y0, right - left, std::round(38 * u)};
  fill_rect(r_, g, rgb(0x000000, 0.45f));
  const float rim = std::max(1.0f, std::round(2 * u));
  const SDL_FRect in{g.x + rim, g.y + rim, g.w - 2 * rim, g.h - 2 * rim};
  rank_gauge_ = in;
  if (v > 0) {
    SDL_FColor c = colour(v);
    if (v >= 1 && (counter_ & 8)) c = mix(kCrimson, 0xffffff, 0.45f);
    const float w = in.w * v, whole = std::floor(w);
    auto column = [&](float x, float cw, float a) {
      fill_gradient_v(r_, {x, in.y, cw, in.h}, {c.r, c.g, c.b, a}, {c.r * 0.72f, c.g * 0.72f, c.b * 0.72f, a});
      fill_rect(r_, {x, in.y, cw, std::max(1.0f, std::round(in.h * 0.28f))}, rgb(0xffffff, 0.26f * a));
    };
    if (whole > 0) column(in.x, whole, 1);
    if (w > whole) column(in.x + whole, 1, w - whole);
  }
  for (int i = 1; i < 4; ++i)
    fill_rect(r_, {std::round(in.x + in.w * static_cast<float>(i) / 4), in.y + in.h - std::round(in.h * 0.25f), line,
                   std::round(in.h * 0.25f)},
              rgb(kCream, 0.4f));
  if (live && p.rank_ceiling < p.rank_top)
    fill_rect(r_, {std::round(in.x + in.w * rank_fill(p.rank_ceiling, p.rank_top)), in.y, 2 * line, in.h}, rgb(kCream, 0.85f));
  outline(r_, g, rim, rgb(kCream, 0.34f));
  // Its share and the value as the game holds it on one line under it, the credit's time on the graph's line.
  const float ly = g.y + g.h + std::round(10 * u);
  const bool most = live && v >= 1;
  const std::string share = !live ? "--" : most ? "MAX" : std::to_string(static_cast<int>(v * 100)) + "%";
  type(share, left, ly, 0, 2, most ? rgb(kGold) : rgb(0xffffff, 0.95f));
  char hex[16];
  std::snprintf(hex, sizeof hex, "%06X", live ? p.rank_raw & 0xFFFFFFu : 0u);
  const std::string raw = live ? hex : "------";
  // (Shown or not by the widest share, so that it does not come and go.)
  if (type_w("100%", 0, 2) + std::round(12 * u) + type_w("DDDDDD", 0, 2) <= right - left)
    type(raw, right - type_w(raw, 0, 2), ly, 0, 2, rgb(kCream, 0.62f));
  const float gy = ly + type_h(0, 2) + std::round(10 * u);
  rank_graph({left, gy, right - left, std::max(std::round(16 * u), foot - gy)});
}

void Gadgets::tile_power(const SDL_FRect &box) {
  const float u = u_;
  header(box, "SHOT POWER", kHeader);
  const PlayReading &p = play_;
  const float left = box.x + std::round(kPad * u), right = box.x + box.w - std::round(kPad * u);
  const Rows at = rows_of(box, u, false);
  const float y0 = at.top, foot = at.foot;
  const bool live = p.in_play, most = live && p.power >= kMaxPower;
  // The level large, the items toward the next at its right.
  const std::string level = live ? "LV " + std::to_string(p.power) : "LV -";
  type(level, left, y0, 0, 3, rgb(0xffffff, live ? 0.95f : 0.45f));
  const std::string count = !live ? "-/-" : most ? "MAX" : std::to_string(p.power_count) + "/" + std::to_string(p.power_need);
  type(count, right - type_w(count, 0, 2), y0 + type_h(0, 3) - type_h(0, 2), 0, 2, most ? rgb(kGold) : rgb(0xffffff, 0.9f));
  // The items toward the next level: a cell for each, at the foot; the six levels as bars between.
  const float ch = std::round(16 * u), cy = foot - ch;
  const int cells = std::max(1, live && !most ? p.power_need : 1);
  const float cw = (right - left + std::round(4 * u)) / static_cast<float>(cells);
  for (int i = 0; i < cells; ++i) {
    const float x0 = std::round(left + cw * static_cast<float>(i)), x1 = std::round(left + cw * static_cast<float>(i + 1));
    const bool have = most || (live && i < p.power_count);
    fill_rect(r_, {x0, cy, std::max(1.0f, x1 - x0 - std::round(4 * u)), ch}, have ? rgb(kGold) : rgb(kCream, 0.12f));
  }
  const float by = y0 + type_h(0, 3) + std::round(12 * u), bh = std::max(std::round(12 * u), cy - std::round(12 * u) - by);
  const float gap = std::round(8 * u), bw = (right - left + gap) / static_cast<float>(kMaxPower);
  for (int i = 0; i < kMaxPower; ++i) {
    const float x0 = std::round(left + bw * static_cast<float>(i)), x1 = std::round(left + bw * static_cast<float>(i + 1) - gap);
    const float h = std::round(bh * (0.45f + 0.11f * static_cast<float>(i)));
    const SDL_FRect b{x0, by + bh - h, x1 - x0, h};
    if (live && i < p.power) {
      fill_gradient_v(r_, b, rgb(kPaleRose), rgb(kCrimson));
    } else {
      fill_rect(r_, b, rgb(kCream, 0.12f));
      if (live && i == p.power) outline(r_, b, std::max(1.0f, std::round(2 * u)), rgb(kPaleRose, 0.9f));
    }
  }
}

void Gadgets::tile_medal(const SDL_FRect &box) {
  const float u = u_;
  header(box, "MEDAL", kHeader);
  const PlayReading &p = play_;
  const float left = box.x + std::round(kPad * u), right = box.x + box.w - std::round(kPad * u);
  const Rows at = rows_of(box, u, false);
  const float y0 = at.top, foot = at.foot;
  const bool live = p.in_play && p.medal_value > 0;
  // The next medal's worth, one size whatever the value: the largest (10000) fits. In the game's numerals; in its
  // letters, which are narrower, where the numerals would come out smaller than the letters.
  int face = 2, nk = fit_k("10000", 2, 3, right - left);
  if (type_h(2, nk) < type_h(0, 3)) {
    face = 0;
    nk = fit_k("10000", 0, 3, right - left);
  }
  if (live)
    type(std::to_string(p.medal_value), left, y0, face, nk, rgb(kGold));
  else
    waiting(box, y0, nk);
  float y = y0 + type_h(face, nk) + std::round(8 * u);
  if (live) {
    y = tile_line(box, y, "STEP", std::to_string(p.medal_step + 1) + "/" + std::to_string(kMedalSteps), rgb(0xffffff, 0.9f),
                  "19/19");
    if (p.medals_out) tile_line(box, y + std::round(6 * u), "IN AIR", std::to_string(p.medals_out), rgb(kGold), "99");
  }
  // The chain at the foot: a pip for each step, those reached in gold, the next medal's ringed.
  const float ph = std::round(14 * u), py = foot - ph;
  const float pw = (right - left) / static_cast<float>(kMedalSteps), line = std::max(1.0f, std::round(u));
  for (int i = 0; i < kMedalSteps; ++i) {
    const float x0 = std::round(left + pw * static_cast<float>(i)), x1 = std::round(left + pw * static_cast<float>(i + 1));
    const SDL_FRect pip{x0 + line, py, std::max(line, x1 - x0 - 2 * line - std::round(2 * u)), ph};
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

void Gadgets::tile_lives(const SDL_FRect &box) {
  const float u = u_;
  header(box, "SHIPS", kHeader);
  const PlayReading &p = play_;
  const float left = box.x + std::round(kPad * u), right = box.x + box.w - std::round(kPad * u);
  const Rows at = rows_of(box, u, false);
  const float y0 = at.top, foot = at.foot;
  const bool live = p.in_play, endless = live && p.lives == kEndlessShips;
  const int nk = 3;
  const float nh = type_h(2, nk);
  float x = left;
  if (live)
    x = type(std::to_string(p.lives), left, y0, 2, nk, rgb(0xffffff));
  else
    waiting(box, y0, nk);
  if (endless && x + std::round(12 * u) + type_w("ENDLESS", 0, 2) <= right)
    type("ENDLESS", right - type_w("ENDLESS", 0, 2), y0 + nh - type_h(0, 2), 0, 2, rgb(kGold));
  // The next 1UP at the foot: the hits still to make, and a bar.
  const float bh = std::round(12 * u), by = foot - bh;
  const int need = kExtendHits, have = std::clamp(p.hits, 0, need);
  const std::string count = !live ? "--" : p.extend_next ? "READY" : std::to_string(need - have);
  const float ty = by - std::round(8 * u) - tile_line_h(box, "NEXT 1UP", "READY");
  tile_line(box, ty, "NEXT 1UP", count, live && p.extend_next ? rgb(kGold) : rgb(0xffffff, 0.9f), "READY");
  const SDL_FRect b{left, by, right - left, bh};
  fill_rect(r_, b, rgb(kCream, 0.12f));
  if (live && have > 0)
    fill_rect(r_, {b.x, b.y, std::max(1.0f, std::round(b.w * static_cast<float>(have) / static_cast<float>(need))), b.h}, rgb(kGold));
  // The ships between: six places across, those held in rose.
  if (!live) return;
  const float top = y0 + nh + std::round(8 * u), room = ty - std::round(8 * u) - top;
  const float step = (right - left) / static_cast<float>(kEndlessShips);
  const float sw = std::min(std::round(step * 0.72f), room), cy = top + room / 2;
  if (sw < 6 * u) return;
  for (int i = 0; i < kEndlessShips; ++i) {
    const SDL_FColor c = i < p.lives ? rgb(kPaleRose) : rgb(kCream, 0.16f);
    const float mx = left + step * (static_cast<float>(i) + 0.5f), h = sw * 0.95f;
    const SDL_Vertex v[7] = {{{mx, cy - h / 2}, c, {}},          {{mx - sw * 0.16f, cy + h / 2}, c, {}},
                             {{mx + sw * 0.16f, cy + h / 2}, c, {}}, {{mx, cy - h * 0.18f}, c, {}},
                             {{mx - sw / 2, cy + h * 0.34f}, c, {}}, {{mx + sw / 2, cy + h * 0.34f}, c, {}},
                             {{mx, cy + h * 0.2f}, c, {}}};
    const int at[9] = {0, 1, 2, 3, 4, 6, 3, 6, 5};
    SDL_RenderGeometry(r_, nullptr, v, 7, at, 9);
  }
}

void Gadgets::tile_items(const SDL_FRect &box) {
  const float u = u_;
  header(box, "DROP ORDER", kHeader);
  const PlayReading &p = play_;
  const float left = box.x + std::round(kPad * u), right = box.x + box.w - std::round(kPad * u);
  const Rows at = rows_of(box, u, false);
  const float y0 = at.top, foot = at.foot;
  const SDL_FColor dim = rgb(kCream, 0.62f);
  if (!p.in_play || p.next_codes.empty()) {
    waiting(box, y0, 3);
    return;
  }
  const bool extend = p.extend_next && p.next_codes.size() > 1;
  const GadgetDrop next = gadget_drop(p.next_codes[0], p.medal_step);
  const char *name = gadget_item_name(next.kind);
  // What comes next, large, in its colour; where it stands in the order at its right, where there is room.
  const int nk = fit_k(name, 0, 4, right - left);
  const float x = type(name, left, y0, 0, nk, rgb(gadget_item_colour(next.kind)));
  const float base = y0 + type_h(0, nk) - type_h(0, 2);
  if (p.drop_length > 0) {
    // Whether the place shows is decided by the widest name and place, so it does not come and go as the order turns.
    const int at = p.drop_place >= 0 && p.drop_place < p.drop_length ? p.drop_place : 0;
    const std::string place = std::to_string(at + 1) + "/" + std::to_string(p.drop_length);
    const std::string widest = std::to_string(p.drop_length) + "/" + std::to_string(p.drop_length);
    const int wk = fit_k("OPTION", 0, 4, right - left);
    const bool room = left + type_w("OPTION", 0, wk) + std::round(14 * u) + type_w(widest, 0, 2) <= right;
    if (room && x + std::round(14 * u) + type_w(place, 0, 2) <= right)
      type(place, right - type_w(place, 0, 2), base, 0, 2, dim);
  }
  // Who takes it: the words at the left, the kills counted toward it as pips at the right where both fit.
  float y = y0 + type_h(0, nk) + std::round(10 * u);
  const float lh = type_h(0, 2);
  float pw = 0, pg = 0, pips_w = 0;
  if (p.kills_every > 0) {
    pw = std::round((p.kills_every > 5 ? 6 : 10) * u);
    pg = std::round((p.kills_every > 5 ? 2 : 4) * u);
    pips_w = (pw + pg) * static_cast<float>(p.kills_every) - pg;
  }
  const float clear = std::round(12 * u);
  std::vector<std::string> says;
  if (extend) {
    says = {"TOP HALF"};
  } else {
    const std::string nth = std::to_string(p.kills_every) + "TH KILL";
    if (p.kills_every == 0)
      says = {"ITEM CARRIER", "CARRIER"};
    else if (p.every_kill)
      says = {"CARRIER OR ANY KILL", "ANY KILL"};
    else
      says = {"CARRIER OR " + nth, "CARRIER/" + nth, "CARRIER/KILL " + std::to_string(p.kills_every), nth};
  }
  float words_end = left;
  for (const std::string &s : says)
    if (type_w(s, 0, 2) + (pips_w > 0 ? clear + pips_w : 0) <= right - left || &s == &says.back()) {
      words_end = type(s, left, y, 0, 2, extend ? rgb(kGold) : dim);
      break;
    }
  if (p.kills_every > 0) {
    // At the words' right, or under them at the left where the line has no room for both.
    const bool beside = words_end + clear <= right - pips_w;
    if (!beside) y += lh + std::round(6 * u);
    const float ph = std::round(lh * (beside ? 0.75f : 0.6f)), py = y + std::round((lh - ph) / 2);
    const float px = beside ? right - pips_w : left;
    for (int i = 0; i < p.kills_every; ++i) {
      const SDL_FRect pip{px + (pw + pg) * static_cast<float>(i), py, pw, ph};
      if (p.every_kill || i < p.kills)
        fill_rect(r_, pip, rgb(kGold, 0.95f));
      else if (i == p.kills_every - 1)
        outline(r_, pip, std::max(1.0f, std::round(2 * u)), rgb(kGold, 0.8f));
      else
        fill_rect(r_, pip, rgb(kCream, 0.16f));
    }
  }
  y += lh + std::round(8 * u);
  if (extend) {
    // Lower down the order's own.
    const GadgetDrop low = gadget_drop(p.next_codes[1], p.medal_step);
    const float lx = type("LOWER", left, y, 0, 2, dim) + std::round(10 * u);
    type(gadget_item_name(low.kind), lx, y, 0, 2, rgb(gadget_item_colour(low.kind)));
    y += lh + std::round(8 * u);
  } else if (next.kind == kItemMedal && p.medal_value &&
             y + tile_line_h(box, "WORTH", "10000") + std::round(8 * u) + std::round(30 * u) <= foot) {
    // A medal's worth, where it leaves the chips their room.
    y = tile_line(box, y, "WORTH", std::to_string(p.medal_value), rgb(0xffffff, 0.9f), "10000") + std::round(8 * u);
  }
  // After it, in order, as chips at the foot.
  const float ch = std::round(30 * u), cy = std::max(y, foot - ch);
  if (cy + ch > box.y + box.h - std::round(4 * u)) return;
  float cx = type("THEN", left, cy + std::round((ch - lh) / 2), 0, 2, dim) + std::round(10 * u);
  const float pad = std::round(6 * u), gap = std::round(6 * u);
  for (size_t i = extend ? 2 : 1; i < p.next_codes.size(); ++i) {
    const GadgetDrop d = gadget_drop(p.next_codes[i], p.medal_step);
    const char *n = gadget_item_name(d.kind);
    const float cw = type_w(n, 0, 2) + 2 * pad;
    if (cx + cw > right) break;
    const SDL_FRect chip{cx, cy, cw, ch};
    fill_rounded(r_, chip, std::round(5 * u), rgb(gadget_item_colour(d.kind), 0.22f));
    stroke_rounded(r_, chip, std::round(5 * u), std::max(1.0f, std::round(1.5f * u)), rgb(gadget_item_colour(d.kind), 0.8f));
    type(n, cx + pad, cy + std::round((ch - lh) / 2), 0, 2, rgb(0xffffff, 0.92f));
    cx += cw + gap;
  }
}

void Gadgets::tile_bombs(const SDL_FRect &box) {
  const float u = u_;
  header(box, "BOMBS", kHeader);
  const PlayReading &p = play_;
  const float left = box.x + std::round(kPad * u), right = box.x + box.w - std::round(kPad * u);
  const Rows at = rows_of(box, u, false);
  const float y0 = at.top, foot = at.foot;
  const bool live = p.in_play;
  // The whole bombs across the tile, those held filled; their fuses up and to the right.
  const float r = std::round(20 * u), step = (right - left - 2.3f * r) / static_cast<float>(kMaxBombs - 1);
  const float cy = y0 + r + std::round(8 * u);
  for (int i = 0; i < kMaxBombs; ++i) {
    const float cx = std::round(left + r + step * static_cast<float>(i));
    const bool held = live && i < p.bombs;
    const float w = std::max(1.5f, 2 * u);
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
  // The pieces toward the next bomb: their count, and a bar of 40 at the foot.
  const float bh = std::round(18 * u), by = foot - bh;
  const std::string count = live ? std::to_string(p.pieces) + "/" + std::to_string(kPiecesForBomb) : "--/--";
  const float ly = std::max(cy + r + std::round(8 * u), by - std::round(8 * u) - tile_line_h(box, "PIECES", "40/40"));
  tile_line(box, ly, "PIECES", count, rgb(0xffffff, 0.9f), "40/40");
  const float sw = (right - left) / static_cast<float>(kPiecesForBomb);
  for (int i = 0; i < kPiecesForBomb; ++i) {
    const float x0 = std::round(left + sw * static_cast<float>(i)), x1 = std::round(left + sw * static_cast<float>(i + 1));
    const bool have = live && i < p.pieces;
    const float gap = std::max(1.0f, std::round((i % 10 == 9 ? 4.0f : 2.0f) * u));
    fill_rect(r_, {x0, by, std::max(1.0f, x1 - x0 - gap), bh}, have ? rgb(kTealLight) : rgb(kCream, 0.12f));
  }
}

void Gadgets::tile_shield(const SDL_FRect &box) {
  const float u = u_;
  header(box, "SHIELD", kHeader);
  const PlayReading &p = play_;
  const float left = box.x + std::round(kPad * u), right = box.x + box.w - std::round(kPad * u);
  const Rows at = rows_of(box, u, false);
  const float y0 = at.top, foot = at.foot;
  const float rim = std::max(1.0f, std::round(2 * u));
  const bool live = p.in_play, ready = live && p.charge >= kFullCharge;
  // The charge: a gauge, and its share under it.
  const SDL_FRect g{left, y0, right - left, std::round(34 * u)};
  fill_rect(r_, g, rgb(0x000000, 0.45f));
  if (live && p.charge > 0) {
    const float w = std::max(1.0f, std::round((g.w - 2 * rim) * static_cast<float>(p.charge) / kFullCharge));
    fill_gradient_v(r_, {g.x + rim, g.y + rim, w, g.h - 2 * rim}, rgb(ready ? kGold : kTealLight), rgb(ready ? 0xb8862e : kTealDark));
    fill_rect(r_, {g.x + rim, g.y + rim, w, std::max(1.0f, std::round((g.h - 2 * rim) * 0.28f))}, rgb(0xffffff, 0.25f));
  }
  outline(r_, g, rim, rgb(kCream, 0.34f));
  float y = g.y + g.h + std::round(10 * u);
  y = tile_line(box, y, "CHARGE", !live ? "--" : ready ? "READY" : std::to_string(p.charge * 100 / kFullCharge) + "%",
                ready ? rgb(kGold) : rgb(0xffffff, 0.9f), "READY");
  // The speed: its share of the ship's own, and a chevron for each of the four at the foot, pointing where the next
  // change takes it.
  static const char *const kShare[4] = {"75%", "100%", "150%", "200%"};
  y = tile_line(box, y + std::round(6 * u), "SPEED", live ? kShare[p.ship_speed] : "--", rgb(0xffffff, live ? 0.95f : 0.45f),
                "200%");
  const float top = y + std::round(10 * u), h = std::min(std::round(28 * u), foot - top);
  if (h < 8 * u) return;
  const float cy = top + h / 2, step = (right - left) / 4.0f, cw = std::min(std::round(step * 0.5f), std::round(h * 0.9f));
  const float w = std::max(2.0f, std::round(6 * u));
  for (int i = 0; i < 4; ++i) {
    const float x0 = std::round(left + step * (static_cast<float>(i) + 0.5f) - cw / 2);
    const bool on = live && i <= p.ship_speed;
    const SDL_FColor c = on ? rgb(i < 2 ? kTealLight : i == 2 ? kGold : kCrimson) : rgb(kCream, 0.18f);
    const float a = !live || p.speeds_up ? x0 : x0 + cw, b = !live || p.speeds_up ? x0 + cw : x0;
    thick_line(r_, a, top + w / 2, b, cy, w, c);
    thick_line(r_, b, cy, a, top + h - w / 2, w, c);
  }
}

void Gadgets::tile_boss(const SDL_FRect &box) {
  const float u = u_;
  header(box, "BOSS", kHeader);
  const float left = box.x + std::round(kPad * u), right = box.x + box.w - std::round(kPad * u);
  const Rows at = rows_of(box, u, false);
  const float y0 = at.top, foot = at.foot;
  const SDL_FColor dim = rgb(kCream, 0.62f);
  using State = BossWatch::State;
  const State state = boss_.state();
  const BossWatch::Part &core = boss_.core();
  const bool here = state == State::kHere, any = state != State::kNone;
  // The time on screen: whole seconds in the numerals, the hundredths small on the same foot, then its unit.
  const int nk = 3;
  const float nh = type_h(2, nk);
  if (any && boss_.timed()) {
    const uint32_t f = boss_.elapsed();
    char part[8];
    std::snprintf(part, sizeof part, ".%02u", f % BossWatch::kFramesPerSecond * 100 / BossWatch::kFramesPerSecond);
    const float x = type(std::to_string(f / BossWatch::kFramesPerSecond), left, y0, 2, nk, rgb(0xffffff, here ? 1.0f : 0.7f));
    const float e = type(part, x + std::round(2 * u), y0 + nh - type_h(0, 3), 0, 3, rgb(kGold, here ? 1.0f : 0.7f));
    if (e + std::round(8 * u) + type_w("SEC", 0, 2) <= right) type("SEC", e + std::round(8 * u), y0 + nh - type_h(0, 2), 0, 2, dim);
  } else {
    waiting(box, y0, nk);
  }
  // What became of it, or its health, and its share.
  const int top = std::max(1, core.top), health = std::clamp(core.health, 0, top);
  const int share = (health * 100 + top - 1) / top;
  const float ly = y0 + nh + std::round(10 * u);
  if (any) {
    const char *says = state == State::kBeaten ? "BEATEN" : state == State::kGone ? "ESCAPED" : "HEALTH";
    const SDL_FColor c = state == State::kBeaten ? rgb(kGold) : state == State::kGone ? rgb(kBehind) : dim;
    const std::string pct = std::to_string(share) + "%";
    type(says, left, ly, 0, 2, c);
    // Decided by the widest words this state may say and the widest share, so the share does not come and go as the
    // fight goes on (it may where the boss escapes: the word is longer then).
    const float word = state == State::kGone ? type_w("ESCAPED", 0, 2) : std::max(type_w("HEALTH", 0, 2), type_w("BEATEN", 0, 2));
    if (word + std::round(12 * u) + type_w("100%", 0, 2) <= right - left)
      type(pct, right - type_w(pct, 0, 2), ly, 0, 2, rgb(0xffffff, here ? 0.95f : 0.6f));
  }
  const float line = std::max(1.0f, std::round(u));
  auto bar = [&](const SDL_FRect &b, int have, int of, uint32_t c, float a) {
    fill_rect(r_, b, rgb(0x000000, 0.45f));
    const SDL_FRect in{b.x + line, b.y + line, b.w - 2 * line, b.h - 2 * line};
    if (have > 0 && of > 0) {
      const float w = std::max(line, std::round(in.w * static_cast<float>(std::min(have, of)) / static_cast<float>(of)));
      fill_rect(r_, {in.x, in.y, w, in.h}, rgb(c, a));
      fill_rect(r_, {in.x, in.y, w, std::max(1.0f, std::round(in.h * 0.3f))}, rgb(0xffffff, 0.22f * a));
    }
    outline(r_, b, line, rgb(kCream, 0.28f));
  };
  // The body's bar, and under it its parts that score on their own while they can be hit, the row shared among them.
  const std::vector<BossWatch::Part> &parts = boss_.parts();
  const bool with_parts = here && !parts.empty();
  const float ph = std::round(10 * u), pgap = std::round(6 * u);
  const float by = ly + type_h(0, 2) + std::round(10 * u);
  const float bh = std::max(std::round(10 * u), std::min(std::round(24 * u), foot - by - (with_parts ? ph + pgap : 0)));
  const SDL_FRect body{left, by, right - left, bh};
  bar(body, any ? health : 0, top, kCrimson, here ? 1.0f : 0.55f);
  boss_bar_ = body;
  if (!with_parts) return;
  const float py = body.y + body.h + pgap;
  const float gap = std::round((parts.size() > 8 ? 4 : 6) * u);
  const float n = static_cast<float>(std::max<size_t>(parts.size(), 4));
  const float pw = (right - left + gap) / n;
  for (size_t i = 0; i < parts.size(); ++i) {
    const float x0 = std::round(left + pw * static_cast<float>(i)), x1 = std::round(left + pw * static_cast<float>(i + 1) - gap);
    bar({x0, py, std::max(3 * line, x1 - x0), ph}, parts[i].health, parts[i].top, kGold, 0.95f);
  }
}

void Gadgets::tile_pace(const SDL_FRect &box) {
  const float u = u_;
  header(box, "VS BEST", kHeader);
  const float left = box.x + std::round(kPad * u), right = box.x + box.w - std::round(kPad * u);
  const Rows at = rows_of(box, u, true);
  const float y0 = at.top, foot = at.foot;
  const SDL_FColor dim = rgb(kCream, 0.62f);
  using State = ScorePace::State;
  const State state = pace_.state();
  const bool live = (state == State::kRunning || state == State::kOver) && pace_.compares();
  const int nk = 3;
  const float nh = type_h(2, nk);
  if (live) {
    // A plus or a minus drawn before the numerals, gold ahead and crimson behind.
    const int64_t d = pace_.difference();
    const SDL_FColor c = d < 0 ? rgb(kBehind) : rgb(kGold);
    const float sw = std::round(20 * u), sh = std::round(6 * u);
    const std::string num = std::to_string(d < 0 ? -d : d);
    const float sign = d ? sw + std::round(10 * u) : 0;
    // In the numerals as large as they fit; in the letters, which are narrower, where the numerals would come out
    // smaller than them.
    int face = 2, k = fit_k(num, 2, nk, right - left - sign);
    if (type_h(2, k) < type_h(0, 3) || type_w(num, 2, k) > right - left - sign) {
      face = 0;
      k = fit_k(num, 0, 3, right - left - sign);
    }
    const float cy = std::round(y0 + nh - type_h(face, k) / 2);
    if (d != 0) {
      fill_rect(r_, {left, cy - std::round(sh / 2), sw, sh}, c);
      if (d > 0) fill_rect(r_, {left + std::round((sw - sh) / 2), cy - std::round(sw / 2), sh, sw}, c);
    }
    type(num, left + sign, y0 + nh - type_h(face, k), face, k, d < 0 ? rgb(0xffb0bc) : rgb(0xffffff));
  } else if (!pace_.best().known()) {
    type("NO BEST YET", left, y0 + std::round((nh - type_h(0, 2)) / 2), 0, 2, dim);
  } else {
    waiting(box, y0, nk);
  }
  // The best credit's score under it, or the news when this one took its place.
  float y = y0 + nh + std::round(10 * u);
  if (pace_.new_best())
    y = tile_line(box, y, "", "NEW BEST", rgb(kGold));
  else if (pace_.best().known())
    y = tile_line(box, y, "BEST", std::to_string(pace_.best().score), rgb(kCream, 0.85f));
  const float gy = y + std::round(10 * u);
  pace_graph({left, gy, right - left, std::max(std::round(12 * u), foot - gy)}, live);
}

}  // namespace rg
