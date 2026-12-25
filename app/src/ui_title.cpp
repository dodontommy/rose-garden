// The title menu and the pause menu over the frozen game (ui.h), in their wide and upright layouts, the session's
// note and a credit restarting.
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

std::string Ui::clip_marks_text(const UiState &st) const {
  if (!st.replay || st.clip_mark_in < 0) return {};
  auto at = [](int64_t frame) { return shown_length(static_cast<double>(frame) / 60.024); };
  if (st.clip_mark_out < 0) return format(tr(S::kClipMarksFrom), {at(st.clip_mark_in)});
  return format(tr(S::kClipMarksSpan), {at(st.clip_mark_in), at(st.clip_mark_out)});
}

void Ui::draw_title(const UiState &st) {
  if (tall_) {
    draw_title_tall(st);
    return;
  }
  const float u = s_, W = static_cast<float>(W_), H = static_cast<float>(H_);
  draw_backdrop(0);
  const float art_a = art_.ok() ? ease((now_ - art_.appeared_at) / 0.9f) : 0.0f;
  const float e = ease(t() / 0.7f);
  const float left = std::round(150 * u);

  // The Rose sisters, at a whole-number scale on the right, before the rose, with the gold light below.
  {
    const float k = piece_scale("sisters", W * 0.42f, H * 0.80f);
    int w = 0, h = 0;
    if (k > 0 && art_.get("sisters", &w, &h)) {
      const float dw = static_cast<float>(w) * k, dh = static_cast<float>(h) * k;
      const float cx = W - 130 * u - dw / 2 + (1 - e) * 70 * u;
      const float top = H - dh;  // standing on the screen's lower edge, where the game's picture is cut
      fill_glow(r_, cx - dw * 0.2f, H + 40 * u, dw * 0.9f, rgb(kGold, 0.30f * art_a));
      draw_piece("sisters", cx, top, static_cast<int>(k), art_a * e, true);
    } else {
      // Before the art: the rose as type, large and pale.
      const float px = std::round(H * 0.34f);
      const InkLog::Mute picture(ink_log());  // a picture, not words
      text_.draw("薔",W - 160 * u - px, H * 0.47f, Weight::kDisplay, px, rgb(kPaleRose, 0.14f * e));
      text_.draw("薇", W - 160 * u - px, H * 0.47f + px, Weight::kDisplay, px, rgb(kPaleRose, 0.14f * e));
    }
  }

  // The logo, or the title in type until the art is there.
  float y = 78 * u;
  {
    const float k = piece_scale("logo", 720 * u, 220 * u);
    int w = 0, h = 0;
    if (k > 0 && art_.get("logo", &w, &h)) {
      draw_piece("logo", left - 6 * u + static_cast<float>(w) * k / 2, y, static_cast<int>(k), art_a * e, true);
      y += static_cast<float>(h) * k + 10 * u;
    } else {
      const float px = 120 * u;
      text_.draw(st.game ? st.game->title_ja : "鋳薔薇", left, y + px * 0.9f, Weight::kDisplay, px, rgb(kCream, e));
      y += px * 1.15f;
    }
  }
  // A small line under it: the program, then the maker and the year, in the play screen's letters.
  {
    const float ly = std::round(y + 20 * u);
    fill_rect(r_, {left, ly - 1 * u, 44 * u, std::max(1.0f, std::round(2 * u))}, rgb(kGold, 0.95f * e));
    float x = type_mid("ROSE GARDEN", left + 60 * u, ly, Face::kSmall, 2, Weight::kBold, 19 * u, rgb(kCream, 0.85f * e));
    if (st.game) {
      const std::string sub = japanese() ? st.game->subtitle_ja : st.game->subtitle_en;
      // "Cave · 2005": each part on its own, a gold point between them.
      size_t at = 0;
      while (at <= sub.size()) {
        size_t dot = sub.find("·", at);
        if (dot == std::string::npos) dot = sub.size();
        std::string part = sub.substr(at, dot - at);
        while (!part.empty() && part.back() == ' ') part.pop_back();
        while (!part.empty() && part.front() == ' ') part.erase(0, 1);
        if (!part.empty()) {
          fill_rect(r_, {std::round(x + 14 * u), ly - 2 * u, std::round(4 * u), std::round(4 * u)}, rgb(kGold, e));
          x = type_mid(upper(part), x + 32 * u, ly, Face::kSmall, 2, Weight::kBold, 19 * u, rgb(kCream, 0.85f * e));
        }
        at = dot + std::string("·").size();
      }
    }
  }

  const std::vector<Item> list = items(Page::kTitle);
  // Rows deep enough for the chrome letters' tails below the line (p, y, g) to stay on the band, and all of them
  // above the keys (shallower where a tall logo leaves less room; draw_list sets the letters to fit the band).
  const float list_y = std::max(y + 40 * u, 326 * u);
  const float row_h = std::min(kTitleRow * u, std::floor((H - 96 * u - list_y) / static_cast<float>(list.size())));
  draw_list(list, Page::kTitle, left + 44 * u, list_y, row_h, left + 560 * u, 3, 42 * u, true, 460 * u,
            std::round(kTitleBandInset * u));
  draw_session_note(st);
  draw_keys({{cap(Nav::kConfirm), tr(S::kSelect)}, {cap(Nav::kBack), tr(S::kGamesKey)}});
}

