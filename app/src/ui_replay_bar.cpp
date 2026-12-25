// The bar along the foot of the screen while a replay plays (ui.h, ReplayBarView): the credit's length and where it
// stands, how far a jump can already go, and its marks, each kind told apart by its shape as well as its colour (a
// stage a flag, a boss a diamond, a mid-boss a hollow one, a life lost a triangle pointing down, an extend a disc with
// a cross). The keys that move it at its top right. Nothing of it is drawn while it is away.
#include <algorithm>
#include <cmath>
#include <optional>

#include "ink_log.h"
#include "replay.h"
#include "ui.h"
#include "ui_parts.h"

namespace rg {

using namespace palette;
using namespace ui_parts;

namespace {

// The bar's unit: a 1080th of the screen's shorter side, so it is alike wide and upright.
float bar_unit(int width, int height) { return static_cast<float>(std::min(width, height)) / 1080.0f; }

std::string replay_time(uint64_t frames) { return shown_length(static_cast<double>(frames) / kReplayRate); }

}  // namespace

std::string replay_mark_name(const ReplayMark &m) {
  const std::string n = std::to_string(m.stage);
  switch (m.kind) {
    case MarkKind::kStage: return fmt(tr(S::kBarMarkStage), n);
    case MarkKind::kBoss: return fmt(tr(S::kBarMarkBoss), n);
    case MarkKind::kMidBoss: return fmt(tr(S::kBarMarkMidBoss), n);
    case MarkKind::kLifeLost: return fmt(tr(S::kBarMarkLifeLost), n);
    case MarkKind::kExtend: return fmt(tr(S::kBarMarkExtend), n);
  }
  return n;
}

SDL_FRect Ui::replay_bar_rect(int width, int height) {
  const float u = bar_unit(width, height);
  const float h = std::round(164 * u);
  return {0, static_cast<float>(height) - h, static_cast<float>(width), h};
}

void ui_parts::draw_mark_shape(SDL_Renderer *r, MarkKind kind, float x, float y, float u, float k, float a) {
  const float s = u * k;
  auto diamond = [&](float rad, SDL_FColor c) {
    fill_polygon(r, {{x, y - rad}, {x + rad, y}, {x, y + rad}, {x - rad, y}}, c);
  };
  switch (kind) {
    case MarkKind::kStage: {
      // A flag: a staff across the track and a pennant at its head.
      const float top = y - 19 * s;
      fill_rect(r, {std::round(x - 2 * s), top - 1.5f * u, std::round(4 * s + 0.5f), 38 * s + 3 * u}, rgb(kDeepNavy, 0.8f * a));
      fill_rect(r, {std::round(x - 1.5f * s), top, std::max(1.0f, std::round(3 * s)), 38 * s}, rgb(kTealRule, a));
      fill_polygon(r, {{x + 1.5f * s, top}, {x + 13 * s, top + 5 * s}, {x + 1.5f * s, top + 10 * s}}, rgb(kTealRule, a));
      break;
    }
    case MarkKind::kBoss:
      diamond(12 * s + 2.5f * u, rgb(kPaleRose, a));
      diamond(12 * s, rgb(kCrimson, a));
      break;
    case MarkKind::kMidBoss:
      diamond(8.5f * s + 2.5f * u, rgb(kPaleRose, a));
      diamond(8.5f * s, rgb(kDeepNavy, a));
      break;
    case MarkKind::kLifeLost: {
      const float w = 11 * s, h = 10 * s, e = 2.5f * u;
      fill_polygon(r, {{x - w - e * 1.7f, y - h - e}, {x + w + e * 1.7f, y - h - e}, {x, y + h + e * 2}}, rgb(kCream, 0.92f * a));
      fill_polygon(r, {{x - w, y - h}, {x + w, y - h}, {x, y + h}}, rgb(kViolet, a));
      break;
    }
    case MarkKind::kExtend: {
      fill_circle(r, x, y, 9 * s + 2.5f * u, rgb(kDeepNavy, a));
      fill_circle(r, x, y, 9 * s, rgb(kGold, a));
      const float arm = 5 * s, t = std::max(1.0f, 2 * s);
      fill_rect(r, {x - arm, y - t / 2, 2 * arm, t}, rgb(kDeepNavy, a));
      fill_rect(r, {x - t / 2, y - arm, t, 2 * arm}, rgb(kDeepNavy, a));
      break;
    }
  }
}

void Ui::draw_replay_bar(const ReplayBarView &v, int width, int height, float now) {
  W_ = width;
  H_ = height;
  now_ = now;
  const float u = bar_unit(width, height);
  s_ = u;  // the game's faces at their 1080p scales, alike wide and upright
  if (v.alpha <= 0.001f || v.frames == 0 || !text_.ok()) return;
  // On a screen smaller than 1080p's (a handheld's), no words with capitals under kLeastCap, as on the pages (Ui::draw).
  least_cap_ = u < 0.999f ? kLeastCap : 0;
  text_.set_least_cap(least_cap_);
  struct LeastOff {
    Text &t;
    float &least;
    ~LeastOff() {
      t.set_least_cap(0);
      least = 0;
    }
  } least_off{text_, least_cap_};
  const float a = std::clamp(v.alpha, 0.0f, 1.0f);
  const float W = static_cast<float>(width);
  const bool tall = height > width;
  const SDL_FRect bar = replay_bar_rect(width, height);
  // Slid up into place as it comes, and back down as it goes.
  const float y0 = std::round(bar.y + (1 - ease(a)) * 24 * u);
  SDL_SetRenderDrawBlendMode(r_, SDL_BLENDMODE_BLEND);
  // A soft shadow above it, then the plate, a little deeper at its foot, with the gold rule along its top.
  fill_gradient_v(r_, {0, y0 - std::round(36 * u), W, std::round(36 * u)}, rgb(kDeepNavy, 0), rgb(kDeepNavy, 0.4f * a));
  // Opaque once shown: upright it lies over the gadgets in the band below, whose bright words would show through
  // even at 95% on so dark a plate. Its depth is in the colour instead: a touch lighter at its top.
  SDL_FColor top = rgb(kDeepNavy, a);
  top.r = std::min(1.0f, top.r * 1.18f + 0.012f);
  top.g = std::min(1.0f, top.g * 1.18f + 0.012f);
  top.b = std::min(1.0f, top.b * 1.18f + 0.012f);
  fill_gradient_v(r_, {0, y0, W, bar.h + 24 * u}, top, rgb(kDeepNavy, a));
  fill_rect(r_, {0, y0, W, std::max(1.0f, std::round(2 * u))}, rgb(kGold, 0.55f * a));
  std::optional<InkLog::Region> in_bar;
  in_bar.emplace(ink_log(), "the replay bar", SDL_FRect{0, y0, W, bar.h});

  const float mx = std::round((tall ? 44 : 72) * u);
  const float x0 = mx, x1 = W - mx, tw = x1 - x0;
  const float cy1 = y0 + 40 * u, ty = std::round(y0 + 94 * u), cy3 = y0 + 138 * u;
  auto x_of = [&](uint64_t f) {
    return x0 + tw * static_cast<float>(std::min(f, v.frames)) / static_cast<float>(v.frames);
  };

  // The first row: where it stands (or the place asked for) of the whole, what the last jump went to, and the keys.
  const uint64_t shown = v.has_target ? v.target : v.at;
  float x = type_mid(replay_time(shown), x0, cy1, Face::kSmall, 3, Weight::kBold, 28 * u, rgb(kCream, a));
  x = text_mid(text_, "/  " + replay_time(v.frames), x + 14 * u, cy1, Weight::kRegular, 21 * u, rgb(kCream, 0.55f * a));
  // The keys, from the right end.
  std::vector<std::pair<std::string, std::string>> keys;
  keys.push_back({"←→", tr(S::kBarSkip)});
  keys.push_back({v.device == Device::kPad ? "LB RB" : "PgUp PgDn", tr(S::kBarMarks)});
  float keys_w = 0;
  for (const auto &[k, what] : keys)
    keys_w += text_.width(k, Weight::kBold, 18 * u) + 10 * u + text_.width(what, Weight::kRegular, 18 * u) + 30 * u;
  keys_w -= 30 * u;
  const float kx0 = x1 - keys_w;
  {
    float kx = kx0;
    for (const auto &[k, what] : keys) {
      kx = text_mid(text_, k, kx, cy1, Weight::kBold, 18 * u, rgb(kGold, 0.95f * a));
      kx = text_mid(text_, what, kx + 10 * u, cy1, Weight::kRegular, 18 * u, rgb(kCream, 0.72f * a)) + 30 * u;
    }
  }
  // Between the times and the keys: not reached yet (a soft pulse); or, the pointer over the track, the time there and
  // the mark under it (here inside the bar, never over the gadgets beside or below the picture); or the mark gone to,
  // or what went wrong.
  const float lx = x + 34 * u, room = kx0 - 34 * u - lx;
  if (room > 60 * u) {
    if (v.waiting) {
      const float pulse = 0.55f + 0.45f * std::cos(now * 5.0f);
      fill_circle(r_, lx + 6 * u, cy1, 6 * u, rgb(kPaleRose, pulse * a));
      const std::string s = elide_end(text_, tr(S::kBarNotReached), Weight::kBold, 20 * u, room - 22 * u);
      text_mid(text_, s, lx + 22 * u, cy1, Weight::kBold, 20 * u, rgb(kPaleRose, a));
    } else if (v.tip) {
      const float hx = std::clamp(v.dragging && v.has_target ? x_of(v.target) : v.hover_x, x0, x1);
      const uint64_t f = static_cast<uint64_t>(std::llround((hx - x0) / tw * static_cast<float>(v.frames)));
      const ReplayMark *under = nullptr;
      for (const ReplayMark &m : v.marks)
        if (std::abs(x_of(m.frame) - hx) <= 10 * u) {
          under = &m;
          break;
        }
      const InkLog::Region in_tip(ink_log(), "the replay bar's tip", SDL_FRect{lx, cy1 - 20 * u, room, 40 * u});
      // The pointer's own hairline, small, before the time under it.
      fill_rect(r_, {std::round(lx), cy1 - 12 * u, std::max(1.0f, std::round(2 * u)), 24 * u}, rgb(kCream, 0.6f * a));
      const float tx = text_mid(text_, replay_time(f), lx + 14 * u, cy1, Weight::kBold, 20 * u, rgb(kCream, a));
      if (under && tx + 60 * u < lx + room) {
        draw_mark_shape(r_, under->kind, tx + 24 * u, cy1, u, 0.7f, a);
        const std::string name = elide_end(text_, replay_mark_name(*under), Weight::kBold, 20 * u, lx + room - tx - 44 * u);
        text_mid(text_, name, tx + 44 * u, cy1, Weight::kBold, 20 * u, rgb(kGold, a));
      }
    } else if (!v.label.empty() && v.label_alpha > 0.01f) {
      const float la = a * std::clamp(v.label_alpha, 0.0f, 1.0f);
      const SDL_FColor c = v.label_bad ? rgb(kPaleRose, la) : rgb(kGold, la);
      if (!v.label_bad && game_face(v.label, Face::kSmall) && type_width(v.label, Face::kSmall, 2, Weight::kBold, 20 * u) <= room) {
        type_mid(v.label, lx, cy1, Face::kSmall, 2, Weight::kBold, 20 * u, c);
      } else {
        text_mid(text_, elide_end(text_, v.label, Weight::kBold, 20 * u, room), lx, cy1, Weight::kBold, 20 * u, c);
      }
    }
  }

  // The track: the whole credit, how far a jump can go (lighter), and what has played (gold).
  const float th = std::max(2.0f, std::round(6 * u));
  const float tyt = std::round(ty - th / 2);
  bar_track_ = {x0, ty - 28 * u, tw, 56 * u};
  fill_rect(r_, {x0, tyt, tw, th}, rgb(kCream, 0.12f * a));
  fill_rect(r_, {x0, tyt, std::round(x_of(v.reached) - x0), th}, rgb(kCream, 0.30f * a));
  fill_rect(r_, {x0, tyt, std::round(x_of(v.at) - x0), th}, rgb(kGold, 0.95f * a));
  // Its ends.
  fill_rect(r_, {x0, ty - 7 * u, std::max(1.0f, std::round(2 * u)), 14 * u}, rgb(kCream, 0.35f * a));
  fill_rect(r_, {x1 - std::max(1.0f, std::round(2 * u)), ty - 7 * u, std::max(1.0f, std::round(2 * u)), 14 * u},
            rgb(kCream, 0.35f * a));
  // The marks: stages first, so a boss at a stage's start stands over its flag; the stages' numbers by their flags.
  for (int pass = 0; pass < 2; ++pass)
    for (const ReplayMark &m : v.marks) {
      if ((m.kind == MarkKind::kStage) != (pass == 0)) continue;
      const float mxp = std::round(x_of(m.frame));
      draw_mark_shape(r_, m.kind, mxp, ty, u, 1.0f, a);
      if (m.kind == MarkKind::kStage) {
        const InkLog::Mute decoration(ink_log());  // a number set as a picture by its flag
        text_mid(text_, std::to_string(m.stage), mxp + 16 * u, ty - 15 * u, Weight::kBold, 15 * u, rgb(kTealRule, a));
      }
    }
  // Where it stands: a cream disc ringed in the plate's dark.
  const float kx = std::round(x_of(v.at));
  fill_circle(r_, kx, ty, 12 * u, rgb(kDeepNavy, a));
  fill_circle(r_, kx, ty, 9 * u, rgb(kCream, a));
  // The place asked for: a ring, gold, or pale and pulsing while it is not reached yet.
  if (v.has_target) {
    const float tx = std::round(x_of(v.target));
    // The pulse never goes out: the place must be seen whenever the screen is looked at.
    const float pulse = v.waiting ? 0.7f + 0.3f * std::cos(now * 5.0f) : 1.0f;
    const SDL_FColor c = v.waiting ? rgb(kPaleRose, pulse * a) : rgb(kGold, a);
    stroke_arc(r_, tx, ty, 15 * u, 3 * u, 0, 6.2831853f, c);
    if (std::abs(tx - kx) > 20 * u)
      fill_rect(r_, {std::min(tx, kx) + 15 * u, ty - 1 * u, std::abs(tx - kx) - 30 * u, std::max(1.0f, 2 * u)},
                rgb(v.waiting ? kPaleRose : kGold, 0.5f * pulse * a));
  }
  // The mouse over the track: a hairline there (the time and the mark under it are in the first row).
  if (v.hover && !v.dragging) {
    const float hx = std::clamp(v.hover_x, x0, x1);
    fill_rect(r_, {std::round(hx - 1 * u), ty - 24 * u, std::max(1.0f, std::round(2 * u)), 48 * u}, rgb(kCream, 0.6f * a));
  }

  // The third row: what each shape is.
  struct Key {
    MarkKind kind;
    S name;
  };
  const Key legend[] = {{MarkKind::kStage, S::kBarStage},
                        {MarkKind::kBoss, S::kBarBoss},
                        {MarkKind::kMidBoss, S::kBarMidBoss},
                        {MarkKind::kLifeLost, S::kBarLifeLost},
                        {MarkKind::kExtend, S::kBarExtend}};
  float gx = x0;
  for (const Key &k : legend) {
    const float w = text_.width(tr(k.name), Weight::kRegular, 17 * u);
    if (gx + 30 * u + w > x1) break;
    draw_mark_shape(r_, k.kind, gx + 10 * u, cy3, u, 0.7f, 0.9f * a);
    gx = text_mid(text_, tr(k.name), gx + 28 * u, cy3, Weight::kRegular, 17 * u, rgb(kCream, 0.7f * a)) + 30 * u;
  }
}

}  // namespace rg
