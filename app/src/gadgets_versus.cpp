// The boss and score pace gadgets, drawn in the gadgets' style (gadgets.h); their models are boss_watch.h's and
// score_pace.h's.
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

constexpr float kFullBand = 46, kCompactBand = 42;  // the title bands, as gadgets.cpp's
constexpr uint32_t kBehind = 0xff8a9a;              // the light crimson that reads on the panel, as the speed meter's

}  // namespace

void Gadgets::band_right(const SDL_FRect &box, std::string_view s, bool full, SDL_FColor c) {
  const float hh = std::round((full ? kFullBand : kCompactBand) * u_);
  const float top = box.y + std::round((hh - type_h(0, 3)) / 2) + type_h(0, 3) - type_h(0, 2);
  type(s, box.x + box.w - std::round(24 * u_) - type_w(s, 0, 2), top, 0, 2, c);
}

void Gadgets::draw_boss(const SDL_FRect &box, bool full) {
  const float u = u_;
  header(box, "BOSS", full ? kFullBand : kCompactBand);
  const float left = box.x + std::round(24 * u), right = box.x + box.w - std::round(24 * u);
  const SDL_FColor dim = rgb(kCream, 0.62f);
  using State = BossWatch::State;
  const State state = boss_.state();
  const BossWatch::Part &core = boss_.core();
  const bool here = state == State::kHere, any = state != State::kNone;
  if (state == State::kBeaten) band_right(box, "BEATEN", full, rgb(kGold));
  if (state == State::kGone) band_right(box, "ESCAPED", full, rgb(kBehind));
  const int nk = full ? 3 : 2, pk = full ? 3 : 2;  // the time's numerals, the health's letters
  const float y0 = box.y + std::round((full ? 60 : 54) * u), nh = type_h(2, nk), foot = y0 + nh;

  // The time on screen: whole seconds in the numerals, the hundredths small on the same foot.
  if (any && boss_.timed()) {
    const uint32_t f = boss_.elapsed();
    char part[8];
    std::snprintf(part, sizeof part, ".%02u", f % BossWatch::kFramesPerSecond * 100 / BossWatch::kFramesPerSecond);
    const float x = type(std::to_string(f / BossWatch::kFramesPerSecond), left, y0, 2, nk, rgb(0xffffff, here ? 1.0f : 0.7f));
    const float e = type(part, x + std::round(2 * u), foot - type_h(0, nk), 0, nk, rgb(kGold, here ? 1.0f : 0.7f));
    // Its unit, where there is room for it before the health.
    const float ux = e + std::round(8 * u);
    if (ux + type_w("SEC", 0, 2) + std::round(16 * u) <= right - type_w("100%", 0, pk)) type("SEC", ux, foot - type_h(0, 2), 0, 2, dim);
  } else {
    waiting(box, y0, nk);
  }

  // The body's health: its share at the right of the time, and the bar.
  const int top = std::max(1, core.top), health = std::clamp(core.health, 0, top);
  // Rounded up, so that 0% is said only of one that has none left.
  const int share = (health * 100 + top - 1) / top;
  if (any) {
    const std::string pct = std::to_string(share) + "%";
    type(pct, right - type_w(pct, 0, pk), foot - type_h(0, pk), 0, pk, rgb(0xffffff, here ? 0.95f : 0.6f));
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
    fill_rect(r_, {b.x, b.y, b.w, line}, rgb(kCream, 0.28f));
    fill_rect(r_, {b.x, b.y + b.h - line, b.w, line}, rgb(kCream, 0.28f));
    fill_rect(r_, {b.x, b.y + line, line, b.h - 2 * line}, rgb(kCream, 0.28f));
    fill_rect(r_, {b.x + b.w - line, b.y + line, line, b.h - 2 * line}, rgb(kCream, 0.28f));
  };
  const SDL_FRect body{left, foot + std::round((full ? 12 : 8) * u), right - left, std::round((full ? 20 : 14) * u)};
  bar(body, any ? health : 0, top, kCrimson, here ? 1.0f : 0.55f);
  boss_bar_ = body;

  // Its parts that score on their own, while they can be hit: a small bar each, the row's width shared among them.
  const std::vector<BossWatch::Part> &parts = boss_.parts();
  if (!here || parts.empty()) return;
  const float py = body.y + body.h + std::round((full ? 8 : 6) * u), ph = std::round((full ? 12 : 8) * u);
  const float gap = std::round((parts.size() > 8 ? 4 : 6) * u);
  const float n = static_cast<float>(std::max<size_t>(parts.size(), 4));  // one part alone does not look like a second body
  const float pw = (right - left + gap) / n;
  for (size_t i = 0; i < parts.size(); ++i) {
    const float x0 = std::round(left + pw * static_cast<float>(i)), x1 = std::round(left + pw * static_cast<float>(i + 1) - gap);
    bar({x0, py, std::max(3 * line, x1 - x0), ph}, parts[i].health, parts[i].top, kGold, 0.95f);
  }
}

