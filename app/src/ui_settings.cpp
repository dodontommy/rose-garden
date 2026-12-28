// The settings pages (ui.h): their rows and the Display page's preview, and the Screen row with the question after
// the game moved to another screen.
#include "ui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <functional>
#include <iterator>
#include <optional>

#include "clip_codec.h"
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

bool Ui::gadget_row_idle(int id) const {
  if (id < kIdGadgetSpeed || id > kIdGadgetPace) return false;
  const GadgetPlan plan = gadget_plan();
  using Off = GadgetPlan::Off;
  if (plan.off == Off::kLayout || plan.off == Off::kRotated || plan.off == Off::kNoRoom) return true;
  // On their own screen the dashboard has no sides: the two side rows do nothing there.
  if (plan.dashboard && (id == kIdGadgetSpeedSide || id == kIdGadgetInputsSide)) return true;
  if (id == kIdGadgetSpeedSide) return !set_.gadget_speed;
  if (id == kIdGadgetInputsSide) return !set_.gadget_inputs;
  return false;
}

int Ui::rows_in_use() const {
  int n = 0;
  for (const Item &it : items(Page::kSettings)) n += gadget_row_idle(it.id) ? 0 : 1;
  return n;
}

void Ui::draw_gadgets_preview(const UiState &st, float x, float y, float w, float h) {
  const std::vector<Item> list = items(Page::kSettings);
  const int sel = std::clamp(selection(Page::kSettings), 0, static_cast<int>(list.size()) - 1);
  draw_gadgets_side(st, x, y, w, list[static_cast<size_t>(sel)].label, list[static_cast<size_t>(sel)].note, h);
}

float Ui::draw_row_note(float x, float y, float w) {
  const std::vector<Item> list = items(Page::kSettings);
  const int sel = selection(Page::kSettings);
  if (sel < 0 || sel >= static_cast<int>(list.size())) return y;
  const float u = s_, e = ease((t() - 0.1f) / 0.5f);
  fill_rect(r_, {x, y, 44 * u, std::max(1.0f, std::round(2 * u))}, rgb(kGold, 0.95f * e));
  float ty = y + 44 * u;
  std::string note = tr(list[static_cast<size_t>(sel)].note);
  if (list[static_cast<size_t>(sel)].id == kIdGameVolume && st_ && st_->game)
    note = format(note.c_str(), {japanese() ? st_->game->title_ja : st_->game->title_en});
  if (list[static_cast<size_t>(sel)].id == kIdClipLength || list[static_cast<size_t>(sel)].id == kIdClipSize) {
    // What a clip of the length chosen weighs at the size chosen, or that it cannot be made that small.
    const double secs = set_.clip_seconds;
    const uint64_t most = Settings::kClipSizes[std::clamp(set_.clip_size, 0, 2)];
    const std::string length = std::to_string(set_.clip_seconds);
    const std::string gap = japanese() ? "" : " ";
    if (clip::video_bitrate_for(most, secs) == 0) {
      note += gap + format(tr(S::kClipSizeNoFit), {length, std::to_string(most / 1'000'000)});
    } else {
      const double best = secs * (clip::kVideoBitrate + clip::kAudioBitrate);
      const double bits = most ? std::min(best, static_cast<double>(most) * 8 * 0.85) : best;
      note += gap + format(tr(S::kClipSizeAbout), {std::to_string(static_cast<int>(std::lround(bits / 8 / 1e6))), length});
    }
  }
  for (const std::string &l : text_.wrap(note, Weight::kRegular, 22 * u, w)) {
    text_.draw(l, x, ty, Weight::kRegular, 22 * u, rgb(kCream, 0.8f * e));
    ty += 33 * u;
  }
  return ty;
}

void Ui::bullet_focus(const UiState &st, float &x, float &y) const {
  // With the Enemy bullets row selected, the close-up looks where the game's bullets are (UiState::bullet_focus).
  if (!st.bullet_focus) return;
  const std::vector<Item> list = items(Page::kSettings);
  const int sel = selection(Page::kSettings);
  if (sel < 0 || sel >= static_cast<int>(list.size()) || list[static_cast<size_t>(sel)].id != kIdEnemyBullets) return;
  x = st.bullet_focus_x;
  y = st.bullet_focus_y;
}