void Ui::draw_title_tall(const UiState &st) {
  // The poster upright: the sky across the top with the logo over it, the sisters standing in the middle, and the
  // entries under them on night, above the keys.
  const float u = s_, W = static_cast<float>(W_), H = static_cast<float>(H_);
  draw_backdrop(0);
  const float art_a = art_.ok() ? ease((now_ - art_.appeared_at) / 0.9f) : 0.0f;
  const float e = ease(t() / 0.7f);
  const float left = std::round(90 * u);
  const std::vector<Item> list = items(Page::kTitle);
  const float row_h = kTitleRow * u;
  const float list_y = std::round(H - 156 * u - row_h * static_cast<float>(list.size()));
  title_list_y_ = list_y;

  // The logo, or the title in type until the art is there; the program, the maker and the year under it.
  float y = std::round(130 * u);
  {
    const float k = piece_scale("logo", W - 2 * left, 250 * u);
    int w = 0, h = 0;
    if (k > 0 && art_.get("logo", &w, &h)) {
      draw_piece("logo", left - 6 * u + static_cast<float>(w) * k / 2, y, static_cast<int>(k), art_a * e, true);
      y += static_cast<float>(h) * k + 10 * u;
    } else {
      const float px = 120 * u;
      text_.draw(st.game ? st.game->title_ja : "鋳薔薇", left, y + px * 0.9f, Weight::kDisplay, px, rgb(kCream, e));
      y += px * 1.15f;
    }
  }
  {
    const float ly = std::round(y + 20 * u);
    fill_rect(r_, {left, ly - 1 * u, 44 * u, std::max(1.0f, std::round(2 * u))}, rgb(kGold, 0.95f * e));
    float x = type_mid("ROSE GARDEN", left + 60 * u, ly, Face::kSmall, 2, Weight::kBold, 19 * u, rgb(kCream, 0.85f * e));
    if (st.game) {
      const std::string sub = japanese() ? st.game->subtitle_ja : st.game->subtitle_en;
      size_t at = 0;
      while (at <= sub.size()) {
        size_t dot = sub.find("·", at);
        if (dot == std::string::npos) dot = sub.size();
        std::string part = sub.substr(at, dot - at);
        while (!part.empty() && part.back() == ' ') part.pop_back();
        while (!part.empty() && part.front() == ' ') part.erase(0, 1);
        if (!part.empty()) {
          fill_rect(r_, {std::round(x + 14 * u), ly - 2 * u, std::round(4 * u), std::round(4 * u)}, rgb(kGold, e));
          x = type_mid(upper(part), x + 32 * u, ly, Face::kSmall, 2, Weight::kBold, 19 * u, rgb(kCream, 0.85f * e));
        }
        at = dot + std::string("·").size();
      }
    }
    y = ly + 40 * u;
  }

  // The sisters at a whole-number scale on the right, between the logo and the entries, their feet going into the
  // night the entries stand on; the gold light behind them.
  {
    const float room_h = list_y + 40 * u - y;
    const float k = piece_scale("sisters", W * 0.80f, room_h);
    int w = 0, h = 0;
    if (k > 0 && art_.get("sisters", &w, &h)) {
      const float dw = static_cast<float>(w) * k, dh = static_cast<float>(h) * k;
      const float cx = std::round(W - 60 * u - dw / 2 + (1 - e) * 70 * u);
      const float top = std::round(list_y + 40 * u - dh);
      fill_glow(r_, cx, top + dh * 0.75f, dw * 0.8f, rgb(kGold, 0.26f * art_a));
      draw_piece("sisters", cx, top, static_cast<int>(k), art_a * e, true);
    } else {
      const float px = std::round(W * 0.42f);
      const InkLog::Mute picture(ink_log());  // a picture, not words
      text_.draw("薔", W - 90 * u - px, y + px, Weight::kDisplay, px, rgb(kPaleRose, 0.14f * e));
      text_.draw("薇", W - 90 * u - px, y + 2 * px, Weight::kDisplay, px, rgb(kPaleRose, 0.14f * e));
    }
    // Night rising behind the entries, over the sisters' feet.
    fill_gradient_v(r_, {0, list_y - 150 * u, W, 150 * u}, rgb(kNight, 0), rgb(kNight, 0.82f));
    fill_rect(r_, {0, list_y, W, H - list_y}, rgb(kNight, 0.82f));
    if (k > 0 && art_.get("sisters", &w, &h)) {
      // The piece's foot is a straight cut: night whole there, so no edge shows through.
      const float dw = static_cast<float>(w) * k, foot = std::round(list_y + 40 * u);
      const float cx = std::round(W - 60 * u - dw / 2 + (1 - e) * 70 * u);
      fill_gradient_v(r_, {cx - dw / 2, foot - 36 * u, dw, 36 * u}, rgb(kNight, 0), rgb(kNight, 0.9f));
      fill_rect(r_, {cx - dw / 2, foot, dw, std::round(2 * u)}, rgb(kNight, 0.9f));
    }
  }
  draw_list(list, Page::kTitle, left + 44 * u, list_y, row_h, left + 560 * u, 3, 42 * u, true, 460 * u,
            std::round(kTitleBandInset * u));
  draw_session_note(st);
  draw_keys({{cap(Nav::kConfirm), tr(S::kSelect)}, {cap(Nav::kBack), tr(S::kGamesKey)}});
}

