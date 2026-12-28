// What the menus' pages draw with (ui.h): the game's lettering, the backdrop, the header, the keys along the foot,
// the lists, the settings rows, the tabs and a picture of the game.
#include "ui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <functional>
#include <iterator>
#include <optional>

#include "controls.h"
#include "gadgets.h"
#include "ink_log.h"
#include "replay.h"
#include "states.h"
#include "ui_parts.h"
#include "update.h"
#include "utf8.h"

namespace rg {

using namespace palette;
using namespace ui_parts;

// ---------------------------------------------------------------------------------------------------------------
// Drawing

// A game without the gold numerals (Pink Sweets) sets numbers in its large face, whose 16 x 16 cells hold the same
// digits in chrome.
Face Ui::face_for(Face f) const {
  return f == Face::kNumerals && !art_.type().ok(Face::kNumerals) ? Face::kLarge : f;
}

bool Ui::game_face(const std::string &s, Face f) const {
  f = face_for(f);
  return art_.type().covers(f, cased(s, f));
}

bool Ui::game_face_at(const std::string &s, Face f, int k) const {
  if (!game_face(s, f)) return false;
  if (least_cap_ <= 0) return true;
  const GameType &gt = art_.type();
  f = face_for(f);
  return static_cast<float>((gt.baseline(f) - gt.cap_top(f)) * scale_of(k)) >= least_cap_ - 0.01f;
}

float Ui::row_for(Face f, int k, float row_h) const {
  return std::max(row_h, std::ceil(type_depth(f, k) + 6 * s_));
}

int Ui::scale_of(int k) const { return std::max(1, static_cast<int>(std::lround(static_cast<float>(k) * s_))); }

float Ui::type_depth(Face f, int k) const {
  f = face_for(f);
  const GameType &gt = art_.type();
  if (!gt.ok(f)) return 0;
  return static_cast<float>((gt.baseline(f) + gt.descent(f) - gt.cap_top(f)) * scale_of(k));
}

float Ui::type_descent(Face f, int k) const {
  f = face_for(f);
  return art_.type().ok(f) ? static_cast<float>(art_.type().descent(f) * scale_of(k)) : 0.0f;
}

float Ui::type_width(const std::string &s, Face f, int k, Weight w, float px) const {
  f = face_for(f);
  if (game_face_at(s, f, k)) return art_.type().width(cased(s, f), f, scale_of(k));
  return text_.width(s, w, px);
}

float Ui::type_mid(const std::string &s, float x, float cy, Face f, int k, Weight w, float px, SDL_FColor c) {
  f = face_for(f);
  if (game_face_at(s, f, k)) {
    const GameType &gt = art_.type();
    const int kk = scale_of(k);
    // The middle of the line's whole depth, from the capitals' top to the foot of the tails below the line, so a
    // line keeps its place whatever letters it holds and its tails stay as clear of a band's edge as its capitals.
    const float mid =
        (static_cast<float>(gt.cap_top(f)) + static_cast<float>(gt.baseline(f) + gt.descent(f))) / 2;
    return art_.type().draw(cased(s, f), x, cy - mid * static_cast<float>(kk), f, kk, c);
  }
  return text_mid(text_, s, x, cy, w, px, c);
}

float Ui::type_base(const std::string &s, float x, float base, Face f, int k, Weight w, float px, SDL_FColor c) {
  f = face_for(f);
  if (game_face_at(s, f, k)) {
    const int kk = scale_of(k);
    return art_.type().draw(cased(s, f), x, base - static_cast<float>(art_.type().baseline(f) * kk), f, kk, c);
  }
  return text_.draw(s, x, base, w, px, c);
}

int Ui::fit_scale(const std::vector<std::string> &all, Face f, int k, float max_w) const {
  while (k > 1) {
    bool fits = true;
    for (const std::string &s : all) fits = fits && type_width(s, f, k, Weight::kBold, 1) <= max_w;
    if (fits) break;
    --k;
  }
  return k;
}

std::vector<std::string> Ui::wrap_type(const std::string &s, Face f, int k, float max_w) const {
  if (!game_face_at(s, f, k)) return {s};
  std::vector<std::string> lines;
  std::string line;
  size_t at = 0;
  while (at <= s.size()) {
    size_t end = s.find(' ', at);
    if (end == std::string::npos) end = s.size();
    const std::string word = s.substr(at, end - at);
    at = end + 1;
    if (word.empty()) continue;
    const std::string longer = line.empty() ? word : line + " " + word;
    if (line.empty() || type_width(longer, f, k, Weight::kBold, 1) <= max_w) {
      line = longer;
    } else {
      lines.push_back(line);
      line = word;
    }
  }
  if (!line.empty()) lines.push_back(line);
  if (lines.empty()) lines.push_back(s);
  return lines;
}

float Ui::draw_arrows(float x, float cy, bool vertical, SDL_FColor c) {
  const float u = s_, sz = 7 * u, lw = std::max(2.0f, 3 * u);
  if (vertical) {
    // Up, then down.
    thick_line(r_, x, cy - 2 * u, x + sz, cy - 2 * u - sz * 0.8f, lw, c);
    thick_line(r_, x + sz, cy - 2 * u - sz * 0.8f, x + 2 * sz, cy - 2 * u, lw, c);
    thick_line(r_, x + 2 * sz + 8 * u, cy - sz * 0.4f, x + 3 * sz + 8 * u, cy + sz * 0.4f, lw, c);
    thick_line(r_, x + 3 * sz + 8 * u, cy + sz * 0.4f, x + 4 * sz + 8 * u, cy - sz * 0.4f, lw, c);
    return x + 4 * sz + 8 * u;
  }
  chevron(r_, x, cy, sz, lw, -1, c);
  chevron(r_, x + 2 * sz + 4 * u, cy, sz, lw, +1, c);
  return x + 2 * sz + 4 * u;
}

float Ui::piece_scale(const char *name, float max_w, float max_h) const {
  int w = 0, h = 0;
  if (!art_.get(name, &w, &h) || w == 0 || h == 0) return 0;
  return std::max(1.0f, std::floor(std::min(max_w / static_cast<float>(w), max_h / static_cast<float>(h))));
}

void Ui::draw_piece(const char *name, float cx, float top, int scale, float alpha, bool shadow, bool frame) {
  int w = 0, h = 0;
  SDL_Texture *tex = art_.get(name, &w, &h);
  if (!tex || alpha <= 0.001f) return;
  const float dw = static_cast<float>(w * scale), dh = static_cast<float>(h * scale);
  const SDL_FRect dst{std::round(cx - dw / 2), std::round(top), dw, dh};
  if (shadow) {
    // A soft shadow: the piece's own outline in black, drawn at small offsets around a drop.
    SDL_SetTextureColorModFloat(tex, 0, 0, 0);
    const float u = s_;
    for (int k = 0; k < 8; ++k) {
      const float a = static_cast<float>(k) / 8 * 6.2831853f;
      SDL_SetTextureAlphaModFloat(tex, 0.06f * alpha);
      const SDL_FRect d{dst.x + std::cos(a) * 9 * u + 6 * u, dst.y + std::sin(a) * 9 * u + 14 * u, dw, dh};
      SDL_RenderTexture(r_, tex, nullptr, &d);
    }
    SDL_SetTextureColorModFloat(tex, 1, 1, 1);
  }
  if (frame) {
    // A deep mat and a thin cream rule around a rectangular picture.
    const float m = std::round(10 * s_);
    fill_rect(r_, {dst.x - m, dst.y - m, dw + 2 * m, dh + 2 * m}, rgb(kDeepNavy, 0.85f * alpha));
    stroke_rect(r_, {dst.x - m, dst.y - m, dw + 2 * m, dh + 2 * m}, std::max(1.0f, std::round(1.5f * s_)),
                rgb(kCream, 0.35f * alpha));
  }
  SDL_SetTextureAlphaModFloat(tex, alpha);
  SDL_RenderTexture(r_, tex, nullptr, &dst);
  SDL_SetTextureAlphaModFloat(tex, 1);
}

void Ui::draw_backdrop(float dim) {
  const float W = static_cast<float>(W_), H = static_cast<float>(H_), u = s_;
  const float art_a = art_.ok() ? ease((now_ - art_.appeared_at) / 0.9f) : 0.0f;
  // Until the game's art is there, plain night, flat: nothing the program draws stands in for the art.
  if (art_a < 1) fill_rect(r_, {0, 0, W, H}, rgb(kBackNight));
  if (!st_ || !st_->game) return;
  if (tall_) {
    // Upright: the sky across the top at a whole-number scale wider than the screen, the rose high and in the middle,
    // its foot fading into night, where the words are; it settles into place from above as it appears.
    if (SDL_Texture *sky = art_.sky_soft(); sky && art_a > 0) {
      const int k = std::max(1, static_cast<int>(std::ceil(W * 1.25f / 240.0f)));
      const float side = 240.0f * static_cast<float>(k);
      const float drift = std::round((1 - ease((now_ - art_.appeared_at) / 2.4f)) * 28 * u);
      const float x0 = std::round((W - side) / 2), y0 = -std::round(side * 0.10f) - drift;
      const float foot = y0 + side;
      if (foot < H) fill_rect(r_, {0, foot - 1, W, H - foot + 1}, rgb(kBackNight, art_a));
      SDL_SetTextureAlphaModFloat(sky, art_a);
      const SDL_FRect dst{x0, y0, side, side};
      SDL_RenderTexture(r_, sky, nullptr, &dst);
      SDL_SetTextureAlphaModFloat(sky, 1);
      fill_gradient_v(r_, {0, foot - 360 * u, W, 360 * u}, rgb(kBackNight, 0), rgb(kBackNight, art_a));
    }
    // Night over all of it, as over the words' side of a wide screen: upright the words go across the whole width
    // from the top, so the rose shows through a veil there (the heading and first lines read against it) and the
    // night closes in below it.
    fill_gradient_v(r_, {0, 0, W, std::round(H * 0.48f)}, rgb(kNight, 0.70f), rgb(kNight, 0.80f));
    fill_rect(r_, {0, std::round(H * 0.48f), W, H - std::round(H * 0.48f)}, rgb(kNight, 0.80f));
    fill_gradient_v(r_, {0, H * 0.78f, W, H * 0.22f}, rgb(kDusk, 0), rgb(kDusk, 0.70f));
    fill_gradient_v(r_, {0, 0, W, H * 0.08f}, rgb(kShade, 0.40f), rgb(kShade, 0));
    if (dim > 0) fill_rect(r_, {0, 0, W, H}, rgb(kDeepNavy, dim));
    return;
  }
  if (SDL_Texture *sky = art_.sky_soft(); sky && art_a > 0) {
    // The title screen's sky, as the poster has it: the huge pale rose in the crimson sky with its dark cloud, at a
    // whole-number scale that fills the height, standing at the right; smoothed, not blurred, so it stays a picture.
    // To its left plain night, the picture's left edge fading into it (nothing of the picture is stretched). It
    // settles into place as it appears, slower than what stands before it, for depth; then it rests, so a menu left
    // alone is still and the program draws nothing.
    const int k = std::max(1, static_cast<int>(std::ceil(H * 1.3f / 240.0f)));
    const float side = 240.0f * static_cast<float>(k);
    const float drift = std::round((1 - ease((now_ - art_.appeared_at) / 2.4f)) * 28 * u);
    const float x0 = W - side + 120 * u + drift, y0 = -std::round(side * 0.04f);
    if (x0 > 0) fill_rect(r_, {0, 0, x0 + 1, H}, rgb(kBackNight, art_a));
    SDL_SetTextureAlphaModFloat(sky, art_a);
    const SDL_FRect dst{x0, y0, side, side};
    SDL_RenderTexture(r_, sky, nullptr, &dst);
    SDL_SetTextureAlphaModFloat(sky, 1);
    if (x0 > 0) fill_gradient_h(r_, {x0, 0, 300 * u, H}, rgb(kBackNight, art_a), rgb(kBackNight, 0));
  }
  // Night toward the left, where the words are, and at the foot; the sky stays crimson where it shows.
  fill_rect(r_, {0, 0, std::round(W * 0.30f), H}, rgb(kNight, 0.80f));
  fill_gradient_h(r_, {std::round(W * 0.30f), 0, W * 0.42f, H}, rgb(kNight, 0.80f), rgb(kNight, 0));
  fill_gradient_v(r_, {0, H * 0.62f, W, H * 0.38f}, rgb(kDusk, 0), rgb(kDusk, 0.70f));
  fill_gradient_v(r_, {0, 0, W, H * 0.14f}, rgb(kShade, 0.40f), rgb(kShade, 0));
  if (dim > 0) fill_rect(r_, {0, 0, W, H}, rgb(kDeepNavy, dim));
}

void Ui::draw_header(const std::string &title, float y) {
  const float u = s_, left = edge();
  const float e = ease(t() / 0.5f);
  // The program's name small, with a gold rule; the page's title large, in the game's chrome letters.
  draw_header_name(y, e);
  const int k = fit_scale({title}, Face::kLarge, 4, static_cast<float>(W_) - 2 * left);
  type_base(title, left - (1 - e) * 40 * u, y, Face::kLarge, k, Weight::kDisplay, 74 * u, rgb(kCream, e));
}

void Ui::draw_header_name(float y, float alpha) {
  const float u = s_, left = edge();
  // On a small screen the name is set in the shipped letters, at the least size: it stands a little higher, clear of
  // the title's tall first letter.
  const float lift = game_face_at("ROSE GARDEN", Face::kSmall, 2)
                         ? 0.0f
                         : std::round(0.5f * (text_.shown_px(Weight::kBold, 19 * u) - 19 * u) + 4 * u);
  fill_rect(r_, {left, y - 86 * u - lift, 44 * u, std::max(1.0f, std::round(2 * u))}, rgb(kGold, 0.95f * alpha));
  type_mid("ROSE GARDEN", left + 60 * u, y - 85 * u - lift, Face::kSmall, 2, Weight::kBold, 19 * u, rgb(kCream, 0.8f * alpha));
}

std::string Ui::cap(Nav n) const {
  const bool pad = pad_in_use();
  switch (n) {
    case Nav::kConfirm: return pad ? "A" : "Enter";
    case Nav::kBack: return pad ? "B" : "Esc";
    // While the replay board's name or code is typed, Q and E are letters typed: Page Up and Page Down change the tab
    // there (app_events.cpp), and are the keys shown.
    case Nav::kPrevTab: return pad ? "LB" : typing_keeps_arrows() ? "PgUp" : "Q";
    case Nav::kNextTab: return pad ? "RB" : typing_keeps_arrows() ? "PgDn" : "E";
    case Nav::kAlt: return pad ? "Y" : "Tab";
    case Nav::kAdd: return pad ? "X" : "Shift+Enter";
    case Nav::kUp:
    case Nav::kDown: return "↑↓";
    case Nav::kLeft:
    case Nav::kRight: return "←→";
  }
  return {};
}

void Ui::draw_keys(const std::vector<std::pair<std::string, std::string>> &keys, float left_px, float gap_px,
                   float max_w) {
  if (under_) return;  // a page under a dialog: the dialog's keys are the ones
  if (tall_) {
    draw_keys_tall(keys, left_px == 140 ? edge() / s_ : left_px, gap_px, max_w);
    return;
  }
  const float u = s_, left = std::round(left_px * u), ky = std::round(static_cast<float>(H_) - 64 * u);
  const float e = ease((t() - 0.15f) / 0.5f);
  // The key's name in gold and what it does in cream, both in the play screen's own small letters: at three times
  // their size, or two where the line would not fit its room.
  auto line = [&](int k, bool draw) {
    float kx = left;
    for (const auto &[key, what] : keys) {
      const bool arrows = key == "↑↓" || key == "←→";
      float end;
      if (arrows)
        end = draw ? draw_arrows(kx, ky, key == "↑↓", rgb(kGold, e)) : kx + (key == "↑↓" ? 36 : 22) * u;
      else
        end = draw ? type_mid(key, kx, ky, Face::kSmall, k, Weight::kBold, 22 * u, rgb(kGold, e))
                   : kx + type_width(key, Face::kSmall, k, Weight::kBold, 22 * u);
      end = draw ? type_mid(what, end + 14 * u, ky, Face::kSmall, k, Weight::kRegular, 24 * u, rgb(kCream, 0.9f * e))
                 : end + 14 * u + type_width(what, Face::kSmall, k, Weight::kRegular, 24 * u);
      if (draw) {
        // The key and its words are a button for the mouse.
        Nav which = Nav::kConfirm;
        for (const Nav n : {Nav::kConfirm, Nav::kBack, Nav::kPrevTab, Nav::kNextTab, Nav::kAlt, Nav::kAdd})
          if (cap(n) == key) which = n;
        if (!arrows) hits_.push_back({{kx, ky - 22 * u, end - kx, 44 * u}, 4, static_cast<int>(which)});
      }
      kx = end + gap_px * u;
    }
    return kx - gap_px * u - left;
  };
  const float room = max_w > 0 ? max_w : static_cast<float>(W_) - left - 120 * u;
  const float keys_end = left + line(line(3, false) <= room ? 3 : 2, true);
  // A short note (a locked entry chosen), fading after a few seconds, at the right of the same line, in the lane the
  // keys leave: in two smaller lines where one is too long for it, and above the line only where the keys leave
  // almost nothing (that lands on the page; a page with a long key line leaves the lane, as the replays page does).
  const float age = now_ - toast_t0_;
  if (!toast_.empty() && age < 3.2f) {
    const float a = clamp01(age / 0.15f) * clamp01((3.2f - age) / 0.5f);
    const float right = static_cast<float>(W_) - 140 * u, lane = right - (keys_end + 84 * u);
    float px = 24 * u;
    std::vector<std::string> lines{toast_};
    float tw = text_.width(toast_, Weight::kRegular, px);
    float ty = ky;
    if (tw > lane && lane >= 300 * u) {
      // Two lines, broken at the space nearest the middle.
      px = 21 * u;
      const size_t mid = toast_.size() / 2;
      auto from_mid = [mid](size_t i) { return i > mid ? i - mid : mid - i; };
      size_t best = std::string::npos;
      for (size_t i = toast_.find(' '); i != std::string::npos; i = toast_.find(' ', i + 1))
        if (best == std::string::npos || from_mid(i) < from_mid(best)) best = i;
      if (best != std::string::npos) lines = {toast_.substr(0, best), toast_.substr(best + 1)};
      // Where halves are still too long for a narrow lane (a long key line, as the replays page's), as many lines
      // as it takes, three at most, so the note is read whole rather than cut.
      bool wide = false;
      for (const std::string &l : lines) wide = wide || text_.width(l, Weight::kRegular, px) > lane + 1;
      if (wide) {
        std::vector<std::string> w = text_.wrap(toast_, Weight::kRegular, px, lane);
        if (w.size() > 3) {
          std::string rest;
          for (size_t i = 2; i < w.size(); ++i) rest += (i > 2 ? " " : "") + w[i];
          w.resize(2);
          w.push_back(rest);
        }
        if (!w.empty()) lines = w;
      }
      tw = 0;
      for (std::string &l : lines) {
        l = elide_end(text_, l, Weight::kRegular, px, lane + 1);
        tw = std::max(tw, text_.width(l, Weight::kRegular, px));
      }
    } else if (tw > lane) {
      ty = std::round(ky - 60 * u);
    }
    const float pitch = std::round((lines.size() > 2 ? 25 : 27) * u), x = right - tw;
    const float h = lines.size() > 2 ? 100 * u : lines.size() > 1 ? 88 * u : 60 * u;
    fill_gradient_h(r_, {x - 160 * u, ty - h / 2, static_cast<float>(W_) - x + 160 * u, h}, rgb(kDeepNavy, 0),
                    rgb(kDeepNavy, 0.9f * a));
    padlock(r_, x - 30 * u, ty - 5 * u, u, rgb(kGold, a));
    float ly = ty - pitch * 0.5f * static_cast<float>(lines.size() - 1);
    for (const std::string &l : lines) {
      text_mid(text_, l, x, std::round(ly), Weight::kRegular, px, rgb(kCream, 0.92f * a));
      ly += pitch;
    }
  }
}

void Ui::draw_keys_tall(const std::vector<std::pair<std::string, std::string>> &keys, float left_px, float gap_px,
                        float max_w) {
  // As along a wide screen's foot, but where the line is longer than the room it goes on in a second row above it,
  // rather than off the screen.
  const float u = s_, left = std::round(left_px * u), foot = std::round(static_cast<float>(H_) - 64 * u);
  const float e = ease((t() - 0.15f) / 0.5f);
  const float room = max_w > 0 ? max_w : static_cast<float>(W_) - left - edge();
  auto width_of = [&](const std::pair<std::string, std::string> &kw, int k) {
    const auto &[key, what] = kw;
    const float kwid = key == "↑↓" ? 36 * u : key == "←→" ? 22 * u : type_width(key, Face::kSmall, k, Weight::kBold, 22 * u);
    return kwid + 14 * u + type_width(what, Face::kSmall, k, Weight::kRegular, 24 * u);
  };
  int k = 3;
  float all = 0;
  for (const auto &kw : keys) all += width_of(kw, 3) + gap_px * u;
  if (all - gap_px * u > room) k = 2;
  // The rows, filled in order.
  std::vector<std::vector<size_t>> rows(1);
  float x = 0;
  for (size_t i = 0; i < keys.size(); ++i) {
    const float wk = width_of(keys[i], k);
    if (!rows.back().empty() && x + wk > room) {
      rows.emplace_back();
      x = 0;
    }
    rows.back().push_back(i);
    x += wk + gap_px * u;
  }
  const float pitch = std::round(48 * u);
  for (size_t r = 0; r < rows.size(); ++r) {
    const float ky = foot - pitch * static_cast<float>(rows.size() - 1 - r);
    float kx = left;
    for (const size_t i : rows[r]) {
      const auto &[key, what] = keys[i];
      const bool arrows = key == "↑↓" || key == "←→";
      float end = arrows ? draw_arrows(kx, ky, key == "↑↓", rgb(kGold, e))
                         : type_mid(key, kx, ky, Face::kSmall, k, Weight::kBold, 22 * u, rgb(kGold, e));
      end = type_mid(what, end + 14 * u, ky, Face::kSmall, k, Weight::kRegular, 24 * u, rgb(kCream, 0.9f * e));
      Nav which = Nav::kConfirm;
      for (const Nav n : {Nav::kConfirm, Nav::kBack, Nav::kPrevTab, Nav::kNextTab, Nav::kAlt, Nav::kAdd})
        if (cap(n) == key) which = n;
      if (!arrows) hits_.push_back({{kx, ky - 22 * u, end - kx, 44 * u}, 4, static_cast<int>(which)});
      kx = end + gap_px * u;
    }
  }
  // A short note (a locked entry chosen), fading after a few seconds, over the keys at the right.
  const float age = now_ - toast_t0_;
  if (!toast_.empty() && age < 3.2f) {
    const float a = clamp01(age / 0.15f) * clamp01((3.2f - age) / 0.5f);
    const float px = 24 * u, ky = foot - pitch * static_cast<float>(rows.size());
    const float tw = std::min(text_.width(toast_, Weight::kRegular, px), static_cast<float>(W_) - 2 * edge() - 40 * u);
    const float tx = static_cast<float>(W_) - edge() - tw;
    fill_gradient_h(r_, {tx - 160 * u, ky - 30 * u, static_cast<float>(W_) - tx + 160 * u, 60 * u}, rgb(kDeepNavy, 0),
                    rgb(kDeepNavy, 0.9f * a));
    padlock(r_, tx - 30 * u, ky - 5 * u, u, rgb(kGold, a));
    text_mid(text_, elide_end(text_, toast_, Weight::kRegular, px, tw + 1), tx, ky, Weight::kRegular, px,
             rgb(kCream, 0.92f * a));
  }
}

// A vertical list with the grey-teal band carrying the selected entry, the band sliding to it. The entries are set in
// the game's chrome letters at scale `k` (or the shipped face at `px` where those cannot set them).
void Ui::draw_list(const std::vector<Item> &list, Page p, float x, float y, float row_h, float band_w, int k, float px,
                   bool emblem, float label_w, float inset) {
  const float u = s_, in = inset >= 0 ? inset : 6 * u;
  const int sel = selection(p);
  float &anim = sel_anim_.try_emplace(p, static_cast<float>(sel)).first->second;
  const float dt = std::clamp(now_ - last_now_, 0.0f, 0.1f);
  anim += (static_cast<float>(sel) - anim) * (1 - std::exp(-dt * 16));
  const float shake = now_ - shake_t0_ < 0.3f ? std::sin((now_ - shake_t0_) * 60) * 7 * u * (1 - (now_ - shake_t0_) / 0.3f) : 0;
  // The band.
  {
    const float by = std::round(y + anim * row_h), e = ease(t() / 0.45f);
    const float bw = band_w * e;
    fill_gradient_v(r_, {0, by + in, bw, row_h - 2 * in}, rgb(kTealLight, 0.95f), rgb(kTealDark, 0.95f));
    fill_rect(r_, {0, by + in, bw, std::max(1.0f, 1.5f * u)}, rgb(kTealRule, 0.6f));
    fill_rect(r_, {bw - 4 * u, by + in, 4 * u, row_h - 2 * in}, rgb(kCrimson, e));
    int ew = 0, eh = 0;
    if (emblem && art_.get("emblem", &ew, &eh)) {
      const int ke = std::max(1, static_cast<int>(std::floor((row_h - 6 * u) / static_cast<float>(eh))));
      draw_piece("emblem", x - 26 * u - static_cast<float>(ew * ke) / 2, by + (row_h - static_cast<float>(eh * ke)) / 2,
                 ke, e, false);
    }
    // Without the game's emblem (before the art is there) the band alone marks the entry: nothing drawn stands in
    // for it.
  }
  {
    // One scale for the whole list, the largest up to `k` at which every entry fits on the band: as wide as its room,
    // and as deep as the band with a margin above the capitals and below the tails.
    std::vector<std::string> labels;
    for (const Item &it : list) labels.push_back(tr(it.label));
    k = fit_scale(labels, Face::kLarge, k, label_w);
    while (k > 1 && type_depth(Face::kLarge, k) > row_h - 2 * in - 8 * u + 0.5f) --k;
  }
  for (size_t i = 0; i < list.size(); ++i) {
    const Item &it = list[i];
    const float e = ease((t() - 0.04f * static_cast<float>(i)) / 0.45f);
    const bool on = static_cast<int>(i) == sel;
    const float ry = y + static_cast<float>(i) * row_h, cy = std::round(ry + row_h / 2);
    const float xx = x + (1 - e) * -50 * u + (on ? 10 * u + shake : 0);
    const bool locked = it.kind == K::kLocked;
    // Locked entries are simply dim, with a small lock.
    const float a = (locked ? 0.36f : on ? 1.0f : 0.72f) * e;
    const SDL_FColor ink = on ? SDL_FColor{1, 1, 1, a} : rgb(kCream, a);
    const float end = type_mid(tr(it.label), xx, cy, Face::kLarge, k, on ? Weight::kBold : Weight::kRegular, px, ink);
    if (locked) padlock(r_, end + 16 * u, cy - 5 * u, u, rgb(kCream, 0.42f * e));
    hits_.push_back({{0, ry, std::max(band_w, end - 0 + 160 * u), row_h}, 0, static_cast<int>(i)});
  }
}

void Ui::draw_bullet_still(float x0, float x1, float cy, float row_h, bool on, float alpha) {
  bullet_still_rect_ = {};
  SDL_Texture *tex = st_ ? st_->bullet_still : nullptr;
  if (!tex) return;
  const float u = s_;
  float tw = 0, th = 0;
  SDL_GetTextureSize(tex, &tw, &th);
  // The game's pixels at a whole scale, two of the screen's for one at 1080 lines, as tall as the row allows, set
  // against the value; the middle of the picture where it is cut.
  const float h = std::round(row_h - 16 * u);
  int k = std::max(1, static_cast<int>(std::round(2 * u)));
  while (k > 1 && h / static_cast<float>(k) < 14) --k;
  const float room = std::min(x1 - x0, std::round(240 * u));
  if (room < 60 * u || h < 10) return;
  const float sh = std::min(th, std::floor(h / static_cast<float>(k)));
  const float sw = std::min(tw, std::floor(room / static_cast<float>(k)));
  const SDL_FRect src{std::floor((tw - sw) / 2), std::floor((th - sh) / 2), sw, sh};
  const float kf = static_cast<float>(k);
  const SDL_FRect dst{std::round(x1 - sw * kf), std::round(cy - sh * kf / 2), sw * kf, sh * kf};
  // On a dark plate in a thin frame, as the key caps are set: gold on the selected row.
  const float b = std::max(1.0f, std::round(1.5f * u));
  fill_rect(r_, {dst.x - 2 * b, dst.y - 2 * b, dst.w + 4 * b, dst.h + 4 * b}, rgb(kDeepNavy, 0.95f * alpha));
  SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_NEAREST);
  SDL_SetTextureAlphaModFloat(tex, alpha);
  SDL_RenderTexture(r_, tex, &src, &dst);
  SDL_SetTextureAlphaModFloat(tex, 1);
  stroke_rect(r_, {dst.x - 2 * b, dst.y - 2 * b, dst.w + 4 * b, dst.h + 4 * b}, b,
              rgb(on ? kGold : kCream, (on ? 0.9f : 0.3f) * alpha));
  if (st_->bullet_still_sample) {
    // Not the game's bullets yet: said in the picture's corner, as the close-up's caption is set.
    const std::string cap = tr(S::kEnemyBulletsSample);
    const float cw = std::round(type_width(cap, Face::kSmall, 2, Weight::kBold, 15 * u) + 14 * u);
    const float ch = std::round(std::min(22 * u, dst.h));
    // On a small screen the word is set larger than the corner holds: then it stands before the picture, on the row,
    // where there is room for it.
    const bool larger = !game_face_at(cap, Face::kSmall, 2) && text_.shown_px(Weight::kBold, 15 * u) > 16 * u;
    const float bx = std::round(dst.x - 2 * b - 10 * u - cw);
    if (larger && bx >= x0) {
      type_mid(cap, bx + 7 * u, cy, Face::kSmall, 2, Weight::kBold, 15 * u, rgb(kGold, alpha));
    } else {
      fill_rect(r_, {dst.x, dst.y + dst.h - ch, std::min(cw, dst.w), ch}, rgb(kPlate, 0.9f * alpha));
      type_mid(cap, dst.x + 7 * u, dst.y + dst.h - ch / 2, Face::kSmall, 2, Weight::kBold, 15 * u, rgb(kGold, alpha));
    }
  }
  bullet_still_rect_ = dst;
}

