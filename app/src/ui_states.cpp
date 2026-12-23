// The save-state slots (ui.h): saving and loading.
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
// Save states and replays: the slots (a grid of the moments saved, with the selected one's details beside it), the
// recorded credits (a list, with the picture each ended on), the end of a replay, and the marks over the game in play.

namespace {

constexpr int kSlotCols = 5;  // the slots' grid: two rows of five

}  // namespace

void Ui::states_nav(Nav n) {
  const int sel = selection(Page::kStates);
  const SlotView *slot =
      st_ && sel < static_cast<int>(st_->slots.size()) ? &st_->slots[static_cast<size_t>(sel)] : nullptr;
  auto to = [&](int i) {
    i = std::clamp(i, 0, kStateSlots - 1);
    if (i == sel) return;
    sel_[Page::kStates] = i;
    armed_ = Armed::kNone;
    play(UiSound::kMove, 1.0f + 0.03f * static_cast<float>(i));
  };
  auto refuse = [&](const std::string &why) {
    play(UiSound::kLocked);
    shake_t0_ = now_;
    if (!why.empty()) toast(why);
  };
  switch (n) {
    case Nav::kLeft: to(sel - 1); return;
    case Nav::kRight: to(sel + 1); return;
    case Nav::kUp: if (sel >= kSlotCols) to(sel - kSlotCols); return;
    case Nav::kDown: if (sel < kSlotCols) to(sel + kSlotCols); return;
    case Nav::kPrevTab:
    case Nav::kNextTab:
      set_states_saving(!states_save_);
      play(UiSound::kPage);
      return;
    case Nav::kAlt:  // delete, asked once
      if (!slot || !slot->used) return refuse({});
      if (armed_ == Armed::kDelete && armed_index_ == sel) {
        armed_ = Armed::kNone;
        action_index = sel;
        actions.push_back(Action::kDeleteState);
        play(UiSound::kBack);
        return;
      }
      armed_ = Armed::kDelete;
      armed_index_ = sel;
      armed_t0_ = now_;
      play(UiSound::kAdjust, 0.8f);
      return;
    case Nav::kConfirm:
      if (st_ && st_->saving) return refuse({});
      if (states_save_) {
        // A slot in use is saved over at the second press.
        if (slot && slot->used && !(armed_ == Armed::kOverwrite && armed_index_ == sel)) {
          armed_ = Armed::kOverwrite;
          armed_index_ = sel;
          armed_t0_ = now_;
          play(UiSound::kAdjust, 0.8f);
          return;
        }
        armed_ = Armed::kNone;
        action_index = sel;
        actions.push_back(Action::kSaveState);
        play(UiSound::kConfirm);
        return;
      }
      if (!slot || !slot->used) return refuse(tr(S::kSlotEmptyLoad));
      if (!slot->problem.empty())
        return refuse(fmt(fmt(tr(S::kSlotReadFailed), std::to_string(sel + 1)).c_str(), slot->problem));
      action_index = sel;
      actions.push_back(Action::kLoadState);
      play(UiSound::kConfirm);
      return;
    default: return;
  }
}