void Ui::session_note(const GameDesc *session, const GameDesc *other) {
  note_session_ = session;
  note_other_ = other;
  note_seen_ = 0;
}

void Ui::draw_session_note(const UiState &st) {
  // A panel low on the right, over the sisters' feet and clear of the entries: a crimson edge, the small gold heading
  // the Records page uses, what counts in bold and where the other game is started under it, and a gold rule that
  // runs down as the note's time on the menu does. It slides in, stays its time on the title menu and fades.
  note_alpha_ = 0;
  if (!note_session_ || !note_other_ || under_) return;
  // It is about the game it was shown for: another game's menu ends it.
  if (st.game != note_other_) note_seen_ = kSessionNoteFor;
  const float dt = std::clamp(now_ - last_now_, 0.0f, 0.1f);
  if (note_seen_ >= kSessionNoteFor) return;
  note_seen_ += dt;
  const float a = ease(clamp01(note_seen_ / 0.45f)) * clamp01((kSessionNoteFor - note_seen_) / 0.6f);
  if (a <= 0) return;
  note_alpha_ = a;
  const float u = s_, W = static_cast<float>(W_), H = static_cast<float>(H_);
  const bool ja = japanese();
  const std::string session = ja ? note_session_->title_ja : note_session_->title_en;
  const std::string other = ja ? note_other_->title_ja : note_other_->title_en;
  const float pw = std::round(tall_ ? W - 2 * edge() : std::min(760 * u, W * 0.42f)), pad = std::round(40 * u),
              tw = pw - pad - 34 * u;
  const float head_px = 26 * u, body_px = 21 * u, head_lh = std::round(36 * u), body_lh = std::round(31 * u);
  const std::vector<std::string> head =
      text_.wrap(format(tr(S::kSessionOnlyFor), {session}), Weight::kBold, head_px, tw);
  const std::vector<std::string> body =
      text_.wrap(format(tr(S::kSessionOtherTile), {other}), Weight::kRegular, body_px, tw);
  const float label_h = std::round(34 * u);
  const float ph = std::round(30 * u + label_h + static_cast<float>(head.size()) * head_lh + 10 * u +
                              static_cast<float>(body.size()) * body_lh + 26 * u);
  const float slide = (1 - ease(clamp01(note_seen_ / 0.45f))) * 60 * u;
  // Upright: over the sisters, above the entries.
  const SDL_FRect panel = tall_ ? SDL_FRect{std::round(W - edge() - pw + slide), std::round(title_list_y_ - 40 * u - ph), pw, ph}
                                : SDL_FRect{std::round(W - 140 * u - pw + slide), std::round(H - 118 * u - ph), pw, ph};
  note_rect_ = panel;
  // A soft dark around it, so the art behind recedes, then the panel itself.
  fill_glow(r_, panel.x + pw / 2, panel.y + ph / 2, pw * 0.75f, rgb(kShade, 0.55f * a));
  fill_rect(r_, panel, rgb(kDeepNavy, 0.92f * a));
  fill_rect(r_, {panel.x, panel.y, std::round(6 * u), ph}, rgb(kCrimson, a));
  const InkLog::Region in_panel(ink_log(), "the session note", panel);
  const float x = panel.x + pad;
  float y = panel.y + 30 * u;
  {
    const float cy = y + label_h / 2 - 4 * u;
    fill_rect(r_, {x, std::round(cy) - 1 * u, 26 * u, std::max(1.0f, std::round(2 * u))}, rgb(kGold, a));
    type_mid(tr(S::kRecordsAchievements), x + 40 * u, cy, Face::kSmall, 2, Weight::kBold, 18 * u, rgb(kGold, a));
    y += label_h;
  }
  for (const std::string &l : head) {
    text_mid(text_, l, x, y + head_lh / 2, Weight::kBold, head_px, rgb(kCream, a));
    y += head_lh;
  }
  y += 10 * u;
  for (const std::string &l : body) {
    text_mid(text_, l, x, y + body_lh / 2, Weight::kRegular, body_px, rgb(kCream, 0.78f * a));
    y += body_lh;
  }
  // The time left, as a rule along the foot.
  const float left_of = clamp01(1 - note_seen_ / kSessionNoteFor);
  fill_rect(r_, {panel.x + 6 * u, panel.y + ph - std::max(1.0f, std::round(2 * u)), (pw - 6 * u) * left_of,
                 std::max(1.0f, std::round(2 * u))},
            rgb(kGold, 0.7f * a));
}

