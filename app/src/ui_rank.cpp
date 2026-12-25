// The rank's story (ui.h, Page::kRankStory): what moved the rank in a credit, as rank_view.h tells it. The rank over the
// credit as one line on the rank gauge's own scale, with the stages and bosses named under it and the lives lost on
// it; what raised it and what lowered it, largest first, in amounts on one scale; and the three moments that moved it
// most, each a press away in the replay. It tells what happened: no advice and no grade.
#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <optional>

#include "ink_log.h"
#include "rank_view.h"
#include "replay.h"
#include "ui.h"
#include "ui_parts.h"

namespace rg {

using namespace palette;
using namespace ui_parts;

namespace {

constexpr double kFrameRate = 60.024;

// A cause in the player's words, by game and by which way it moved the rank (findings.md, "The rank story", has each
// game's rules: Black Label's items lower it only as the roses its bombs leave are taken, Pink Sweets' bombs are its
// rose and its items count the options kept, its ship's speed and formation are a cause of their own). No stage moves
// Black Label's rank: what the story calls its stage cause is the credit's set-up putting it back to the easiest
// (0x0C06D6FA) when play begins (again).
S row_words(const std::string &game, RankCause c, bool raised) {
  const bool blk = game == "ibarablk", pink = game == "pinkswts";
  switch (c) {
    case RankCause::kStage: return blk ? S::kRankWhyStartBlk : S::kRankWhyStage;  // Black Label: only the set-up
    case RankCause::kTime: return S::kRankWhyTime;
    case RankCause::kShots: return S::kRankWhyShots;
    case RankCause::kItems: return blk && !raised ? S::kRankWhyRoses : pink ? S::kRankWhyItemsPink : S::kRankWhyItems;
    case RankCause::kMedals: return S::kRankWhyMedals;
    case RankCause::kBombs: return pink ? S::kRankWhyRose : S::kRankWhyBombs;
    case RankCause::kLives: return S::kRankWhyLives;
    case RankCause::kEnemies: return blk ? S::kRankWhyEnemiesBlk : S::kRankWhyEnemies;
    case RankCause::kShip: return S::kRankWhyShip;
    default: return S::kRankWhyUnknown;
  }
}

S moment_words(const std::string &game, RankCause c, bool raised) {
  const bool blk = game == "ibarablk", pink = game == "pinkswts";
  switch (c) {
    case RankCause::kStage: return blk ? S::kRankAtStartBlk : S::kRankAtStage;
    case RankCause::kTime: return S::kRankWhyTime;
    case RankCause::kShots: return S::kRankWhyShots;
    case RankCause::kItems: return blk && !raised ? S::kRankAtRose : S::kRankAtItem;
    case RankCause::kMedals: return S::kRankAtMedal;
    case RankCause::kBombs: return pink ? S::kRankAtRoseLet : S::kRankAtBomb;
    case RankCause::kLives: return S::kRankAtLife;
    case RankCause::kEnemies: return blk ? S::kRankAtEnemyBlk : S::kRankAtEnemy;
    case RankCause::kShip: return S::kRankAtShip;
    default: return S::kRankAtUnknown;
  }
}

std::string clock_of(const RankView &v, uint32_t frame) {
  return shown_length(static_cast<double>(frame > v.from ? frame - v.from : 0) / kFrameRate);
}

void fill_diamond(SDL_Renderer *r, float cx, float cy, float s, SDL_FColor c) {
  SDL_Vertex v[4];
  const float px[4] = {cx, cx + s, cx, cx - s}, py[4] = {cy - s, cy, cy + s, cy};
  for (int i = 0; i < 4; ++i) v[i] = {{px[i], py[i]}, c, {0, 0}};
  const int idx[6] = {0, 1, 2, 0, 2, 3};
  SDL_RenderGeometry(r, nullptr, v, 4, idx, 6);
}

// A small arrow, up (raised) or down, its middle at (cx, cy).
void arrow(SDL_Renderer *r, float cx, float cy, float s, float lw, bool up, SDL_FColor c) {
  const float d = up ? -1.0f : 1.0f;
  thick_line(r, cx - s, cy - d * s * 0.45f, cx, cy + d * s * 0.55f, lw, c);
  thick_line(r, cx, cy + d * s * 0.55f, cx + s, cy - d * s * 0.45f, lw, c);
}

SDL_FColor raised_colour(float a) { return rgb(kCrimson, a); }
SDL_FColor raised_light(float a) { return rgb(kPaleRose, a); }
SDL_FColor lowered_colour(float a) { return rgb(kTealLight, a); }

}  // namespace

const RankView *Ui::rank_view() const {
  if (!st_ || !st_->rank_views || st_->rank_views->empty()) return nullptr;
  const auto &all = *st_->rank_views;
  const int n = static_cast<int>(all.size());
  const int i = rank_credit_ < 0 || rank_credit_ >= n ? n - 1 : rank_credit_;
  return &all[static_cast<size_t>(i)];
}

int Ui::rank_moments() const {
  const RankView *v = rank_view();
  return v && !v->empty() && st_ && !st_->rank_reading && st_->rank_problem.empty()
             ? static_cast<int>(v->top_moments.size())
             : 0;
}

void Ui::rank_nav(Nav n) {
  const int moments = rank_moments();
  const int sel = std::clamp(selection(Page::kRankStory), 0, std::max(0, moments - 1));
  sel_[Page::kRankStory] = sel;
  const int credits = st_ && st_->rank_views ? static_cast<int>(st_->rank_views->size()) : 0;
  auto credit_to = [&](int c) {
    if (credits <= 1 || !st_ || st_->rank_reading) return;
    const int now = rank_credit_ < 0 || rank_credit_ >= credits ? credits - 1 : rank_credit_;
    c = std::clamp(c, 0, credits - 1);
    if (c == now) {
      play(UiSound::kLocked);
      return;
    }
    rank_credit_ = c;
    sel_[Page::kRankStory] = 0;
    sel_anim_.erase(Page::kRankStory);
    page_t0_ = now_ - 0.25f;  // the line draws itself again, the header stays
    play(UiSound::kPage);
  };
  const int credit = rank_credit_ < 0 || rank_credit_ >= credits ? credits - 1 : rank_credit_;
  switch (n) {
    case Nav::kUp:
    case Nav::kDown: {
      if (moments == 0) return;
      const int to = std::clamp(sel + (n == Nav::kUp ? -1 : 1), 0, moments - 1);
      rank_armed_ = -1;
      if (to != sel) {
        sel_[Page::kRankStory] = to;
        play(UiSound::kMove, 1.0f + 0.04f * static_cast<float>(to));
      }
      return;
    }
    case Nav::kLeft:
    case Nav::kPrevTab:
      rank_armed_ = -1;
      credit_to(credit - 1);
      return;
    case Nav::kRight:
    case Nav::kNextTab:
      rank_armed_ = -1;
      credit_to(credit + 1);
      return;
    case Nav::kConfirm:
      if (moments == 0 || !st_ || !st_->rank_watchable) {
        play(UiSound::kLocked);
        shake_t0_ = now_;
        return;
      }
      if (st_->rank_live && !rank_armed()) {
        // The credit just played can still be continued: watching it ends it, so the first press says so and a
        // second (within five seconds, on the same moment) goes on.
        rank_armed_ = now_;
        rank_armed_sel_ = sel;
        toast(tr(S::kRankWatchAsk));
        play(UiSound::kAdjust);
        return;
      }
      rank_armed_ = -1;
      action_index = sel;
      actions.push_back(Action::kRankMoment);
      play(UiSound::kConfirm);
      return;
    default: return;
  }
}

void Ui::draw_rank_panel(const std::string &title, const std::vector<std::string> &body, float progress) {
  const float u = s_, W = static_cast<float>(W_);
  const float left = edge();
  const float e = ease((t() - 0.05f) / 0.45f);
  const float pw = std::min(1400 * u, W - 2 * left), py = std::round(330 * u);
  const float tw = pw - 120 * u;
  std::vector<std::string> lines;
  for (const std::string &b : body)
    for (const std::string &l : text_.wrap(b, Weight::kRegular, 26 * u, tw)) lines.push_back(l);
  const float ph = std::round(180 * u + static_cast<float>(lines.size()) * 40 * u + (progress >= 0 ? 50 * u : 0));
  const SDL_FRect box{left, py + (1 - e) * 30 * u, pw, ph};
  fill_rect(r_, box, rgb(kDeepNavy, 0.88f * e));
  fill_rect(r_, {box.x, box.y, 6 * u, ph}, rgb(kCrimson, e));
  const InkLog::Region in_panel(ink_log(), "the rank's panel", box);
  const int k = fit_scale({title}, Face::kLarge, 3, tw);
  type_base(title, box.x + 60 * u, box.y + 100 * u, Face::kLarge, k, Weight::kDisplay, 50 * u, rgb(kCream, e));
  float y = box.y + 160 * u;
  for (const std::string &l : lines) {
    text_.draw(l, box.x + 60 * u, y, Weight::kRegular, 26 * u, rgb(kCream, 0.8f * e));
    y += 40 * u;
  }
  if (progress >= 0) {
    const float bw = tw, by = box.y + ph - 50 * u;
    fill_rect(r_, {box.x + 60 * u, by, bw, std::round(6 * u)}, rgb(kCream, 0.15f * e));
    fill_rect(r_, {box.x + 60 * u, by, std::round(bw * clamp01(progress)), std::round(6 * u)}, rgb(kGold, e));
  }
}

void Ui::draw_rank_chart(const RankView &v, const SDL_FRect &panel, float a) {
  const float u = s_;
  fill_rect(r_, panel, rgb(kDeepNavy, 0.88f * a));
  fill_rect(r_, {panel.x, panel.y, panel.w, std::max(1.0f, std::round(2 * u))}, rgb(kGold, 0.6f * a));
  const InkLog::Region in_chart(ink_log(), "the rank's chart", panel);
  const float pad = std::round(26 * u), labels = std::round(60 * u);
  const float head = std::round(56 * u), below = std::round(96 * u);
  const SDL_FRect plot{std::round(panel.x + pad + labels), std::round(panel.y + head),
                       std::round(panel.w - 2 * pad - labels), std::round(panel.h - head - below)};
  rank_plot_ = plot;
  if (plot.w < 40 || plot.h < 40) return;
  const double span = std::max<double>(1, static_cast<double>(v.to - v.from));
  auto xof = [&](double frame) {
    return plot.x + static_cast<float>(std::clamp((frame - v.from) / span, 0.0, 1.0)) * plot.w;
  };
  auto yof = [&](double g) {
    return plot.y + plot.h - static_cast<float>(std::clamp((g - v.floor) / (v.top - v.floor), 0.0, 1.0)) * plot.h;
  };
  // The line draws itself from the left as the page comes in.
  const float reveal = ease_io((t() - 0.1f) / 0.8f);
  const float x_end = plot.x + plot.w * reveal;
  const float line_w = std::max(2.0f, std::round(2.5f * u));

  // Over the plot: which way is harder, and what the marks are.
  arrow(r_, panel.x + pad + 8 * u, panel.y + 28 * u, 7 * u, std::max(2.0f, 2.5f * u), true, rgb(kGold, a));
  type_mid(tr(S::kRankHarder), panel.x + pad + 24 * u, panel.y + 28 * u, Face::kSmall, 2, Weight::kBold, 18 * u,
           rgb(kGold, 0.95f * a));
  {
    // The legend, right to left, as much of it as there is room for.
    struct Key {
      int shape;  // 0 a life lost, 1 a boss, 2 a moment
      std::string words;
    };
    std::vector<Key> keys = {{0, tr(S::kRankLifeLost)}, {1, tr(S::kRankBoss)}, {2, tr(S::kRankMost)}};
    if (!v.marks) keys.erase(keys.begin(), keys.begin() + 2);
    const float room = panel.w - 2 * pad - 260 * u;
    float total = 0;
    std::vector<float> widths;
    for (const Key &k : keys) {
      widths.push_back(type_width(k.words, Face::kSmall, 2, Weight::kBold, 17 * u) + 30 * u);
      total += widths.back() + (widths.size() > 1 ? 30 * u : 0);
    }
    while (!keys.empty() && total > room) {
      total -= widths.front() + (widths.size() > 1 ? 30 * u : 0);
      keys.erase(keys.begin());
      widths.erase(widths.begin());
    }
    float x = panel.x + panel.w - pad - total;
    const float cy = panel.y + 28 * u;
    for (size_t i = 0; i < keys.size(); ++i) {
      if (keys[i].shape == 0) {
        fill_circle(r_, x + 8 * u, cy, 8 * u, rgb(kCream, 0.9f * a));
        fill_circle(r_, x + 8 * u, cy, 5.5f * u, rgb(kCrimson, a));
      } else if (keys[i].shape == 1) {
        fill_diamond(r_, x + 8 * u, cy, 8 * u, rgb(kGold, a));
      } else {
        fill_circle(r_, x + 8 * u, cy, 9 * u, rgb(kGold, a));
      }
      type_mid(keys[i].words, x + 26 * u, cy, Face::kSmall, 2, Weight::kBold, 17 * u, rgb(kCream, 0.75f * a));
      x += widths[i] + 30 * u;
    }
  }

  // The stages, a ground each, and their names under the plot.
  const float strip = plot.y + plot.h;
  for (size_t i = 0; i < v.stages.size(); ++i) {
    const RankView::Stage &s = v.stages[i];
    const float x0 = xof(s.from), x1 = i + 1 < v.stages.size() ? xof(v.stages[i + 1].from) : plot.x + plot.w;
    if (i % 2 == 1) fill_rect(r_, {x0, plot.y, x1 - x0, plot.h}, rgb(kCream, 0.035f * a));
    if (i > 0) fill_rect(r_, {std::round(x0), plot.y, std::max(1.0f, std::round(u)), plot.h + 70 * u}, rgb(kCream, 0.16f * a));
    const std::string name = fmt(tr(S::kRankStage), std::to_string(s.stage));
    const float room = x1 - x0 - 12 * u;
    const std::string shown = type_width(name, Face::kSmall, 2, Weight::kBold, 18 * u) <= room ? name
                              : type_width(std::to_string(s.stage), Face::kSmall, 2, Weight::kBold, 18 * u) <= room
                                  ? std::to_string(s.stage)
                                  : std::string();
    if (!shown.empty())
      type_mid(shown, x0 + 8 * u, strip + 58 * u, Face::kSmall, 2, Weight::kBold, 18 * u, rgb(kCream, 0.8f * a));
  }
  // The scale: a rule each step, its number at the left.
  for (double g = v.floor; g <= v.top + 1e-6; g += v.grid) {
    const float y = std::round(yof(g));
    fill_rect(r_, {plot.x, y, plot.w, std::max(1.0f, std::round(u))}, rgb(kCream, (std::fabs(g) < 1e-6 ? 0.22f : 0.08f) * a));
    const std::string n = std::to_string(static_cast<int>(std::lround(g)));
    const float w = type_width(n, Face::kSmall, 2, Weight::kBold, 16 * u);
    type_mid(n, plot.x - 12 * u - w, y, Face::kSmall, 2, Weight::kBold, 16 * u, rgb(kCream, 0.5f * a));
  }
  // The selected moment: a guide down the plot, behind the line.
  const int sel = std::clamp(selection(Page::kRankStory), 0, std::max(0, static_cast<int>(v.top_moments.size()) - 1));
  if (!v.top_moments.empty()) {
    const float x = std::round(xof(v.top_moments[static_cast<size_t>(sel)].jump.frame));
    if (x <= x_end) fill_rect(r_, {x - std::round(u), plot.y, std::max(2.0f, std::round(2 * u)), plot.h}, rgb(kGold, 0.32f * a));
  }

  // Under the line: its ground, the column's highest down to the foot (no peak lost between two columns).
  const SDL_Rect clip{static_cast<int>(plot.x), static_cast<int>(plot.y - 30 * u), static_cast<int>(x_end - plot.x + line_w),
                      static_cast<int>(plot.h + 30 * u + line_w)};
  SDL_SetRenderClipRect(r_, &clip);
  const float col_w = std::max(1.0f, std::round(2 * u));
  const int n = std::max(1, static_cast<int>(plot.w / col_w));
  const std::vector<RankColumn> cols = rank_columns(v, n);
  for (int i = 0; i < n; ++i) {
    const RankColumn &c = cols[static_cast<size_t>(i)];
    if (!c.any) continue;
    // Each column from one whole pixel to the next: translucent, they neither overlap nor leave a gap.
    const float y = yof(c.hi);
    const float x0 = std::round(plot.x + static_cast<float>(i) * plot.w / static_cast<float>(n));
    const float x1 = std::round(plot.x + static_cast<float>(i + 1) * plot.w / static_cast<float>(n));
    if (x1 <= x0) continue;
    fill_gradient_v(r_, {x0, y, x1 - x0, strip - y}, raised_colour(0.5f * a), raised_colour(0.06f * a));
  }
  // The line itself: every point of it; where several fall in one pixel's width, the stretch between their lowest and
  // highest, so a peak stands as high as the board had it.
  {
    const SDL_FColor ink = rgb(kCream, 0.96f * a);
    float px = xof(v.line.front().frame), lo = yof(v.line.front().gauge), hi = lo, last = lo;
    auto flush = [&] {
      if (hi - lo > 0.5f) thick_line(r_, px, lo, px, hi, line_w, ink);
    };
    for (size_t i = 1; i < v.line.size(); ++i) {
      const float x = xof(v.line[i].frame), y = yof(v.line[i].gauge);
      if (x - px < 0.75f) {
        lo = std::min(lo, y);
        hi = std::max(hi, y);
        last = y;
        continue;
      }
      flush();
      thick_line(r_, px, last, x, y, line_w, ink);
      px = x;
      lo = hi = last = y;
    }
    flush();
  }
  SDL_SetRenderClipRect(r_, nullptr);

  // The bosses: a gold bar under the plot from its coming to its end, a diamond where it came, named where there is room.
  for (size_t i = 0; i < v.bosses.size(); ++i) {
    const RankView::Boss &b = v.bosses[i];
    const float x0 = xof(b.from), x1 = std::max(x0 + 4 * u, xof(b.to));
    if (x0 > x_end) continue;
    const float by = strip + 12 * u;
    fill_rect(r_, {x0, by - 2.5f * u, std::min(x1, x_end) - x0, 5 * u}, rgb(kGold, (b.beaten ? 0.9f : 0.5f) * a));
    fill_diamond(r_, x0, by, 8 * u, rgb(kGold, a));
    const float next = i + 1 < v.bosses.size() ? xof(v.bosses[i + 1].from) : plot.x + plot.w + pad;
    const std::string word = tr(S::kRankBoss);
    if (type_width(word, Face::kSmall, 2, Weight::kBold, 15 * u) + 14 * u < next - x0)
      type_mid(word, x0 - 6 * u, by + 21 * u, Face::kSmall, 2, Weight::kBold, 15 * u, rgb(kGold, 0.9f * a));
  }
  // The credit's time at both ends.
  type_mid("0:00", plot.x, strip + 84 * u, Face::kSmall, 2, Weight::kBold, 16 * u, rgb(kCream, 0.5f * a));
  {
    const std::string end = clock_of(v, v.to);
    const float w = type_width(end, Face::kSmall, 2, Weight::kBold, 16 * u);
    type_mid(end, plot.x + plot.w - w, strip + 84 * u, Face::kSmall, 2, Weight::kBold, 16 * u, rgb(kCream, 0.5f * a));
  }
  // The lives lost, on the line where each was.
  for (const uint32_t f : v.lives) {
    const float x = xof(f);
    if (x > x_end) continue;
    const float y = yof(v.gauge_at(f));
    fill_rect(r_, {std::round(x - u), strip - 10 * u, std::max(2.0f, std::round(2 * u)), 10 * u}, rgb(kCrimson, a));
    fill_circle(r_, x, y, 8.5f * u, rgb(kCream, 0.95f * a));
    fill_circle(r_, x, y, 6 * u, rgb(kCrimson, a));
  }
  // The three moments, numbered, over the line where each was.
  for (size_t i = 0; i < v.top_moments.size(); ++i) {
    const RankView::Moment &m = v.top_moments[i];
    const float x = xof(m.jump.frame);
    if (x > x_end) continue;
    const bool on = static_cast<int>(i) == sel;
    const float r = (on ? 15 : 12) * u;
    float y = yof(v.gauge_at(m.jump.frame)) - r - 14 * u;
    if (y - r < plot.y - 20 * u) y = yof(v.gauge_at(m.jump.frame)) + r + 14 * u;
    if (on) fill_glow(r_, x, y, r * 2.4f, rgb(kGold, 0.45f * a));
    fill_circle(r_, x, y, r, rgb(kGold, a));
    const std::string num = std::to_string(i + 1);
    const float w = type_width(num, Face::kSmall, 2, Weight::kBold, 16 * u);
    type_mid(num, x - w / 2, y, Face::kSmall, 2, Weight::kBold, 16 * u, rgb(kDeepNavy, a));
    hits_.push_back({{x - r, y - r, 2 * r, 2 * r}, 0, static_cast<int>(i)});
  }
}

void Ui::draw_rank_moments(const RankView &v, float x, float y, float w, float row_h, float a) {
  const float u = s_;
  type_mid(tr(S::kRankMost), x, y + 14 * u, Face::kSmall, 2, Weight::kBold, 20 * u, rgb(kGold, 0.95f * a));
  const float ly = std::round(y + 36 * u);
  const int n = static_cast<int>(v.top_moments.size());
  const float lh = std::round(static_cast<float>(std::max(1, n)) * row_h);
  const SDL_FRect box{x, ly, w, lh};
  fill_rect(r_, box, rgb(kDeepNavy, 0.88f * a));
  const InkLog::Region in_list(ink_log(), "the rank's moments", box);
  if (n == 0) {
    text_mid(text_, tr(S::kRankNoMoments), x + 40 * u, ly + row_h / 2, Weight::kRegular, 23 * u, rgb(kCream, 0.7f * a));
    return;
  }
  const int sel = std::clamp(selection(Page::kRankStory), 0, n - 1);
  float &anim = sel_anim_.try_emplace(Page::kRankStory, static_cast<float>(sel)).first->second;
  anim = std::clamp(anim, 0.0f, static_cast<float>(n - 1));  // a page before with more moments: from its last row here
  {
    const float dt = std::clamp(now_ - last_now_, 0.0f, 0.1f);
    anim += (static_cast<float>(sel) - anim) * (1 - std::exp(-dt * 16));
  }
  const float shake = now_ - shake_t0_ < 0.3f ? std::sin((now_ - shake_t0_) * 60) * 6 * u * (1 - (now_ - shake_t0_) / 0.3f) : 0;
  {
    const float by = std::round(ly + anim * row_h);
    fill_gradient_v(r_, {x, by, w, row_h}, rgb(kTealLight, 0.92f * a), rgb(kTealDark, 0.92f * a));
    fill_rect(r_, {x, by, 5 * u, row_h}, rgb(kCrimson, a));
  }
  for (int i = 0; i < n; ++i) {
    const RankView::Moment &m = v.top_moments[static_cast<size_t>(i)];
    const bool on = i == sel;
    const float ry = std::round(ly + static_cast<float>(i) * row_h);
    const float er = ease((t() - 0.2f - 0.05f * static_cast<float>(i)) / 0.4f) * a;
    if (i > 0) fill_rect(r_, {x + 30 * u, ry, w - 60 * u, 1}, rgb(kCream, 0.07f * er));
    hits_.push_back({{x, ry, w, row_h}, 0, i});
    const float sx = on ? shake : 0;
    const float cy = ry + row_h / 2;
    // Its number as on the line, what it was, where and when; and how far it moved the gauge, which way.
    fill_circle(r_, x + 44 * u + sx, cy, 15 * u, rgb(kGold, er));
    const std::string num = std::to_string(i + 1);
    type_mid(num, x + 44 * u + sx - type_width(num, Face::kSmall, 2, Weight::kBold, 17 * u) / 2, cy, Face::kSmall, 2,
             Weight::kBold, 17 * u, rgb(kDeepNavy, er));
    const bool raised = m.amount > 0;
    const SDL_FColor ink = on ? SDL_FColor{1, 1, 1, er} : rgb(kCream, 0.92f * er);
    const SDL_FColor dim = on ? SDL_FColor{1, 1, 1, 0.75f * er} : rgb(kCream, 0.6f * er);
    const std::string amount = rank_amount_text(m.amount);
    const float aw = type_width(amount, Face::kSmall, 3, Weight::kBold, 26 * u);
    const float ax = x + w - 36 * u - aw;
    const float tx = x + 84 * u + sx, room = ax - 50 * u - tx;
    const std::string words = elide_end(text_, tr(moment_words(v.game, m.jump.cause, raised)), Weight::kBold, 24 * u, room);
    const float part = grown(16 * u, Weight::kBold);  // the lines apart as the smaller one's letters grow
    text_mid(text_, words, tx, cy - 13 * u * part, Weight::kBold, 24 * u, ink);
    const std::string where = fmt(tr(S::kRankStage), std::to_string(m.stage)) + "   " + clock_of(v, m.jump.frame);
    type_mid(where, tx, cy + 17 * u * part, Face::kSmall, 2, Weight::kBold, 16 * u, dim);
    arrow(r_, ax - 22 * u, cy, 8 * u, std::max(2.0f, 3 * u), raised,
          on ? SDL_FColor{1, 1, 1, er} : raised ? raised_light(er) : lowered_colour(er));
    type_mid(amount, ax, cy, Face::kSmall, 3, Weight::kBold, 26 * u, ink);
  }
}

float Ui::draw_rank_causes(const RankView &v, float x, float y, float w, float h, float a) {
  const float u = s_;
  double most = 0;
  for (const auto &r : v.raised) most = std::max(most, r.amount);
  for (const auto &r : v.lowered) most = std::max(most, r.amount);
  const bool side = w >= 820 * u;  // two columns beside each other (an upright screen's width)
  const float note_h = 70 * u, head_h = 44 * u, gap = 26 * u;
  const int rows_r = std::max<int>(1, static_cast<int>(v.raised.size())),
            rows_l = std::max<int>(1, static_cast<int>(v.lowered.size()));
  const float avail = side ? h - note_h - head_h : h - note_h - 2 * head_h - gap;
  const float row_h =
      std::round(std::clamp(avail / static_cast<float>(side ? std::max(rows_r, rows_l) : rows_r + rows_l), 40 * u, 60 * u));
  auto section = [&](S title, const std::vector<RankView::Row> &rows, bool raised, S nothing, float sx, float sy,
                     float sw) {
    arrow(r_, sx + 8 * u, sy + 14 * u, 7 * u, std::max(2.0f, 2.5f * u), raised, raised ? raised_light(a) : lowered_colour(a));
    type_mid(tr(title), sx + 26 * u, sy + 14 * u, Face::kSmall, 2, Weight::kBold, 20 * u, rgb(kGold, 0.95f * a));
    const float by = std::round(sy + head_h - 8 * u);
    const float bh = std::round(static_cast<float>(std::max<size_t>(1, rows.size())) * row_h + 16 * u);
    const SDL_FRect box{sx, by, sw, bh};
    fill_rect(r_, box, rgb(kDeepNavy, 0.88f * a));
    fill_rect(r_, {sx, by, 4 * u, bh}, raised ? raised_colour(a) : lowered_colour(a));
    const InkLog::Region in_box(ink_log(), raised ? "what raised it" : "what lowered it", box);
    if (rows.empty()) {
      text_mid(text_, tr(nothing), sx + 30 * u, by + 8 * u + row_h / 2, Weight::kRegular, 22 * u, rgb(kCream, 0.65f * a));
      return by + bh;
    }
    for (size_t i = 0; i < rows.size(); ++i) {
      const RankView::Row &r = rows[i];
      const float ry = by + 8 * u + static_cast<float>(i) * row_h;
      const float er = ease((t() - 0.15f - 0.04f * static_cast<float>(i)) / 0.4f) * a;
      const std::string amount = rank_amount_text(r.amount);
      const float aw = type_width(amount, Face::kSmall, 2, Weight::kBold, 22 * u);
      const float lx = sx + 30 * u, rx = sx + sw - 26 * u;
      const float text_y = ry + row_h * 0.40f;
      const std::string words =
          elide_end(text_, tr(row_words(v.game, r.cause, raised)), Weight::kRegular, 22 * u, rx - aw - 24 * u - lx);
      text_mid(text_, words, lx, text_y, Weight::kRegular, 22 * u, rgb(kCream, 0.92f * er));
      type_mid(amount, rx - aw, text_y, Face::kSmall, 2, Weight::kBold, 22 * u, SDL_FColor{1, 1, 1, er});
      // Its bar, on the scale both lists share.
      const float track = rx - lx, bar_y = std::round(ry + row_h * 0.78f), bar_h = std::max(3.0f, std::round(5 * u));
      fill_rect(r_, {lx, bar_y, track, bar_h}, rgb(kCream, 0.08f * er));
      const float grow = ease((t() - 0.25f - 0.04f * static_cast<float>(i)) / 0.6f);
      const float bw = most > 0 ? std::max(2.0f, static_cast<float>(r.amount / most) * track * grow) : 0;
      if (raised)
        fill_gradient_h(r_, {lx, bar_y, bw, bar_h}, raised_colour(er), raised_light(er));
      else
        fill_gradient_h(r_, {lx, bar_y, bw, bar_h}, rgb(kTealDark, er), lowered_colour(er));
    }
    return by + bh;
  };
  float end = y;
  if (side) {
    const float cw = std::round((w - gap) / 2);
    const float e1 = section(S::kRankRaised, v.raised, true, S::kRankNothingRaised, x, y, cw);
    const float e2 = section(S::kRankLowered, v.lowered, false, S::kRankNothingLowered, x + cw + gap, y, cw);
    end = std::max(e1, e2);
  } else {
    end = section(S::kRankRaised, v.raised, true, S::kRankNothingRaised, x, y, w);
    end = section(S::kRankLowered, v.lowered, false, S::kRankNothingLowered, x, end + gap, w);
  }
  // What the numbers are, and a recording that stops inside the credit.
  float ny = end + 30 * u;
  std::vector<std::string> notes = {tr(S::kRankScale)};
  if (!v.ended && !(st_ && st_->rank_live)) notes.push_back(tr(S::kRankUnfinished));  // a live credit may go on
  for (const std::string &n : notes)
    for (const std::string &l : text_.wrap(n, Weight::kRegular, 18 * u, w)) {
      text_mid(text_, l, x, ny, Weight::kRegular, 18 * u, rgb(kCream, 0.55f * a));
      ny += 27 * u;
    }
  return ny;
}

void Ui::draw_rank(const UiState &st) {
  const float u = s_, W = static_cast<float>(W_), H = static_cast<float>(H_);
  // After a game over, over the game as it stands; from a page, over the menus' own ground.
  if (stack_.size() <= 1) {
    // Upright, the game is behind most of the page: a veil over all of it, so the words read cleanly.
    draw_frozen_game(st, 0.9f);
    fill_rect(r_, {0, 0, W, H}, rgb(kDeepNavy, 0.45f));
  } else {
    draw_backdrop(0.55f);
  }
  draw_header(tr(S::kRankStory), 170 * u);
  const float left = edge();
  const float e = ease((t() - 0.05f) / 0.45f);
  const std::vector<std::pair<std::string, std::string>> back = {{cap(Nav::kBack), tr(S::kBack)}};
  if (st.rank_reading) {
    draw_rank_panel(tr(S::kRankReading), {tr(S::kRankReadingNote)}, st.rank_progress);
    draw_keys(back);
    return;
  }
  if (!st.rank_problem.empty()) {
    draw_rank_panel(tr(S::kRankStory), {fmt(tr(S::kRankFailed), st.rank_problem)}, -1);
    draw_keys(back);
    return;
  }
  const RankView *vp = rank_view();
  if (!vp || vp->empty()) {
    draw_rank_panel(tr(S::kRankEmptyTitle), {tr(S::kRankEmptyBody)}, -1);
    draw_keys(back);
    return;
  }
  const RankView &v = *vp;
  // Under the title: which credit, how long, how far, the gauge from its start to its end, when it was recorded.
  const float ty = std::round(250 * u);
  {
    std::vector<std::string> parts;
    if (v.credits > 1) parts.push_back(format(tr(S::kRankCreditOf), {std::to_string(v.credit + 1), std::to_string(v.credits)}));
    parts.push_back(clock_of(v, v.to));
    if (!v.stages.empty()) parts.push_back(format(tr(S::kRankReached), {std::to_string(v.stages.back().stage)}));
    parts.push_back(format(tr(S::kRankFromTo), {rank_amount_text(v.start), rank_amount_text(v.end)}));
    if (!st.rank_when.empty()) parts.push_back(st.rank_when);
    auto line = [&] {
      std::string s;
      for (const std::string &p : parts) s += (s.empty() ? "" : "   ·   ") + p;
      return s;
    };
    while (parts.size() > 1 && type_width(line(), Face::kSmall, 2, Weight::kBold, 20 * u) > W - 2 * left) parts.pop_back();
    type_mid(line(), left, ty, Face::kSmall, 2, Weight::kBold, 20 * u, rgb(kCream, 0.72f * e));
    fill_rect(r_, {left - 18 * u, ty + 30 * u, W - 2 * left + 18 * u, 1}, rgb(kCream, 0.18f));
  }
  const float top = std::round(312 * u);
  const float foot = std::round(H - (tall_ ? 140 : 112) * u);
  // A moment's two lines part, and its row grows, as their letters grow on a small screen (least_cap_).
  const float moment_row = std::round(66 * u * grown(16 * u, Weight::kBold));
  const float moments_h = 36 * u + moment_row * static_cast<float>(std::max<size_t>(1, v.top_moments.size()));
  if (!tall_) {
    const float right_w = std::round(std::min(600 * u, W * 0.31f)), gap = std::round(56 * u);
    const float cw = W - 2 * left - right_w - gap;
    const float ch = std::round(foot - top - moments_h - 34 * u);
    draw_rank_chart(v, {left, top + (1 - e) * 24 * u, cw, ch}, e);
    draw_rank_moments(v, left, top + ch + 34 * u, cw, moment_row, e);
    draw_rank_causes(v, left + cw + gap, top - 10 * u, right_w, foot - top + 10 * u, e);
  } else {
    const float cw = W - 2 * left;
    const float ch = std::round(std::min(640 * u, (foot - top) * 0.40f));
    draw_rank_chart(v, {left, top + (1 - e) * 24 * u, cw, ch}, e);
    const float my = top + ch + 34 * u;
    draw_rank_moments(v, left, my, cw, moment_row, e);
    const float cy = my + moments_h + 40 * u;
    draw_rank_causes(v, left, cy, cw, foot - cy, e);
  }
  std::vector<std::pair<std::string, std::string>> keys;
  if (!v.top_moments.empty() && st.rank_watchable)
    keys.push_back({cap(Nav::kConfirm), tr(!st.rank_live   ? S::kRankWatch
                                           : rank_armed() ? S::kRankWatchAgain
                                                          : S::kRankWatchLive)});
  if (v.credits > 1) keys.push_back({"←→", tr(S::kRankCredits)});
  keys.push_back({cap(Nav::kBack), tr(S::kBack)});
  draw_keys(keys);
}

}  // namespace rg