void Ui::draw_states(const UiState &st) {
  const float u = s_, W = static_cast<float>(W_), H = static_cast<float>(H_);
  draw_frozen_game(st, 1.0f);
  fill_rect(r_, {0, 0, W, H}, rgb(kDeepNavy, 0.35f));
  const float left = edge();
  draw_header(tr(S::kStatesTitle), 170 * u);
  draw_tabs({tr(S::kSaveState), tr(S::kLoadState)}, states_save_ ? 0 : 1, std::round(250 * u), 1);
  const int sel = selection(Page::kStates);
  const float e = ease((t() - 0.05f) / 0.45f);

  // The grid: two rows of five, each slot's picture with when it was saved under it.
  // Upright: the grid as wide as the page, the selected slot's panel under it.
  const float pad = std::round(12 * u), gap = std::round(24 * u);
  const float pic_w = tall_ ? std::floor((W - 2 * left - static_cast<float>(kSlotCols - 1) * gap) /
                                         static_cast<float>(kSlotCols)) - 2 * pad
                            : std::round(156 * u),
              pic_h = tall_ ? std::round(pic_w * 4 / 3) : std::round(208 * u);
  const float card_w = pic_w + 2 * pad, card_h = pic_h + pad + std::round(72 * u);
  const float gx = left, gy = std::round((tall_ ? std::max(332 * u, tabs_bottom_ + 50 * u) : 332 * u));
  auto card_at = [&](float col, float row) {
    return SDL_FRect{std::round(gx + col * (card_w + gap)), std::round(gy + row * (card_h + gap)), card_w, card_h};
  };
  {
    // The selected frame glides from slot to slot.
    const float dt = std::clamp(now_ - last_now_, 0.0f, 0.1f), k = 1 - std::exp(-dt * 16);
    const auto col = static_cast<float>(sel % kSlotCols), row = static_cast<float>(sel / kSlotCols);
    if (states_ax_ < 0) states_ax_ = col, states_ay_ = row;
    states_ax_ += (col - states_ax_) * k;
    states_ay_ += (row - states_ay_) * k;
  }
  const float shake = now_ - shake_t0_ < 0.3f ? std::sin((now_ - shake_t0_) * 60) * 6 * u * (1 - (now_ - shake_t0_) / 0.3f) : 0;
  for (int i = 0; i < kStateSlots; ++i) {
    const SDL_FRect c = card_at(static_cast<float>(i % kSlotCols), static_cast<float>(i / kSlotCols));
    const float ec = ease((t() - 0.025f * static_cast<float>(i)) / 0.4f);
    fill_rect(r_, {c.x, c.y + (1 - ec) * 30 * u, c.w, c.h}, rgb(kDeepNavy, 0.86f * ec));
  }
  {
    const SDL_FRect b = card_at(states_ax_, states_ay_);
    const float m = std::round(5 * u);
    fill_gradient_v(r_, {b.x - m + shake, b.y - m, b.w + 2 * m, b.h + 2 * m}, rgb(kTealLight, 0.95f * e),
                    rgb(kTealDark, 0.95f * e));
    fill_rect(r_, {b.x - m + shake, b.y + b.h + m - std::round(4 * u), b.w + 2 * m, std::round(4 * u)}, rgb(kCrimson, e));
  }
  for (int i = 0; i < kStateSlots; ++i) {
    const SlotView sv = i < static_cast<int>(st.slots.size()) ? st.slots[static_cast<size_t>(i)] : SlotView{};
    const bool on = i == sel;
    const float ec = ease((t() - 0.025f * static_cast<float>(i)) / 0.4f);
    SDL_FRect c = card_at(static_cast<float>(i % kSlotCols), static_cast<float>(i / kSlotCols));
    c.y += (1 - ec) * 30 * u;
    if (on) c.x += shake;
    hits_.push_back({c, 0, i});
    const InkLog::Region in_card(ink_log(), "its slot card", c);
    const float px = c.x + pad, py = c.y + pad;
    if (sv.used && sv.picture) {
      SDL_SetTextureScaleMode(sv.picture, SDL_SCALEMODE_LINEAR);
      SDL_SetTextureAlphaModFloat(sv.picture, ec);
      const SDL_FRect d{px, py, pic_w, pic_h};
      SDL_RenderTexture(r_, sv.picture, nullptr, &d);
      SDL_SetTextureAlphaModFloat(sv.picture, 1);
    } else {
      fill_rect(r_, {px, py, pic_w, pic_h}, rgb(kPlate, 0.92f * ec));
      if (on && states_save_ && st.game_tex) {
        // The moment that would be saved, faint in the empty slot (the live picture is drawn opaque elsewhere: its
        // blending is lent here and given back).
        SDL_BlendMode was = SDL_BLENDMODE_NONE;
        SDL_GetTextureBlendMode(st.game_tex, &was);
        SDL_SetTextureBlendMode(st.game_tex, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(st.game_tex, SDL_SCALEMODE_LINEAR);
        SDL_SetTextureAlphaModFloat(st.game_tex, 0.3f * ec);
        const SDL_FRect d{px, py, pic_w, pic_h};
        SDL_RenderTexture(r_, st.game_tex, nullptr, &d);
        SDL_SetTextureAlphaModFloat(st.game_tex, 1);
        SDL_SetTextureScaleMode(st.game_tex, SDL_SCALEMODE_NEAREST);
        SDL_SetTextureBlendMode(st.game_tex, was);
      }
      stroke_rect(r_, {px, py, pic_w, pic_h}, std::max(1.0f, std::round(1.5f * u)), rgb(kCream, 0.14f * ec));
      const std::string num = std::to_string(i + 1);
      // In the game's letters at five times their size; two figures smaller, to stay inside the frame.
      int k = 5;
      const float size = 80 * u;
      while (k > 2 && type_width(num, Face::kLarge, k, Weight::kDisplay, size) > pic_w - 28 * u) --k;
      const float nw = type_width(num, Face::kLarge, k, Weight::kDisplay, size);
      type_mid(num, px + (pic_w - nw) / 2, py + pic_h / 2, Face::kLarge, k, Weight::kDisplay, size,
               rgb(kCream, (on ? 0.32f : 0.16f) * ec));
    }
    // The slot's number on a small plate at the picture's corner, and a crimson point for a casual credit.
    if (sv.used) {
      const std::string num = std::to_string(i + 1);
      const float nw = type_width(num, Face::kSmall, 2, Weight::kBold, 18 * u);
      fill_rect(r_, {px, py, std::round(nw + 18 * u), std::round(30 * u)}, rgb(kDeepNavy, 0.86f * ec));
      type_mid(num, px + 9 * u, py + 15 * u, Face::kSmall, 2, Weight::kBold, 18 * u, rgb(kGold, ec));
      if (sv.casual) fill_circle(r_, px + pic_w - 12 * u, py + 12 * u, 6 * u, rgb(kCrimson, ec));
    }
    const SDL_FColor ink = on ? SDL_FColor{1, 1, 1, ec} : rgb(kCream, 0.9f * ec);
    const float ty = py + pic_h + 30 * u;
    if (!sv.used) {
      text_mid(text_, tr(S::kSlotEmpty), px, ty, Weight::kRegular, 20 * u, on ? ink : rgb(kCream, 0.45f * ec));
    } else if (!sv.problem.empty()) {
      text_mid(text_, "—", px, ty, Weight::kRegular, 20 * u, ink);
    } else {
      text_mid(text_, elide_end(text_, sv.saved_date, Weight::kBold, 19 * u, pic_w), px, ty, Weight::kBold, 19 * u, ink);
      const float x2 = text_mid(text_, sv.saved_clock, px, ty + 27 * u, Weight::kBold, 17 * u,
                                on ? SDL_FColor{1, 1, 1, ec} : rgb(kGold, 0.9f * ec));
      if (!sv.stage.empty())
        text_mid(text_, elide_end(text_, sv.stage, Weight::kRegular, 17 * u, px + pic_w - x2 - 10 * u), x2 + 10 * u,
                 ty + 27 * u, Weight::kRegular, 17 * u, on ? SDL_FColor{1, 1, 1, 0.85f * ec} : rgb(kCream, 0.62f * ec));
    }
  }

  // Beside the grid: the selected slot, what Enter does to it, and what it costs.
  const float gw = static_cast<float>(kSlotCols) * card_w + static_cast<float>(kSlotCols - 1) * gap;
  const float px = tall_ ? gx : std::round(gx + gw + 64 * u), pw = std::round(tall_ ? gw : W - px - 120 * u);
  const float py = tall_ ? std::round(gy + 2 * card_h + gap + 40 * u) : gy - std::round(5 * u);
  const float ph = std::round(tall_ ? H - 150 * u - py : 2 * card_h + gap + 10 * u);
  const float ep = ease((t() - 0.1f) / 0.5f);
  if (pw > 200 * u) {
    const SlotView sv = sel < static_cast<int>(st.slots.size()) ? st.slots[static_cast<size_t>(sel)] : SlotView{};
    fill_rect(r_, {px, py, pw, ph}, rgb(kDeepNavy, 0.88f * ep));
    const InkLog::Region in_detail(ink_log(), "the slot panel", {px, py, pw, ph});
    fill_rect(r_, {px, py, pw, std::max(1.0f, std::round(2 * u))}, rgb(kGold, 0.6f * ep));
    // Upright, the panel has room for the slot's picture large, at its right.
    float big_w = 0;
    if (tall_) {
      const float bh = std::round(std::min(ph - 80 * u, 560 * u)), bw = std::round(bh * 3 / 4);
      const SDL_FRect d{std::round(px + pw - 40 * u - bw), std::round(py + 40 * u), bw, bh};
      if (bw < pw * 0.5f) {
        big_w = bw + 40 * u;
        if (sv.used && sv.picture) {
          SDL_SetTextureScaleMode(sv.picture, SDL_SCALEMODE_LINEAR);
          SDL_SetTextureAlphaModFloat(sv.picture, ep);
          SDL_RenderTexture(r_, sv.picture, nullptr, &d);
          SDL_SetTextureAlphaModFloat(sv.picture, 1);
        } else {
          // No picture: the slot's number large in its frame, as on its card.
          fill_rect(r_, d, rgb(kPlate, 0.92f * ep));
          const std::string num = std::to_string(sel + 1);
          int k = 12;
          while (k > 2 && type_width(num, Face::kLarge, k, Weight::kDisplay, 200 * u) > bw * 0.6f) --k;
          const float nw = type_width(num, Face::kLarge, k, Weight::kDisplay, 200 * u);
          const InkLog::Mute drawn(ink_log());  // a picture, not words
          type_mid(num, d.x + (bw - nw) / 2, d.y + bh / 2, Face::kLarge, k, Weight::kDisplay, 200 * u,
                   rgb(kCream, 0.16f * ep));
        }
        stroke_rect(r_, d, std::max(1.0f, std::round(1.5f * u)), rgb(kCream, 0.14f * ep));
      }
    }
    const float ix = px + 40 * u, iw = pw - 80 * u - big_w;
    float y = py + 70 * u;
    type_mid(fmt(tr(S::kSlotN), std::to_string(sel + 1)), ix, y, Face::kLarge, 3, Weight::kDisplay, 44 * u,
             rgb(kCream, ep));
    y += 70 * u;
    auto label = [&](const std::string &s, float yy) {
      type_mid(s, ix, yy, Face::kSmall, 2, Weight::kBold, 18 * u, rgb(kGold, 0.95f * ep));
    };
    // The stage and the score, as the game showed them.
    auto stage_score = [&](const std::string &stage, long long score, float a) {
      if (!stage.empty()) {
        label(tr(S::kReplayStage), y);
        int k = 3;
        while (k > 1 && type_width(stage, Face::kSmall, k, Weight::kBold, 28 * u) > iw) --k;
        type_mid(stage, ix, y + 40 * u, Face::kSmall, k, Weight::kBold, 28 * u, rgb(kCream, a * ep));
        y += 100 * u;
      }
      if (score >= 0) {
        label(tr(S::kReplayScore), y);
        type_mid(std::to_string(score), ix, y + 40 * u, Face::kNumerals, 2, Weight::kBold, 30 * u,
                 SDL_FColor{1, 1, 1, a * ep});
        y += 100 * u;
      }
    };
    if (sv.used && sv.problem.empty()) {
      label(tr(S::kSavedOn), y);
      text_mid(text_, sv.saved, ix, y + 38 * u, Weight::kBold, 26 * u, rgb(kCream, ep));
      y += 96 * u;
      stage_score(sv.stage, sv.score, 1.0f);
      if (sv.casual) {
        fill_circle(r_, ix + 6 * u, y, 6 * u, rgb(kCrimson, ep));
        type_mid(tr(S::kBadgeCasual), ix + 22 * u, y, Face::kSmall, 2, Weight::kBold, 18 * u, rgb(kCream, 0.85f * ep));
      }
    } else if (sv.used) {
      const std::string why = fmt(fmt(tr(S::kSlotReadFailed), std::to_string(sel + 1)).c_str(), sv.problem);
      for (const std::string &l : text_.wrap(why, Weight::kRegular, 22 * u, iw)) {
        text_mid(text_, l, ix, y, Weight::kRegular, 22 * u, rgb(kCream, 0.85f * ep));
        y += 32 * u;
      }
    } else {
      text_mid(text_, tr(S::kSlotEmpty), ix, y, Weight::kBold, 28 * u, rgb(kCream, 0.6f * ep));
      // Saving: what this slot would hold, the game as it stands, a little fainter.
      if (states_save_) {
        y += 70 * u;
        stage_score(st.stage, st.score, 0.8f);
      }
    }
    // At the panel's foot: what Enter does here; asked once, the question in gold.
    std::string what;
    bool asking = false;
    if (st.saving) {
      what = std::string(tr(S::kSaving)) + "…";
    } else if (armed_ != Armed::kNone && armed_index_ == sel) {
      asking = true;
      what = fmt(tr(armed_ == Armed::kDelete ? S::kSlotDeleteConfirm : S::kSlotOverwrite),
                 cap(armed_ == Armed::kDelete ? Nav::kAlt : Nav::kConfirm));
    } else if (states_save_) {
      what = tr(S::kSlotSaveHere);
    } else {
      what = tr(sv.used ? S::kStatesCasual : S::kSlotEmptyLoad);
    }
    const std::vector<std::string> lines = text_.wrap(what, Weight::kRegular, 22 * u, iw);
    float fy = py + ph - 40 * u - static_cast<float>(lines.size() - 1) * 33 * u;
    fill_rect(r_, {ix, fy - 52 * u, 44 * u, std::max(1.0f, std::round(2 * u))}, rgb(kCream, 0.25f * ep));
    const float pulse = asking ? 0.75f + 0.25f * std::cos((now_ - armed_t0_) * 6.0f) : 1.0f;
    for (const std::string &l : lines) {
      text_mid(text_, l, ix, fy, asking ? Weight::kBold : Weight::kRegular, 22 * u,
               asking ? rgb(kGold, pulse * ep) : rgb(kCream, 0.78f * ep));
      fy += 33 * u;
    }
    if (st.saving)
      stroke_arc(r_, ix + iw - 16 * u, py + ph - 40 * u, 12 * u, 3 * u, now_ * 6, now_ * 6 + 4.2f, rgb(kGold, ep));
  }
  const SlotView sv = sel < static_cast<int>(st.slots.size()) ? st.slots[static_cast<size_t>(sel)] : SlotView{};
  std::vector<std::pair<std::string, std::string>> keys = {
      {cap(Nav::kConfirm), tr(states_save_ ? S::kSaveKey : S::kLoadKey)}};
  if (sv.used) keys.push_back({cap(Nav::kAlt), tr(S::kDelete)});
  keys.push_back({cap(Nav::kBack), tr(S::kBack)});
  draw_keys(keys);
}

}  // namespace rg