void Ui::draw_frozen_game(const UiState &st, float dim) {
  const float W = static_cast<float>(W_), H = static_cast<float>(H_);
  fill_rect(r_, {0, 0, W, H}, rgb(0x000000));
  if (!st.game_tex) return;
  // The game softened behind everything: drawn small, then large, each step smoothed.
  if (!blur_small_) {
    blur_small_ = SDL_CreateTexture(r_, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_TARGET, 24, 32);
    blur_mid_ = SDL_CreateTexture(r_, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_TARGET, 96, 128);
    if (blur_small_) SDL_SetTextureScaleMode(blur_small_, SDL_SCALEMODE_LINEAR);
    if (blur_mid_) SDL_SetTextureScaleMode(blur_mid_, SDL_SCALEMODE_LINEAR);
  }
  SDL_Texture *target = SDL_GetRenderTarget(r_);
  if (blur_small_ && blur_mid_) {
    SDL_SetTextureScaleMode(st.game_tex, SDL_SCALEMODE_LINEAR);
    SDL_SetRenderTarget(r_, blur_small_);
    SDL_RenderTexture(r_, st.game_tex, nullptr, nullptr);
    SDL_SetRenderTarget(r_, blur_mid_);
    SDL_RenderTexture(r_, blur_small_, nullptr, nullptr);
    SDL_SetRenderTarget(r_, target);
    SDL_SetTextureScaleMode(st.game_tex, SDL_SCALEMODE_NEAREST);
    const float rot = static_cast<float>(set_.rotation);
    const bool side = set_.rotation == 90 || set_.rotation == 270;
    const float cw = side ? H : W, chh = side ? W : H;
    const float k = std::max(cw / 96, chh / 128);
    const SDL_FRect d{(W - 96 * k) / 2, (H - 128 * k) / 2, 96 * k, 128 * k};
    SDL_RenderTextureRotated(r_, blur_mid_, nullptr, &d, rot, nullptr, SDL_FLIP_NONE);
  }
  fill_rect(r_, {0, 0, W, H}, rgb(kDeepNavy, 0.62f));
  // The game itself where it was, dimmed: it is stopped, not gone (pages full of words show only the softened one).
  if (dim >= 1) return;
  SDL_RenderTextureRotated(r_, st.game_tex, nullptr, &st.game_rect, static_cast<float>(set_.rotation), nullptr,
                           SDL_FLIP_NONE);
  fill_rect(r_, st.game_rect, rgb(kDeepNavy, dim));
}