void Ui::draw_display_preview(const UiState &st, float x, float y, float w, float h) {
  const float u = s_, e = ease((t() - 0.1f) / 0.5f);
  const float sw = static_cast<float>(std::max(1, st.screen_w)), sh = static_cast<float>(std::max(1, st.screen_h));
  if (h > 0) {
    draw_display_preview_tall(st, x, y, w, h);
    return;
  }
  // The whole screen as the game will show it, in a thin dark bezel: every setting shows here as it changes.
  const float mw = std::round(w), mh = std::round(w * sh / sw), bz = std::round(12 * u);
  const SDL_FRect mon{std::round(x), std::round(y), mw, mh};
  const SDL_FRect bezel{mon.x - bz, mon.y - bz, mw + 2 * bz, mh + 2 * bz};
  fill_rect(r_, {bezel.x + 8 * u, bezel.y + 18 * u, bezel.w, bezel.h}, rgb(0x000000, 0.35f * e));
  fill_rect(r_, bezel, rgb(kPlate, 0.97f * e));
  stroke_rect(r_, bezel, std::max(1.0f, std::round(1.5f * u)), rgb(kCream, 0.22f * e));
  if (st.screen_preview) {
    SDL_SetTextureAlphaModFloat(st.screen_preview, e);
    SDL_RenderTexture(r_, st.screen_preview, nullptr, &mon);
    SDL_SetTextureAlphaModFloat(st.screen_preview, 1);
  }
  // Up close: a part of the playfield at twice its size, so the pixels, the smoothing and the filter's lines show
  // as they will; its place marked on the screen above.
  const float box = std::round(236 * u), crop = std::round(box / 2);
  const SDL_FRect &fp = st.footprint;
  float fx = fp.x + fp.w * 0.5f, fy = fp.y + fp.h * 0.42f;
  bullet_focus(st, fx, fy);
  const float fcx = std::clamp(fx, crop / 2, sw - crop / 2);
  const float fcy = std::clamp(fy, crop / 2, sh - crop / 2);
  const SDL_FRect src{std::round(fcx - crop / 2), std::round(fcy - crop / 2), crop, crop};
  const SDL_FRect loupe{mon.x, std::round(bezel.y + bezel.h + 34 * u), box, box};
  fill_rect(r_, {loupe.x + 8 * u, loupe.y + 18 * u, box, box}, rgb(0x000000, 0.35f * e));
  fill_rect(r_, loupe, rgb(0x000000, e));
  if (st.screen_full) {
    SDL_SetTextureScaleMode(st.screen_full, SDL_SCALEMODE_NEAREST);
    SDL_SetTextureAlphaModFloat(st.screen_full, e);
    SDL_RenderTexture(r_, st.screen_full, &src, &loupe);
    SDL_SetTextureAlphaModFloat(st.screen_full, 1);
  }
  const float line = std::max(1.0f, std::round(2 * u));
  stroke_rect(r_, loupe, line, rgb(kGold, 0.9f * e));
  stroke_rect(r_, {std::round(mon.x + src.x * mw / sw) - line, std::round(mon.y + src.y * mh / sh) - line,
                   std::round(src.w * mw / sw) + 2 * line, std::round(src.h * mh / sh) + 2 * line},
              line, rgb(kGold, 0.9f * e));
  {
    const std::string cap_text = tr(S::kPreviewDetail);
    const float cw = type_width(cap_text, Face::kSmall, 2, Weight::kBold, 18 * u);
    fill_rect(r_, {loupe.x, loupe.y, std::round(cw + 28 * u), std::round(34 * u)}, rgb(kPlate, 0.9f * e));
    type_mid(cap_text, loupe.x + 14 * u, loupe.y + 17 * u, Face::kSmall, 2, Weight::kBold, 18 * u, rgb(kGold, e));
  }
  // Beside it, what the selected row does.
  const std::vector<Item> list = items(Page::kSettings);
  const int sel = selection(Page::kSettings);
  if (sel < 0 || sel >= static_cast<int>(list.size())) return;
  const Item &it = list[static_cast<size_t>(sel)];
  const float tx = loupe.x + box + 40 * u, tw = mon.x + mw - tx;
  float ty = loupe.y + 26 * u;
  type_mid(tr(it.label), tx, ty, Face::kLarge, 2, Weight::kBold, 30 * u, rgb(kCream, e));
  ty += 30 * u;
  fill_rect(r_, {tx, ty, 44 * u, std::max(1.0f, std::round(2 * u))}, rgb(kGold, 0.95f * e));
  ty += 44 * u;
  for (const std::string &l : text_.wrap(tr(it.note), Weight::kRegular, 22 * u, tw)) {
    text_.draw(l, tx, ty, Weight::kRegular, 22 * u, rgb(kCream, 0.8f * e));
    ty += 33 * u;
  }
}