void Ui::draw_rows(const std::vector<Item> &list, float x, float y, float w, float row_h) {
  bullet_still_rect_ = {};
  const float u = s_;
  const int sel = selection(Page::kSettings);
  float &anim = sel_anim_.try_emplace(Page::kSettings, static_cast<float>(sel)).first->second;
  const float dt = std::clamp(now_ - last_now_, 0.0f, 0.1f);
  anim += (static_cast<float>(sel) - anim) * (1 - std::exp(-dt * 16));
  const float shake = now_ - shake_t0_ < 0.3f ? std::sin((now_ - shake_t0_) * 60) * 6 * u * (1 - (now_ - shake_t0_) / 0.3f) : 0;
  const float pad = 20 * u;
  // The panel, and the band on the selected row.
  fill_rect(r_, {x, y, w, row_h * static_cast<float>(list.size()) + 2 * pad}, rgb(kDeepNavy, 0.80f));
  const InkLog::Region in_panel(ink_log(), "the settings rows", {x, y, w, row_h * static_cast<float>(list.size()) + 2 * pad});
  {
    const float by = std::round(y + pad + anim * row_h);
    fill_gradient_v(r_, {x, by, w, row_h}, rgb(kTealLight, 0.92f), rgb(kTealDark, 0.92f));
    fill_rect(r_, {x, by, 5 * u, row_h}, rgb(kCrimson, 1));
  }
  for (size_t i = 0; i < list.size(); ++i) {
    const Item &it = list[i];
    const bool on = static_cast<int>(i) == sel;
    const float ry = y + pad + static_cast<float>(i) * row_h, cy = std::round(ry + row_h / 2);
    const float e = ease((t() - 0.03f * static_cast<float>(i)) / 0.4f);
    const bool locked = it.kind == K::kLocked;
    // A row that does nothing as things are (the filter's strength with no filter) is dim, but can still be set.
    const bool idle = (it.id == kIdStrength && set_.filter == Filter::kOff) || gadget_row_idle(it.id);
    const float a = (locked ? 0.38f : idle ? (on ? 0.62f : 0.42f) : on ? 1.0f : 0.80f) * e;
    const SDL_FColor ink = on ? SDL_FColor{1, 1, 1, a} : rgb(kCream, a);
    const float lx = x + 40 * u + (on ? shake : 0);
    if (i) fill_rect(r_, {x + 30 * u, ry, w - 60 * u, 1}, rgb(kCream, 0.07f));
    const float label_end =
        type_mid(tr(it.label), lx, cy, Face::kLarge, 2, on ? Weight::kBold : Weight::kRegular, 31 * u, ink);
    hits_.push_back({{x, ry, w, row_h}, 0, static_cast<int>(i)});
    const float rx = x + w - 40 * u;  // values end here
    const float vpx = 28 * u;
    switch (it.kind) {
      case K::kKey: {
        // The key and the pad button in gold, as the key hints are set; while it waits for a new one, says so.
        if (capture_) {
          // In the room right of the row's name: the play screen's letters at three times their size, or two, or
          // (where those cannot set it) the shipped face as large as fits.
          const float pulse = 0.65f + 0.35f * std::cos((now_ - capture_t0_) * 5.0f);
          const std::string v = tr(S::kPressKey);
          // Set on a dark plate, so it reads on the selected row's pale ground; the plate's frame pulses.
          const float pad = 16 * u;
          const float room = rx + 6 * u - pad - (label_end + 28 * u);
          int k = 3;
          float px = 24 * u;
          while (k > 2 && type_width(v, Face::kSmall, k, Weight::kBold, px) > room) --k;
          while (px > 12 * u && type_width(v, Face::kSmall, k, Weight::kBold, px) > room) px -= 1 * u;
          const float vw = type_width(v, Face::kSmall, k, Weight::kBold, px);
          const SDL_FRect plate{std::round(rx + 6 * u - vw - pad), cy - std::round(22 * u), std::round(vw + 2 * pad),
                                std::round(44 * u)};
          fill_rect(r_, plate, rgb(kDeepNavy, 0.94f * e));
          stroke_rect(r_, plate, std::max(1.0f, std::round(1.5f * u)), rgb(kGold, pulse * e));
          type_mid(v, rx + 6 * u - vw, cy, Face::kSmall, k, Weight::kBold, px, rgb(kGold, e));
          capture_fits_ = vw <= room;
        } else {
          const Binding &b = set_.controls.bind[bind_index(Sys::kScreenshot)];
          std::vector<std::string> shown;
          // With a pad in use, its buttons alone where it has one (a handheld has no keyboard to look for).
          if (!pad_in_use() || b.pad.empty())
            for (const std::string &k : b.keys) shown.push_back(key_label(k));
          for (const std::string &k : b.pad) shown.push_back(pad_label(k));
          float vx = rx + 6 * u;
          for (auto v = shown.rbegin(); v != shown.rend(); ++v) {
            const float vw = type_width(*v, Face::kSmall, 3, Weight::kBold, 24 * u);
            vx -= vw;
            // A keycap: a thin cream frame around the name.
            stroke_rect(r_, {std::round(vx - 12 * u), cy - std::round(20 * u), std::round(vw + 24 * u), std::round(40 * u)},
                        std::max(1.0f, std::round(1.5f * u)), rgb(kCream, (on ? 0.55f : 0.3f) * e));
            type_mid(*v, vx, cy, Face::kSmall, 3, Weight::kBold, 24 * u, rgb(kGold, (on ? 1.0f : 0.8f) * e));
            vx -= 44 * u;
          }
          if (shown.empty()) {
            const std::string v = tr(S::kKeyNone);
            type_mid(v, rx - type_width(v, Face::kLarge, 2, Weight::kBold, vpx), cy, Face::kLarge, 2, Weight::kBold, vpx, ink);
          }
        }
        break;
      }
      case K::kChoice:
      case K::kToggle: {
        // The value between two chevrons, bright on the selected row. A screen's long name is shortened to the room
        // right of the row's name.
        // (In the program's own face where the game's is too wide for it, and shortened only if that is too.)
        std::string v = row_value(it.label);
        bool plain = false;
        if (it.id == kIdScreen || it.id == kIdGadgetScreen || it.id == kIdGhost) {
          // A ghost file's name is shortened in its middle, keeping its end.
          const float room = rx - 50 * u - (label_end + 48 * u);
          if (type_width(v, Face::kLarge, 2, Weight::kBold, vpx) > room) {
            if (it.id == kIdScreen)
              v = screen_value(room);
            else if (it.id == kIdGadgetScreen)
              v = gadget_screen_value(room);
            else
              v = elide_mid(text_, v, Weight::kBold, vpx, room);
            plain = true;
          }
        }
        const float vw = plain ? text_.width(v, Weight::kBold, vpx) : type_width(v, Face::kLarge, 2, Weight::kBold, vpx);
        if (it.id == kIdEnemyBullets) {
          // Set against the widest of the three values, so the picture stays in place as the choice changes.
          float widest = vw;
          for (const S name : kBulletNames)
            widest = std::max(widest, type_width(tr(name), Face::kLarge, 2, Weight::kBold, vpx));
          draw_bullet_still(label_end + 28 * u, rx - widest - 62 * u, cy, row_h, on, e);
        }
        const float arrows = on ? 1.0f : 0.35f;
        chevron(r_, rx - vw - 34 * u, cy, 9 * u, std::max(2.0f, 3 * u), -1, rgb(kGold, arrows * e));
        if (plain)
          text_mid(text_, v, rx - vw - 16 * u, cy, Weight::kBold, vpx, ink);
        else
          type_mid(v, rx - vw - 16 * u, cy, Face::kLarge, 2, Weight::kBold, vpx, ink);
        chevron(r_, rx + 6 * u, cy, 9 * u, std::max(2.0f, 3 * u), +1, rgb(kGold, arrows * e));
        hits_.push_back({{rx - vw - 60 * u, ry, 40 * u, row_h}, 2, static_cast<int>(i)});
        hits_.push_back({{rx - 10 * u, ry, 40 * u, row_h}, 3, static_cast<int>(i)});
        break;
      }
      case K::kSlider: {
        const Slider sl = slider(it.id);
        const std::string v = std::to_string(sl.value) + "%";
        const float vw = 150 * u, tw = 280 * u, tx = std::round(rx - vw - tw);
        const float f = static_cast<float>(sl.value - sl.lo) / static_cast<float>(sl.hi - sl.lo);
        const float th = std::max(2.0f, std::round(4 * u));
        const float sa = idle ? 0.5f : 1.0f;
        fill_rect(r_, {tx, cy - th / 2, tw, th}, rgb(kCream, 0.18f * e));
        fill_rect(r_, {tx, cy - th / 2, std::round(tw * f), th}, rgb(kPaleRose, sa * e));
        if (it.id == kIdBrightness || it.id == kIdGameVolume) {
          // Where the picture is as the board made it, or the game as loud as the others.
          const float mx = std::round(tx + tw * (100.0f - static_cast<float>(sl.lo)) / static_cast<float>(sl.hi - sl.lo));
          fill_rect(r_, {mx - std::round(u), cy - std::round(9 * u), std::max(1.0f, std::round(2 * u)), std::round(18 * u)},
                    rgb(kCream, 0.45f * e));
        }
        const float kw = std::round((on ? 8 : 6) * u), kh = std::round((on ? 30 : 24) * u);
        fill_rect(r_, {std::round(tx + tw * f - kw / 2), cy - kh / 2, kw, kh}, rgb(kGold, sa * e));
        type_mid(v, rx - type_width(v, Face::kLarge, 2, Weight::kBold, vpx), cy, Face::kLarge, 2, Weight::kBold, vpx,
                 ink);
        hits_.push_back({{tx - 10 * u, ry, tw + 20 * u, row_h}, 5, static_cast<int>(i)});
        break;
      }
      case K::kLink: chevron(r_, rx + 6 * u, cy, 11 * u, std::max(2.0f, 3 * u), +1, rgb(kGold, (on ? 1.0f : 0.5f) * e)); break;
      case K::kAction:
        if (it.id == kIdDataFolder && st_) {
          const std::string path = elide_mid(text_, st_->data_dir, Weight::kRegular, 22 * u, w * 0.45f);
          text_mid(text_, path, rx - text_.width(path, Weight::kRegular, 22 * u), cy, Weight::kRegular, 22 * u,
                   rgb(kCream, 0.62f * e));
        } else {
          chevron(r_, rx + 6 * u, cy, 11 * u, std::max(2.0f, 3 * u), +1, rgb(kGold, (on ? 1.0f : 0.5f) * e));
        }
        break;
      case K::kLocked: padlock(r_, rx - 13 * u, cy - 5 * u, u, rgb(kCream, 0.42f * e)); break;
    }
  }
}