void Ui::draw_pause_tall(const UiState &st) {
  // Upright: the stopped game where it stands, the logo and the stage and score as the game shows them over its top,
  // and the entries on a sheet rising from the foot.
  const float u = s_, W = static_cast<float>(W_), H = static_cast<float>(H_);
  const float e = ease(t() / 0.4f);
  draw_frozen_game(st, 0.25f + 0.2f * e);
  const std::vector<Item> list = items(Page::kPause);
  const float left = std::round(72 * u), row_h = 84 * u, band_h = 104 * u;
  const float sheet_full = std::round(band_h + 50 * u + row_h * static_cast<float>(list.size()) + 40 * u + 170 * u);
  const float top = std::round(H - sheet_full * (0.6f + 0.4f * e));
  fill_gradient_v(r_, {0, top, W, H - top}, rgb(kNavy, 0.92f), rgb(kDeepNavy, 0.96f));
  fill_rect(r_, {0, top, W, std::round(3 * u)}, rgb(kCrimson, 0.9f * e));
  fill_gradient_v(r_, {0, top - 60 * u, W, 60 * u}, rgb(0x000000, 0), rgb(0x000000, 0.35f * e));
  {
    const float by = top + 3 * u;
    fill_gradient_v(r_, {0, by, W * e, band_h}, rgb(kTealLight, 0.95f), rgb(kTealDark, 0.95f));
    fill_rect(r_, {0, by, W * e, std::max(1.0f, 1.5f * u)}, rgb(kTealRule, 0.55f));
    const float te = type_mid(tr(S::kPaused), left - (1 - e) * 40 * u, std::round(by + band_h / 2), Face::kLarge, 4,
                              Weight::kDisplay, 60 * u, rgb(kCream, e));
    // The program's name small at the band's right.
    const float nw = type_width("ROSE GARDEN", Face::kSmall, 2, Weight::kBold, 19 * u);
    if (te + 120 * u < W - left - nw) {
      fill_rect(r_, {W - left - nw - 60 * u, std::round(by + band_h / 2), 44 * u, std::max(1.0f, std::round(2 * u))},
                rgb(kGold, 0.95f * e));
      type_mid("ROSE GARDEN", W - left - nw, std::round(by + band_h / 2), Face::kSmall, 2, Weight::kBold, 19 * u,
               rgb(kCream, 0.8f * e));
    }
  }
  const float ly = top + 3 * u + band_h + 40 * u;
  draw_list(list, Page::kPause, left, ly, row_h, std::round(W * 0.62f), 3, 42 * u, false, W * 0.62f - left - 26 * u);
  // Above the sheet, over the stopped game: the logo, then the stage, the score and the top score side by side.
  {
    const float k = piece_scale("logo", W * 0.62f, 150 * u);
    int w = 0, h = 0;
    float y = 70 * u;
    if (k > 0 && art_.get("logo", &w, &h)) {
      draw_piece("logo", W / 2, y, static_cast<int>(k), 0.9f * e, true);
      y += static_cast<float>(h) * k + 50 * u;
    }
    std::vector<std::pair<std::string, std::pair<std::string, Face>>> cells;
    if (!st.stage.empty()) cells.push_back({tr(S::kHudStage), {st.stage, Face::kSmall}});
    if (st.score >= 0) cells.push_back({tr(S::kHudScore), {std::to_string(st.score), Face::kNumerals}});
    if (st.top >= 0) cells.push_back({tr(S::kHudTop), {std::to_string(st.top), Face::kNumerals}});
    if (!cells.empty()) {
      const float cw = std::floor((W - 2 * left) / static_cast<float>(cells.size()));
      const float ph = std::round(120 * u);
      fill_rect(r_, {left - 20 * u, y - 20 * u, W - 2 * left + 40 * u, ph}, rgb(kDeepNavy, 0.72f * e));
      for (size_t i = 0; i < cells.size(); ++i) {
        const float cx = std::round(left + cw * (static_cast<float>(i) + 0.5f));
        const auto &[label, value] = cells[i];
        int kl = 3;
        while (kl > 1 && type_width(label, Face::kSmall, kl, Weight::kBold, 30 * u) > cw - 30 * u) --kl;
        type_mid(label, cx - type_width(label, Face::kSmall, kl, Weight::kBold, 30 * u) / 2, y + 16 * u, Face::kSmall, kl,
                 Weight::kBold, 30 * u, rgb(kGold, e));
        int kv = value.second == Face::kSmall ? 4 : 3;
        while (kv > 1 && type_width(value.first, value.second, kv, Weight::kBold, 30 * u) > cw - 30 * u) --kv;
        type_mid(value.first, cx - type_width(value.first, value.second, kv, Weight::kBold, 30 * u) / 2, y + 62 * u,
                 value.second, kv, Weight::kBold, 30 * u,
                 value.second == Face::kSmall ? rgb(kCream, e) : SDL_FColor{1, 1, 1, e});
      }
    }
  }
  // At the sheet's foot, over the keys: the replay being watched, or the casual mark.
  if (st.replay || st.casual) {
    const float my = std::round(H - 150 * u);
    if (st.replay) {
      const float x = type_mid(tr(S::kBadgeReplay), left, my, Face::kSmall, 2, Weight::kBold, 18 * u, rgb(kGold, e));
      const float wx = text_mid(text_, st.replay_when, x + 16 * u, my, Weight::kRegular, 20 * u, rgb(kCream, 0.75f * e));
      // A clip's marks on the same line, after a small crimson dot.
      if (const std::string marks = clip_marks_text(st); !marks.empty()) {
        fill_circle(r_, wx + 34 * u, my, 6 * u, rgb(kCrimson, e));
        text_mid(text_, marks, wx + 50 * u, my, Weight::kRegular, 20 * u, rgb(kCream, 0.85f * e));
      }
    } else {
      fill_circle(r_, left + 6 * u, my, 6 * u, rgb(kCrimson, e));
      type_mid(tr(S::kBadgeCasual), left + 22 * u, my, Face::kSmall, 2, Weight::kBold, 18 * u, rgb(kCream, 0.85f * e));
    }
  }
  draw_keys({{cap(Nav::kConfirm), tr(S::kSelect)}, {cap(Nav::kBack), tr(S::kResume)}}, left / u, 36);
}