void Ui::draw_display_preview_tall(const UiState &st, float x, float y, float w, float h) {
  // The whole screen as the game will show it, as high as the room, in its bezel at the left; at its right the part
  // up close, then what the selected row does.
  const float u = s_, e = ease((t() - 0.1f) / 0.5f);
  const float sw = static_cast<float>(std::max(1, st.screen_w)), sh = static_cast<float>(std::max(1, st.screen_h));
  const float bz = std::round(12 * u);
  float mh = std::round(h - 2 * bz), mw = std::round(mh * sw / sh);
  if (mw > w * 0.5f) {
    mw = std::round(w * 0.5f);
    mh = std::round(mw * sh / sw);
  }
  const SDL_FRect mon{std::round(x + bz), std::round(y + bz), mw, mh};
  const SDL_FRect bezel{mon.x - bz, mon.y - bz, mw + 2 * bz, mh + 2 * bz};
  fill_rect(r_, {bezel.x + 8 * u, bezel.y + 18 * u, bezel.w, bezel.h}, rgb(0x000000, 0.35f * e));
  fill_rect(r_, bezel, rgb(kPlate, 0.97f * e));
  stroke_rect(r_, bezel, std::max(1.0f, std::round(1.5f * u)), rgb(kCream, 0.22f * e));
  if (st.screen_preview) {
    SDL_SetTextureAlphaModFloat(st.screen_preview, e);
    SDL_RenderTexture(r_, st.screen_preview, nullptr, &mon);
    SDL_SetTextureAlphaModFloat(st.screen_preview, 1);
  }
  const float tx = bezel.x + bezel.w + 44 * u, tw = x + w - tx;
  const float box = std::round(std::min(236 * u, tw)), crop = std::round(box / 2);
  const SDL_FRect &fp = st.footprint;
  float fx = fp.x + fp.w * 0.5f, fy = fp.y + fp.h * 0.42f;
  bullet_focus(st, fx, fy);
  const float fcx = std::clamp(fx, crop / 2, sw - crop / 2);
  const float fcy = std::clamp(fy, crop / 2, sh - crop / 2);
  const SDL_FRect src{std::round(fcx - crop / 2), std::round(fcy - crop / 2), crop, crop};
  const SDL_FRect loupe{std::round(tx), std::round(y), box, box};
  fill_rect(r_, {loupe.x + 8 * u, loupe.y + 18 * u, box, box}, rgb(0x000000, 0.35f * e));
  fill_rect(r_, loupe, rgb(0x000000, e));
  if (st.screen_full) {
    SDL_SetTextureScaleMode(st.screen_full, SDL_SCALEMODE_NEAREST);
    SDL_SetTextureAlphaModFloat(st.screen_full, e);
    SDL_RenderTexture(r_, st.screen_full, &src, &loupe);
    SDL_SetTextureAlphaModFloat(st.screen_full, 1);
  }
  const float line = std::max(1.0f, std::round(2 * u));
  stroke_rect(r_, loupe, line, rgb(kGold, 0.9f * e));
  stroke_rect(r_, {std::round(mon.x + src.x * mw / sw) - line, std::round(mon.y + src.y * mh / sh) - line,
                   std::round(src.w * mw / sw) + 2 * line, std::round(src.h * mh / sh) + 2 * line},
              line, rgb(kGold, 0.9f * e));
  {
    const std::string cap_text = tr(S::kPreviewDetail);
    const float cw = type_width(cap_text, Face::kSmall, 2, Weight::kBold, 18 * u);
    fill_rect(r_, {loupe.x, loupe.y, std::round(cw + 28 * u), std::round(34 * u)}, rgb(kPlate, 0.9f * e));
    type_mid(cap_text, loupe.x + 14 * u, loupe.y + 17 * u, Face::kSmall, 2, Weight::kBold, 18 * u, rgb(kGold, e));
  }
  const std::vector<Item> list = items(Page::kSettings);
  const int sel = selection(Page::kSettings);
  if (sel < 0 || sel >= static_cast<int>(list.size())) return;
  const Item &it = list[static_cast<size_t>(sel)];
  float ty = loupe.y + box + 56 * u;
  const int k = fit_scale({tr(it.label)}, Face::kLarge, 2, tw);
  type_mid(tr(it.label), tx, ty, Face::kLarge, k, Weight::kBold, 30 * u, rgb(kCream, e));
  ty += 30 * u;
  fill_rect(r_, {tx, ty, 44 * u, std::max(1.0f, std::round(2 * u))}, rgb(kGold, 0.95f * e));
  ty += 44 * u;
  for (const std::string &l : text_.wrap(tr(it.note), Weight::kRegular, 22 * u, tw)) {
    text_.draw(l, tx, ty, Weight::kRegular, 22 * u, rgb(kCream, 0.8f * e));
    ty += 33 * u;
  }
}