void Ui::draw_tabs(const std::vector<std::string> &names, int current, float ty, int kind) {
  // The tabs, on a rule; the current one on the grey-teal band with a crimson foot.
  const float u = s_, left = std::round(140 * u);
  float tx = left;
  const std::string lb = cap(Nav::kPrevTab), rb = cap(Nav::kNextTab);
  tabs_bottom_ = ty + 30 * u;
  if (tall_) {
    // Upright: the key before the tabs inside the margin, and the tabs in as many rows as they need, each on its rule.
    const float m = edge(), pitch = std::round(70 * u), px = 30 * u;
    const float lw = type_width(lb, Face::kSmall, 3, Weight::kBold, 20 * u), rw = type_width(rb, Face::kSmall, 3, Weight::kBold, 20 * u);
    const float x0 = m + lw + 36 * u, room = static_cast<float>(W_) - m - rw - 26 * u - x0;
    std::vector<int> row_of(names.size(), 0);
    std::vector<float> at(names.size(), 0);
    {
      float x = x0;
      int row = 0;
      for (size_t i = 0; i < names.size(); ++i) {
        const float tw = type_width(names[i], Face::kLarge, 2, static_cast<int>(i) == current ? Weight::kBold : Weight::kRegular, px);
        if (x > x0 && x + tw > x0 + room) {
          ++row;
          x = x0;
        }
        row_of[i] = row;
        at[i] = x;
        x += tw + 62 * u;
      }
    }
    const int rows = row_of.empty() ? 1 : row_of.back() + 1;
    for (int r = 0; r < rows; ++r)
      fill_rect(r_, {m, ty + 30 * u + pitch * static_cast<float>(r), static_cast<float>(W_) - 2 * m, 1}, rgb(kCream, 0.18f));
    type_mid(lb, m, ty, Face::kSmall, 3, Weight::kBold, 20 * u, rgb(kGold, 0.9f));
    hits_.push_back({{m - 8 * u, ty - 20 * u, lw + 16 * u, 40 * u}, 4, static_cast<int>(Nav::kPrevTab)});
    float end = x0;
    for (size_t i = 0; i < names.size(); ++i) {
      const bool on = static_cast<int>(i) == current;
      const float y = ty + pitch * static_cast<float>(row_of[i]);
      const float tw = type_width(names[i], Face::kLarge, 2, on ? Weight::kBold : Weight::kRegular, px);
      if (on) {
        const float half = std::max(28 * u, std::ceil(type_depth(Face::kLarge, 2) / 2 + 3 * u));
        fill_gradient_v(r_, {at[i] - 18 * u, y - half, tw + 36 * u, 2 * half + 2 * u}, rgb(kTealLight, 0.95f),
                        rgb(kTealDark, 0.95f));
        fill_rect(r_, {at[i] - 18 * u, y + half + 2 * u - 3 * u, tw + 36 * u, 3 * u}, rgb(kCrimson));
      }
      type_mid(names[i], at[i], y, Face::kLarge, 2, on ? Weight::kBold : Weight::kRegular, px,
               on ? SDL_FColor{1, 1, 1, 1} : rgb(kCream, 0.62f));
      hits_.push_back({{at[i] - 18 * u, y - 28 * u, tw + 36 * u, 58 * u}, kind, static_cast<int>(i)});
      if (row_of[i] == rows - 1) end = at[i] + tw + 62 * u;
    }
    const float ry = ty + pitch * static_cast<float>(rows - 1);
    type_mid(rb, end - 26 * u, ry, Face::kSmall, 3, Weight::kBold, 20 * u, rgb(kGold, 0.9f));
    hits_.push_back({{end - 34 * u, ry - 20 * u, rw + 16 * u, 40 * u}, 4, static_cast<int>(Nav::kNextTab)});
    tabs_bottom_ = ry + 30 * u;
    return;
  }
  fill_rect(r_, {left - 18 * u, ty + 30 * u, static_cast<float>(W_) - 2 * left + 18 * u, 1}, rgb(kCream, 0.18f));
  // Which keys change the page: one before the tabs, one after, in gold.
  {
    const float kw = type_width(lb, Face::kSmall, 3, Weight::kBold, 20 * u);
    // A key name wider than the margin holds (PgUp, while the board's code is typed) moves the tabs right, so it
    // stays on the screen; Q and LB fit, and the tabs keep their place.
    if (tx - 36 * u - kw < 40 * u) tx = std::round(40 * u + kw + 36 * u);
    type_mid(lb, tx - 36 * u - kw, ty, Face::kSmall, 3, Weight::kBold, 20 * u, rgb(kGold, 0.9f));
    hits_.push_back({{tx - 44 * u - kw, ty - 20 * u, kw + 16 * u, 40 * u}, 4, static_cast<int>(Nav::kPrevTab)});
  }
  for (int i = 0; i < static_cast<int>(names.size()); ++i) {
    const std::string &name = names[static_cast<size_t>(i)];
    const bool on = i == current;
    const float px = 30 * u, tw = type_width(name, Face::kLarge, 2, on ? Weight::kBold : Weight::kRegular, px);
    if (on) {
      // The band about the line's middle, deep enough for its tails (p, y, g) at any size.
      const float half = std::max(28 * u, std::ceil(type_depth(Face::kLarge, 2) / 2 + 3 * u));
      fill_gradient_v(r_, {tx - 18 * u, ty - half, tw + 36 * u, 2 * half + 2 * u}, rgb(kTealLight, 0.95f),
                      rgb(kTealDark, 0.95f));
      fill_rect(r_, {tx - 18 * u, ty + half + 2 * u - 3 * u, tw + 36 * u, 3 * u}, rgb(kCrimson));
    }
    type_mid(name, tx, ty, Face::kLarge, 2, on ? Weight::kBold : Weight::kRegular, px,
             on ? SDL_FColor{1, 1, 1, 1} : rgb(kCream, 0.62f));
    hits_.push_back({{tx - 18 * u, ty - 28 * u, tw + 36 * u, 58 * u}, kind, i});
    tx += tw + 62 * u;
  }
  const float kw = type_width(rb, Face::kSmall, 3, Weight::kBold, 20 * u);
  type_mid(rb, tx - 26 * u, ty, Face::kSmall, 3, Weight::kBold, 20 * u, rgb(kGold, 0.9f));
  hits_.push_back({{tx - 34 * u, ty - 20 * u, kw + 16 * u, 40 * u}, 4, static_cast<int>(Nav::kNextTab)});
  tabs_end_ = tx - 26 * u + kw;
}