void Ui::draw_pause(const UiState &st) {
  if (tall_) {
    draw_pause_tall(st);
    return;
  }
  const float u = s_, W = static_cast<float>(W_), H = static_cast<float>(H_);
  const float e = ease(t() / 0.4f);
  draw_frozen_game(st, 0.25f + 0.2f * e);
  const std::vector<Item> list = items(Page::kPause);
  // A narrow margin: the panel is about as wide as the room left of the game, and the entries want it all. They are
  // set at the title menu's size (three times the chrome letters), so the panel is at least as wide as the longest
  // entry with its lock needs, over the stopped game if it must be.
  const float left = std::round(64 * u);
  float need = 0;
  for (const Item &it : list)
    need = std::max(need, type_width(tr(it.label), Face::kLarge, 3, Weight::kBold, 42 * u) +
                              (it.kind == K::kLocked ? 40 * u : 0));
  const float pw_full = std::max(std::min(620 * u, std::max(520 * u, st.game_rect.x - 10 * u)), left + need + 30 * u);
  const float pw = pw_full * (0.6f + 0.4f * e);
  // The panel: deep navy from the left edge, a crimson rule at its edge.
  fill_gradient_h(r_, {0, 0, pw, H}, rgb(kDeepNavy, 0.94f), rgb(kNavy, 0.90f));
  fill_rect(r_, {pw - 3 * u, 0, 3 * u, H}, rgb(kCrimson, 0.9f * e));
  fill_gradient_h(r_, {pw, 0, 60 * u, H}, rgb(0x000000, 0.35f * e), rgb(0x000000, 0));
  // The title on the grey-teal band.
  {
    const float by = 120 * u, bh = 104 * u;
    fill_gradient_v(r_, {0, by, (pw - 3 * u) * e, bh}, rgb(kTealLight, 0.95f), rgb(kTealDark, 0.95f));
    fill_rect(r_, {0, by, (pw - 3 * u) * e, std::max(1.0f, 1.5f * u)}, rgb(kTealRule, 0.55f));
    type_mid(tr(S::kPaused), left - (1 - e) * 40 * u, std::round(by + bh / 2), Face::kLarge, 4, Weight::kDisplay,
             60 * u, rgb(kCream, e));
    fill_rect(r_, {left, by - 35 * u, 44 * u, std::max(1.0f, std::round(2 * u))}, rgb(kGold, 0.95f * e));
    type_mid("ROSE GARDEN", left + 60 * u, by - 34 * u, Face::kSmall, 2, Weight::kBold, 19 * u, rgb(kCream, 0.8f * e));
  }
  // Eight entries (a replay with a clip marked, a credit with its folder of screenshots and clips) are set closer, so
  // they stand clear of the replay's line and the keys at the foot.
  const float ly = 280 * u;
  const float row_h = std::min(84 * u, std::floor((H - ly - (clip_marks_text(st).empty() ? 200 : 236) * u) /
                                                  static_cast<float>(std::max<size_t>(1, list.size()))));
  // Without a band reaching past the panel: the band ends at the panel's edge.
  // The selected entry stands 10 px further in; the crimson rule takes the panel's last pixels.
  draw_list(list, Page::kPause, left, ly, row_h, pw - 3 * u, 3, 42 * u, false, pw_full - left - 26 * u);
  // Right of the game: the logo, then the stage and the score as the game itself shows them, in its own letters.
  {
    const float x0 = st.game_rect.x + st.game_rect.w, room = W - x0;
    const float cx = std::round(x0 + room / 2);
    const float k = piece_scale("logo", room - 120 * u, 160 * u);
    int w = 0, h = 0;
    float y = 110 * u;
    if (k > 0 && room > 300 * u && art_.get("logo", &w, &h)) {
      draw_piece("logo", cx, y, static_cast<int>(k), 0.9f * e, true);
      y += static_cast<float>(h) * k + 90 * u;
    }
    auto centred = [&](const std::string &s, float cy, Face f, int kk, SDL_FColor c) {
      // The largest whole scale up to `kk` that fits the room.
      while (kk > 1 && type_width(s, f, kk, Weight::kBold, 30 * u) > room - 80 * u) --kk;
      type_mid(s, cx - type_width(s, f, kk, Weight::kBold, 30 * u) / 2, cy, f, kk, Weight::kBold, 30 * u, c);
    };
    if (room > 300 * u) {
      if (!st.stage.empty()) {
        centred(tr(S::kHudStage), y, Face::kSmall, 3, rgb(kGold, e));
        // The stage's name in the letters and the capitals the game shows it in.
        centred(st.stage, y + 52 * u, Face::kSmall, 5, rgb(kCream, e));
        y += 150 * u;
      }
      if (st.score >= 0) {
        centred(tr(S::kHudScore), y, Face::kSmall, 3, rgb(kGold, e));
        centred(std::to_string(st.score), y + 52 * u, Face::kNumerals, 3, SDL_FColor{1, 1, 1, e});
        y += 150 * u;
      }
      if (st.top >= 0) {
        centred(tr(S::kHudTop), y, Face::kSmall, 3, rgb(kGold, e));
        centred(std::to_string(st.top), y + 46 * u, Face::kNumerals, 2, SDL_FColor{1, 1, 1, 0.85f * e});
      }
    }
  }
  // Under the list: the replay being watched, or the casual mark of a credit that loaded a state or changed speed.
  if (st.replay || st.casual) {
    const std::string marks = clip_marks_text(st);
    const float my = std::round(H - 148 * u - (marks.empty() ? 0 : 36 * u));
    fill_rect(r_, {left, my - 40 * u, 44 * u, std::max(1.0f, std::round(2 * u))}, rgb(kCream, 0.22f * e));
    if (st.replay) {
      const float x = type_mid(tr(S::kBadgeReplay), left, my, Face::kSmall, 2, Weight::kBold, 18 * u, rgb(kGold, e));
      text_mid(text_, st.replay_when, x + 16 * u, my, Weight::kRegular, 20 * u, rgb(kCream, 0.75f * e));
      // A clip's marks under it: a small crimson dot, as a recording's, and where the stretch begins (and ends).
      if (!marks.empty()) {
        const float cy = my + 36 * u;
        fill_circle(r_, left + 6 * u, cy, 6 * u, rgb(kCrimson, e));
        text_mid(text_, marks, left + 22 * u, cy, Weight::kRegular, 20 * u, rgb(kCream, 0.85f * e));
      }
    } else {
      fill_circle(r_, left + 6 * u, my, 6 * u, rgb(kCrimson, e));
      type_mid(tr(S::kBadgeCasual), left + 22 * u, my, Face::kSmall, 2, Weight::kBold, 18 * u, rgb(kCream, 0.85f * e));
    }
  }
  // Inside the panel, in line with the list.
  draw_keys({{cap(Nav::kConfirm), tr(S::kSelect)}, {cap(Nav::kBack), tr(S::kResume)}}, left / u, 36,
            pw_full - left - 30 * u);
}