void Ui::draw_settings(const UiState &st) {
  const float u = s_, W = static_cast<float>(W_), H = static_cast<float>(H_);
  if (covers_game())
    draw_frozen_game(st, 1.0f), fill_rect(r_, {0, 0, W, H}, rgb(kDeepNavy, 0.35f));
  else
    draw_backdrop(0.18f);
  const float left = std::round(140 * u);
  draw_header(tr(more_ ? S::kMore : S::kSettings), 170 * u);
  {
    std::vector<std::string> names;
    for (const S tab : kTabs) names.push_back(tr(tab));
    draw_tabs(names, tab_, std::round(250 * u), 1);
  }
  const std::vector<Item> list = items(Page::kSettings);
  // The Display page has ten rows (eleven with its Screen row) and the Gadgets page eleven (twelve with its Gadget
  // screen row): set closer, so they stand clear of the keys at the foot.
  const float pw = std::min(940 * u, W * 0.52f), py = 330 * u,
              row_h = row_for(Face::kLarge, 2,
                              (tab_ == 5 && list.size() > 11              ? 50
                               : tab_ == 5 || (tab_ == 0 && list.size() > 10) ? 54
                               : tab_ == 0                                ? 60
                                                                          : 70) *
                                  u);
  if (tall_) {
    // Upright: the rows across the page under the tabs, and under them the tab's picture, the controls or the screen
    // as it will look.
    const float m = edge(), tw = W - 2 * m, ty = std::round(tabs_bottom_ + 46 * u);
    draw_rows(list, m, ty, tw, row_h);
    float below = ty + row_h * static_cast<float>(list.size()) + 40 * u + 50 * u;
    if (tab_ == 1 || tab_ == 3) below = draw_row_note(m + 40 * u, below, tw - 80 * u) + 40 * u;
    const float rh = H - below - 190 * u;
    const float e = ease((t() - 0.1f) / 0.6f);
    const float art_a = art_.ok() ? ease((now_ - art_.appeared_at) / 0.9f) : 0.0f;
    if (tab_ == 0) {
      draw_display_preview(st, m + 12 * u, below + 12 * u, tw - 24 * u, rh - 24 * u);
    } else if (tab_ == 5) {
      draw_gadgets_preview(st, m + 12 * u, below + 12 * u, tw - 24 * u, rh - 24 * u);
    } else if (tab_ == 2) {
      draw_controls_table(m, below - 20 * u, tw, false);
    } else {
      const char *piece = tab_ == 1 ? "metal_rose" : tab_ == 3 ? "card" : art_.get("silhouettes") ? "silhouettes" : "emblem";
      int w = 0, h = 0;
      float k = piece_scale(piece, tw, rh);
      if (k > 0 && art_.get(piece, &w, &h))
        k = std::min(k, std::max(1.0f, std::floor(480 * u / std::max(120.0f, static_cast<float>(std::max(w, h))))));
      if (k > 0 && art_.get(piece, &w, &h) && static_cast<float>(h) * k <= rh) {
        const float dh = static_cast<float>(h) * k;
        const float top = below + (rh - dh) / 2;
        if (tab_ == 4) fill_glow(r_, W / 2, top + dh / 2, tw * 0.6f, rgb(kPaleRose, 0.18f * art_a));
        draw_piece(piece, W / 2 + (1 - e) * 40 * u, top, static_cast<int>(k), art_a * e, true, tab_ != 4);
      }
    }
    draw_keys({{cap(Nav::kConfirm), tr(S::kSelect)}, {cap(Nav::kLeft), tr(S::kChange)}, {cap(Nav::kBack), tr(S::kBack)}});
    return;
  }
  draw_rows(list, left, py, pw, row_h);
  // The Sound and Game pages' rows say what they do under them (their pictures stand where the other pages' notes are).
  if (tab_ == 1 || tab_ == 3)
    draw_row_note(left + 40 * u, py + row_h * static_cast<float>(list.size()) + 40 * u + 46 * u, pw - 80 * u);
  // Right of the rows: the tab's picture, or the controls, or the screen as it will look.
  const float rx = left + pw + 80 * u, rw = W - rx - 120 * u, ry = 330 * u, rh = H - ry - 130 * u;
  const float e = ease((t() - 0.1f) / 0.6f);
  const float art_a = art_.ok() ? ease((now_ - art_.appeared_at) / 0.9f) : 0.0f;
  if (tab_ == 0) {
    draw_display_preview(st, rx, ry, rw);
  } else if (tab_ == 5) {
    draw_gadgets_preview(st, rx, ry, rw);
  } else if (tab_ == 2) {
    draw_controls_table(rx, ry - 20 * u, std::min(rw, 640 * u), false);
  } else {
    // A game without the sisters' silhouettes (Pink Sweets) shows its emblem there.
    const char *piece = tab_ == 1 ? "metal_rose" : tab_ == 3 ? "card" : art_.get("silhouettes") ? "silhouettes" : "emblem";
    int w = 0, h = 0;
    float k = piece_scale(piece, rw, rh);
    // A small picture (Pink Sweets' 60 x 80 banner and emblem) is not blown up to fill the room: its longer side
    // reaches at most 480 px at 1080 rows, and one shorter than 120 px is scaled as if it were that long (4x). Ibara's
    // pictures (220-240 px) stand at 2x as before.
    if (k > 0 && art_.get(piece, &w, &h))
      k = std::min(k, std::max(1.0f, std::floor(480 * u / std::max(120.0f, static_cast<float>(std::max(w, h))))));
    if (k > 0 && art_.get(piece, &w, &h)) {
      const float dh = static_cast<float>(h) * k;
      const float top = tab_ == 4 ? ry + (rh - dh) / 2 : ry;
      if (tab_ == 4) fill_glow(r_, rx + rw / 2, top + dh / 2, rw * 0.6f, rgb(kPaleRose, 0.18f * art_a));
      draw_piece(piece, rx + rw / 2 + (1 - e) * 40 * u, top, static_cast<int>(k), art_a * e, true, tab_ != 4);
    }
  }
  draw_keys({{cap(Nav::kConfirm), tr(S::kSelect)},
             {cap(Nav::kLeft), tr(S::kChange)},
             {cap(Nav::kBack), tr(S::kBack)}});
}