void Ui::draw_backdrop_headed(float dim) {
  draw_backdrop(dim);
  if (tall_) return;  // night is over the whole width there
  // Night across the heading's whole band, as at its left: Pink Sweets' roses and Black Label's sky are too pale for
  // words to be read on.
  const float u = s_, W = static_cast<float>(W_), foot = std::round(270 * u);
  fill_rect(r_, {0, 0, W, foot}, rgb(kNight, 0.72f));
  fill_gradient_v(r_, {0, foot, W, std::round(110 * u)}, rgb(kNight, 0.72f), rgb(kNight, 0));
}

float Ui::beside_tabs(float width, float &x, float &cy) const {
  const float u = s_, left = edge(), right = static_cast<float>(W_) - left - width;
  if (!tall_ && right > tabs_end_ + 40 * u) {
    x = right;
    cy = tabs_bottom_ - 30 * u;
    return std::round(312 * u);
  }
  x = left;
  cy = std::round(tabs_bottom_ + 32 * u);
  return std::round(tabs_bottom_ + 62 * u);
}

void Ui::draw_picture(SDL_Texture *tex, float x, float y, float w, float alpha, bool smooth) {
  const float u = s_, h = std::round(w * 320.0f / 240.0f), m = std::round(8 * u);
  fill_rect(r_, {x - m, y - m, w + 2 * m, h + 2 * m}, rgb(kDeepNavy, 0.9f * alpha));
  stroke_rect(r_, {x - m, y - m, w + 2 * m, h + 2 * m}, std::max(1.0f, std::round(1.5f * u)), rgb(kCream, 0.3f * alpha));
  if (!tex) {
    fill_rect(r_, {x, y, w, h}, rgb(kPlate, alpha));
    return;
  }
  SDL_ScaleMode was = SDL_SCALEMODE_NEAREST;
  SDL_GetTextureScaleMode(tex, &was);
  SDL_SetTextureScaleMode(tex, smooth ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST);
  SDL_SetTextureAlphaModFloat(tex, alpha);
  const SDL_FRect dst{x, y, w, h};
  SDL_RenderTexture(r_, tex, nullptr, &dst);
  SDL_SetTextureAlphaModFloat(tex, 1);
  SDL_SetTextureScaleMode(tex, was);
}

}  // namespace rg