void Ui::draw_restarting(const UiState &st) {
  const float u = s_, W = static_cast<float>(W_), H = static_cast<float>(H_);
  draw_frozen_game(st, 0.6f);
  const float e = ease(t() / 0.4f);
  const float cw = 860 * u, ch = 300 * u, x = std::round((W - cw) / 2), y = std::round((H - ch) / 2);
  fill_rect(r_, {x, y, cw, ch}, rgb(kDeepNavy, 0.94f * e));
  const InkLog::Region in_box(ink_log(), "the restart box", {x, y, cw, ch});
  fill_rect(r_, {x, y, 6 * u, ch}, rgb(kCrimson, e));
  // The same box while a replay runs on to a moment of the rank's story.
  type_base(tr(st.seeking ? S::kRankGoing : S::kRestarting), x + 60 * u, y + 100 * u, Face::kLarge, 3, Weight::kDisplay,
            50 * u, rgb(kCream, e));
  float yy = y + 160 * u;
  for (const std::string &l : text_.wrap(tr(st.seeking ? S::kRankGoingNote : S::kRestartingNote), Weight::kRegular, 25 * u,
                                         cw - 120 * u)) {
    text_.draw(l, x + 60 * u, yy, Weight::kRegular, 25 * u, rgb(kCream, 0.78f * e));
    yy += 38 * u;
  }
  const float bw = cw - 120 * u, by = y + ch - 50 * u;
  fill_rect(r_, {x + 60 * u, by, bw, std::round(6 * u)}, rgb(kCream, 0.15f * e));
  fill_rect(r_, {x + 60 * u, by, std::round(bw * clamp01(st.restart_progress)), std::round(6 * u)}, rgb(kGold, e));
  if (st.seeking) draw_keys({{cap(Nav::kBack), tr(S::kBack)}});
}

}  // namespace rg