// ---------------------------------------------------------------------------------------------------------------
// The screen the game is on: the Display page's Screen row, and the question after the game moved to another screen.

bool Ui::screen_row() const { return st_ && (st_->screens.size() > 1 || !set_.screen.automatic); }

std::string Ui::screen_value(float max_w) const { return choice_value(set_.screen, S::kScreenAuto, max_w); }

// The Gadgets page's last row: the screen the gadgets are on, a second one, as the Screen row names them.
bool Ui::gadget_screen_row() const { return st_ && (st_->screens.size() > 1 || !set_.gadget_screen.automatic); }

std::string Ui::gadget_screen_value(float max_w) const {
  return choice_value(set_.gadget_screen, S::kGadgetScreenWithGame, max_w);
}

GadgetPlan Ui::gadget_plan() const {
  const uint32_t has = st_ && st_->game ? gadget_set(st_->game->id) : 0;
  if (st_ && st_->gadget_screen > 0) return plan_dashboard(set_, st_->gadget_w, st_->gadget_h, 1, has);
  return plan_gadgets(set_, W_, H_, 1, has);
}

std::string Ui::choice_value(const ScreenChoice &choice, S automatic, float max_w) const {
  if (choice.automatic) return tr(automatic);
  const std::vector<ScreenInfo> none;
  const std::vector<ScreenInfo> &list = st_ ? st_->screens : none;
  const int i = find_screen(choice, list);
  auto make = [&](const std::string &name) {
    if (i >= 0) {
      ScreenInfo s = list[static_cast<size_t>(i)];
      s.name = name;
      return screen_label(i + 1, s);
    }
    ScreenChoice c = choice;
    c.name = name;
    return missing_label(c);
  };
  const std::string name = choice.name;
  std::string v = make(name);
  // Measured in the program's own bold face at the row's size, as it is drawn when the game's face is too wide.
  const float px = 28 * s_;
  if (max_w <= 0 || name.empty() || text_.width(v, Weight::kBold, px) <= max_w) return v;
  // Too long: the name shortened at its end, a character at a time, the number and the size kept whole.
  std::vector<size_t> starts;
  for (size_t at = 0; at < name.size();) {
    starts.push_back(at);
    next_code_point(name, at);
  }
  for (size_t keep = starts.size(); keep-- > 1;) {
    v = make(name.substr(0, starts[keep]) + "…");
    if (text_.width(v, Weight::kBold, px) <= max_w) break;
  }
  return v;
}