void Gadgets::draw_pace(const SDL_FRect &box, bool full) {
  const float u = u_;
  header(box, "VS BEST", full ? kFullBand : kCompactBand);
  const float left = box.x + std::round(24 * u), right = box.x + box.w - std::round(24 * u);
  const SDL_FColor dim = rgb(kCream, 0.62f);
  using State = ScorePace::State;
  const State state = pace_.state();
  const bool live = (state == State::kRunning || state == State::kOver) && pace_.compares();
  // The best credit's score at the right of the band; the news when this one took its place.
  if (pace_.new_best())
    band_right(box, full ? "NEW BEST" : "NEW", full, rgb(kGold));
  else if (full && pace_.best().known())
    band_right(box, std::to_string(pace_.best().score), full, rgb(kCream, 0.8f));

  const int nk = full ? 3 : 2;
  const float y0 = box.y + std::round((full ? 60 : 54) * u), nh = type_h(2, nk);
  if (live) {
    // The numerals have no signs: a plus or a minus drawn before them, gold ahead and crimson behind.
    const int64_t d = pace_.difference();
    const SDL_FColor c = d < 0 ? rgb(kBehind) : rgb(kGold);
    const float sw = std::round((full ? 24 : 17) * u), sh = std::round((full ? 7 : 5) * u);
    // The numerals stand on one foot whatever size they fit at; the sign at their middle.
    const std::string num = std::to_string(d < 0 ? -d : d);
    const float sign = d ? sw + std::round((full ? 12 : 8) * u) : 0;
    // In the letters, which are narrower, where even the smallest numerals are too wide (a panel set small).
    const int face = type_w(num, 2, 1) > right - left - sign ? 0 : 2;
    const int k = fit_k(num, face, nk, right - left - sign);
    const float cy = std::round(y0 + nh - type_h(face, k) / 2);
    if (d != 0) {
      fill_rect(r_, {left, cy - std::round(sh / 2), sw, sh}, c);
      if (d > 0) fill_rect(r_, {left + std::round((sw - sh) / 2), cy - std::round(sw / 2), sh, sw}, c);
    }
    type(num, left + sign, y0 + nh - type_h(face, k), face, k, d < 0 ? rgb(0xffb0bc) : rgb(0xffffff));
  } else if (!pace_.best().known()) {
    // Nothing to measure against yet: the first plain credit makes it.
    const float ty = y0 + std::round((nh - type_h(0, 2)) / 2);
    type("NO BEST YET", left, ty, 0, 2, dim);
  } else {
    waiting(box, y0, nk);
  }

  // The difference over the credit, about a line where the two are even; the stages' starts marked.
  pace_graph({left, y0 + nh + std::round((full ? 12 : 8) * u), right - left, std::round((full ? 54 : 28) * u)}, live);
}

void Gadgets::pace_graph(const SDL_FRect &g, bool live) {
  const float line = std::max(1.0f, std::round(u_));
  fill_rect(r_, g, rgb(0x000000, 0.38f));
  const std::vector<RankHistory::Point> &pts = pace_.history().points();
  if (!live || pts.empty()) {
    fill_rect(r_, {g.x, std::round(g.y + g.h / 2), g.w, line}, rgb(kCream, 0.22f));
    return;
  }
  int lo = 0, hi = 0;
  for (const RankHistory::Point &q : pts) {
    lo = std::min(lo, q.lo);
    hi = std::max(hi, q.hi);
  }
  // Never so fine a scale that a few points look like a lead.
  if (hi - lo < 2000) {
    const int more = (2000 - (hi - lo)) / 2;
    lo -= more;
    hi += more;
  }
  const float in_h = g.h - 6 * line;
  auto y_of = [&](int v) {
    return g.y + 3 * line + in_h * static_cast<float>(static_cast<double>(hi - v) / (static_cast<double>(hi) - lo));
  };
  const float even = std::round(y_of(0));
  const float bw = g.w / static_cast<float>(RankHistory::kPoints);
  for (size_t i = 0; i < pts.size(); ++i) {
    const float bx = std::round(g.x + bw * static_cast<float>(i));
    const float w = std::max(1.0f, std::round(g.x + bw * static_cast<float>(i + 1)) - bx);
    if (pts[i].life_lost) fill_rect(r_, {bx, g.y, line, g.h}, rgb(kCream, 0.45f));
    const float a = std::round(y_of(pts[i].hi)), b = std::round(y_of(pts[i].lo));
    const SDL_FColor c = pts[i].hi + pts[i].lo < 0 ? rgb(kBehind) : rgb(kGold);
    // Filled to the even line, lighter; the difference itself whole.
    const float f0 = std::min(a, even), f1 = std::max(b, even);
    fill_rect(r_, {bx, f0, w, std::max(line, f1 - f0)}, {c.r, c.g, c.b, 0.28f});
    fill_rect(r_, {bx, a, w, std::max(2 * line, b - a)}, c);
  }
  fill_rect(r_, {g.x, even, g.w, line}, rgb(kCream, 0.5f));
}

}  // namespace rg