void Ui::ask_screen() {
  screen_ask_ = true;
  screen_ask_sel_ = 0;  // Keep: one press where the player can see it; nothing at all where they cannot
  screen_ask_t0_ = now_;
  capture_ = false;
  play(UiSound::kPage);
}

void Ui::screen_ask_nav(Nav n) {
  switch (n) {
    case Nav::kLeft:
    case Nav::kUp:
    case Nav::kRight:
    case Nav::kDown: {
      const int to = n == Nav::kLeft || n == Nav::kUp ? 0 : 1;
      if (to != screen_ask_sel_) play(UiSound::kMove, to ? 1.03f : 1.0f);
      screen_ask_sel_ = to;
      return;
    }
    case Nav::kConfirm:
      play(screen_ask_sel_ == 0 ? UiSound::kConfirm : UiSound::kBack);
      actions.push_back(screen_ask_sel_ == 0 ? Action::kKeepScreen : Action::kRevertScreen);
      return;
    case Nav::kBack:
      play(UiSound::kBack);
      actions.push_back(Action::kRevertScreen);
      return;
    default: return;
  }
}

void Ui::draw_screen_ask(const UiState &st) {
  const float u = s_, W = static_cast<float>(W_), H = static_cast<float>(H_);
  const float e = ease((now_ - screen_ask_t0_) / 0.3f);
  // The page dimmed under it, so the question is the one thing to read.
  fill_rect(r_, {0, 0, W, H}, rgb(kShade, 0.72f * e));
  const float bw = std::round(std::min(840 * u, W - 80 * u)), pad = std::round(52 * u);
  const float band_h = std::round(88 * u), bar_h = std::max(2.0f, std::round(6 * u));
  const float left = std::clamp(st.screen_ask_left, 0.0f, kKeepScreenSeconds);
  const std::string secs = std::to_string(static_cast<int>(std::ceil(left - 1e-3f)));
  const std::string where = screen_value(0);
  // The words as they wrap with the most digits they will have, so the panel keeps its size as the seconds go.
  const size_t body_lines =
      text_.wrap(format(tr(S::kScreenKeepBody), {"10"}), Weight::kRegular, 24 * u, bw - 2 * pad).size();
  const std::vector<std::string> body =
      text_.wrap(format(tr(S::kScreenKeepBody), {secs}), Weight::kRegular, 24 * u, bw - 2 * pad);
  const float line_h = std::round(36 * u), btn_h = row_for(Face::kLarge, 2, 66 * u), keys_h = std::round(44 * u);
  const float where_h = std::max(std::round(46 * u), std::ceil(type_depth(Face::kLarge, 2)) + 12 * u);
  const float bh = std::round(band_h + bar_h + 34 * u + where_h + 10 * u +
                              line_h * static_cast<float>(std::max(body_lines, body.size())) + 34 * u + btn_h + 26 * u +
                              keys_h + 20 * u);
  const SDL_FRect box{std::round((W - bw) / 2), std::round((H - bh) / 2 + (1 - e) * 22 * u), bw, bh};
  screen_ask_rect_ = box;
  const InkLog::Region in_box(ink_log(), "the screen question", box);  // the self-test's measure
  // A shadow, the deep body, the title on the grey-teal band with the crimson rule at its left.
  fill_rect(r_, {box.x + 10 * u, box.y + 24 * u, bw, bh}, rgb(0x000000, 0.45f * e));
  fill_rect(r_, box, rgb(kDeepNavy, 0.98f * e));
  stroke_rect(r_, box, std::max(1.0f, std::round(1.5f * u)), rgb(kCream, 0.18f * e));
  fill_gradient_v(r_, {box.x, box.y, bw, band_h}, rgb(kTealLight, 0.95f * e), rgb(kTealDark, 0.95f * e));
  fill_rect(r_, {box.x, box.y, bw, std::max(1.0f, 1.5f * u)}, rgb(kTealRule, 0.6f * e));
  fill_rect(r_, {box.x, box.y, std::round(6 * u), band_h}, rgb(kCrimson, e));
  {
    const std::string title = tr(S::kScreenKeepTitle);
    const int k = fit_scale({title}, Face::kLarge, 3, bw - 2 * pad);
    type_mid(title, box.x + pad - (1 - e) * 20 * u, box.y + band_h / 2, Face::kLarge, k, Weight::kDisplay, 42 * u,
             rgb(kCream, e));
  }
  // The time left, draining along the band's foot.
  const float by = box.y + band_h;
  fill_rect(r_, {box.x, by, bw, bar_h}, rgb(kCream, 0.10f * e));
  fill_rect(r_, {box.x, by, std::round(bw * left / kKeepScreenSeconds), bar_h}, rgb(kGold, 0.95f * e));
  // Which screen this is, then when it goes back.
  float y = by + bar_h + 34 * u;
  // (In the program's own face where the game's is too wide for the panel, as on the row.)
  if (type_width(where, Face::kLarge, 2, Weight::kBold, 28 * u) <= bw - 2 * pad)
    type_mid(where, box.x + pad, std::round(y + where_h / 2), Face::kLarge, 2, Weight::kBold, 28 * u, rgb(kGold, e));
  else
    text_mid(text_, screen_value(bw - 2 * pad), box.x + pad, std::round(y + where_h / 2), Weight::kBold, 28 * u,
             rgb(kGold, e));
  y += where_h + 10 * u;
  for (const std::string &l : body) {
    text_mid(text_, l, box.x + pad, std::round(y + line_h / 2), Weight::kRegular, 24 * u, rgb(kCream, 0.88f * e));
    y += line_h;
  }
  y = box.y + bh - 20 * u - keys_h - 26 * u - btn_h;
  // Keep and Go back, side by side; the one selected on the band.
  const S labels[2] = {S::kScreenKeep, S::kScreenRevert};
  const float gap = std::round(24 * u), btn_w = std::floor((bw - 2 * pad - gap) / 2);
  const int k = fit_scale({tr(labels[0]), tr(labels[1])}, Face::kLarge, 2, btn_w - 48 * u);
  for (int i = 0; i < 2; ++i) {
    const bool on = i == screen_ask_sel_;
    const SDL_FRect b{box.x + pad + static_cast<float>(i) * (btn_w + gap), std::round(y), btn_w, std::round(btn_h)};
    if (on) {
      fill_gradient_v(r_, b, rgb(kTealLight, 0.95f * e), rgb(kTealDark, 0.95f * e));
      fill_rect(r_, {b.x, b.y + b.h - std::round(4 * u), b.w, std::round(4 * u)}, rgb(kCrimson, e));
    } else {
      fill_rect(r_, b, rgb(kNavy, 0.95f * e));
      stroke_rect(r_, b, std::max(1.0f, std::round(1.5f * u)), rgb(kCream, 0.22f * e));
    }
    const std::string label = tr(labels[i]);
    const float lw = type_width(label, Face::kLarge, k, on ? Weight::kBold : Weight::kRegular, 28 * u);
    type_mid(label, b.x + (b.w - lw) / 2, b.y + b.h / 2, Face::kLarge, k, on ? Weight::kBold : Weight::kRegular,
             28 * u, on ? SDL_FColor{1, 1, 1, e} : rgb(kCream, 0.8f * e));
    hits_.push_back({b, 9, i});
  }
  // The keys that answer it, along the panel's foot.
  float kx = box.x + pad;
  const float ky = std::round(box.y + bh - 20 * u - keys_h / 2);
  const std::pair<std::string, std::string> keys[2] = {{cap(Nav::kConfirm), tr(S::kSelect)},
                                                        {cap(Nav::kBack), tr(S::kScreenRevert)}};
  for (const auto &[key, what] : keys) {
    kx = type_mid(key, kx, ky, Face::kSmall, 2, Weight::kBold, 20 * u, rgb(kGold, e));
    kx = type_mid(what, kx + 12 * u, ky, Face::kSmall, 2, Weight::kRegular, 22 * u, rgb(kCream, 0.82f * e)) + 40 * u;
  }
}

}  // namespace rg
