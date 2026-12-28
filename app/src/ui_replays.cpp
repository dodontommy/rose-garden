// The replays (ui.h): the recorded credits, and the end of a replay.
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
#include "board.h"
#include "ink_log.h"
#include "replay.h"
#include "states.h"
#include "ui_parts.h"
#include "update.h"
#include "utf8.h"

namespace rg {

using namespace palette;
using namespace ui_parts;

namespace {
// What can be done with a replay besides watching it, in the list's order.
enum { kReplayShare, kReplayGhost, kReplayRank, kReplayDelete, kReplayRows };
}  // namespace

void Ui::replays_nav(Nav n) {
  const int count_ = count(Page::kReplays);
  // The list may have grown shorter under the selection (a replay deleted): it stays on the last one there is.
  const int sel = std::clamp(selection(Page::kReplays), 0, std::max(0, count_ - 1));
  sel_[Page::kReplays] = sel;
  auto to = [&](int i) {
    i = std::clamp(i, 0, std::max(0, count_ - 1));
    if (i == sel) return;
    sel_[Page::kReplays] = i;
    armed_ = Armed::kNone;
    play(UiSound::kMove, 1.0f + 0.02f * static_cast<float>(std::min(i, 12)));
  };
  const ReplayView *r = st_ && sel < static_cast<int>(st_->replays.size()) ? &st_->replays[static_cast<size_t>(sel)]
                                                                            : nullptr;
  if (replay_menu_) {
    replay_menu_nav(n);
    return;
  }
  switch (n) {
    case Nav::kUp: to(sel - 1); return;
    case Nav::kDown: to(sel + 1); return;
    // Left and right choose where it starts; Tab / Y lists what else can be done with it.
    case Nav::kPrevTab:
    case Nav::kNextTab:
      set_runs_tab(n == Nav::kNextTab ? 1 : -1);
      play(UiSound::kPage);
      return;
    case Nav::kLeft: start_step(-1); return;
    case Nav::kRight: start_step(1); return;
    case Nav::kConfirm:
      if (!r) {
        play(UiSound::kLocked);
        return;
      }
      if (!r->problem.empty()) {
        play(UiSound::kLocked);
        shake_t0_ = now_;
        toast(fmt(tr(S::kReplayReadFailed), r->problem));
        return;
      }
      action_index = sel;
      // From the mark chosen to start at, if one is (start_step).
      action_frame = 0;
      if (start_for_ == sel && start_shown_for_ == sel && start_choice_ > 0 && st_ && st_->replay_marks_for == sel &&
          st_->replay_marks_known && start_choice_ <= static_cast<int>(st_->replay_marks.size()))
        action_frame = st_->replay_marks[static_cast<size_t>(start_choice_ - 1)].frame;
      actions.push_back(Action::kWatchReplay);
      play(UiSound::kConfirm);
      return;
    case Nav::kAlt:
      if (!r) {
        play(UiSound::kLocked);
        return;
      }
      armed_ = Armed::kNone;
      replay_menu_ = true;
      // One that cannot be read can only be deleted.
      replay_menu_sel_ = r->problem.empty() ? 0 : kReplayDelete;
      replay_menu_t0_ = now_;
      play(UiSound::kConfirm);
      return;
    default: return;
  }
}

void Ui::replay_menu_nav(Nav n) {
  const int sel = selection(Page::kReplays);
  const ReplayView *r = st_ && sel < static_cast<int>(st_->replays.size()) ? &st_->replays[static_cast<size_t>(sel)] : nullptr;
  switch (n) {
    case Nav::kUp:
    case Nav::kDown:
      replay_menu_sel_ = (replay_menu_sel_ + (n == Nav::kDown ? 1 : kReplayRows - 1)) % kReplayRows;
      armed_ = Armed::kNone;
      play(UiSound::kMove, 1.0f + 0.03f * static_cast<float>(replay_menu_sel_));
      return;
    case Nav::kBack:
    case Nav::kAlt:
      play(UiSound::kBack);
      replay_menu_ = false;
      armed_ = Armed::kNone;
      return;
    case Nav::kConfirm:
      if (!r || (!r->problem.empty() && replay_menu_sel_ > kReplayShare && replay_menu_sel_ < kReplayDelete)) {
        play(UiSound::kLocked);
        return;
      }
      replay_menu_do(replay_menu_sel_);
      return;
    default: return;
  }
}

void Ui::replay_menu_do(int row) {
  const int sel = selection(Page::kReplays);
  if (row == kReplayDelete && !(armed_ == Armed::kDelete && armed_index_ == sel)) {  // asked once
    armed_ = Armed::kDelete;
    armed_index_ = sel;
    armed_t0_ = now_;
    play(UiSound::kAdjust, 0.8f);
    return;
  }
  armed_ = Armed::kNone;
  replay_menu_ = false;
  action_index = sel;
  switch (row) {
    case kReplayShare: open_share(sel); return;
    case kReplayGhost:  // the credit's run, as a file to give a friend (the program asks where)
      actions.push_back(Action::kSaveGhost);
      play(UiSound::kConfirm);
      return;
    case kReplayRank:
      actions.push_back(Action::kRankOfReplay);
      play(UiSound::kConfirm);
      return;
    default:
      actions.push_back(Action::kDeleteReplay);
      play(UiSound::kBack);
      return;
  }
}

void Ui::draw_replay_menu() {
  const float u = s_, W = static_cast<float>(W_), H = static_cast<float>(H_);
  const float e = ease((now_ - replay_menu_t0_) / 0.25f);
  hits_.clear();
  fill_rect(r_, {0, 0, W, H}, rgb(kNight, 0.55f * e));
  const bool asking = armed_ == Armed::kDelete;
  const std::string rows[kReplayRows] = {tr(S::kShareKey), tr(S::kSaveAsGhost), tr(S::kActRankStory),
                                         asking ? fmt(tr(S::kSlotDeleteConfirm), cap(Nav::kConfirm)) : std::string(tr(S::kDelete))};
  const float row_h = row_for(Face::kLarge, 2, 68 * u), pad = std::round(28 * u), px = 34 * u;
  const float w = std::round(std::min(W - 2 * edge(), 780 * u)), h = std::round(row_h * kReplayRows + 2 * pad);
  const float x = std::round((W - w) / 2), y = std::round((H - h) / 2 + (1 - e) * 24 * u);
  fill_rect(r_, {x, y, w, h}, rgb(kDeepNavy, 0.97f * e));
  fill_rect(r_, {x, y, std::round(6 * u), h}, rgb(kCrimson, e));
  std::optional<InkLog::Region> in_box;
  in_box.emplace(ink_log(), "the replay's list", SDL_FRect{x, y, w, h});
  const int sel = selection(Page::kReplays);
  const bool bad = st_ && sel < static_cast<int>(st_->replays.size()) && !st_->replays[static_cast<size_t>(sel)].problem.empty();
  for (int i = 0; i < kReplayRows; ++i) {
    const float ry = std::round(y + pad + row_h * static_cast<float>(i));
    const bool on = i == replay_menu_sel_, off = bad && i != kReplayShare && i != kReplayDelete;
    if (on) {
      fill_gradient_v(r_, {x + 6 * u, ry, w - 6 * u, row_h}, rgb(kTealLight, 0.92f * e), rgb(kTealDark, 0.92f * e));
      fill_rect(r_, {x + w - 4 * u, ry, 4 * u, row_h}, rgb(kCrimson, e));
    }
    const int k = fit_scale({rows[i]}, Face::kLarge, 2, w - 110 * u);
    const SDL_FColor ink = off ? rgb(kCream, 0.35f * e) : on ? SDL_FColor{1, 1, 1, e} : rgb(kCream, 0.85f * e);
    type_mid(rows[i], x + 54 * u, ry + row_h / 2, Face::kLarge, k, on ? Weight::kBold : Weight::kRegular, px, ink);
    hits_.push_back({{x, ry, w, row_h}, 18, i});
  }
  in_box.reset();
  draw_keys({{cap(Nav::kConfirm), tr(S::kSelect)}, {cap(Nav::kBack), tr(S::kBack)}});
}

void Ui::start_step(int dir) {
  const int sel = selection(Page::kReplays);
  if (!st_ || st_->replay_marks_for != sel || !st_->replay_marks_known || st_->replay_marks.empty() ||
      start_shown_for_ != sel) {
    play(UiSound::kLocked);  // no marks known for it yet, or none on screen: it starts at its beginning
    return;
  }
  if (start_for_ != sel) {
    start_for_ = sel;
    start_choice_ = 0;
  }
  const int c = std::clamp(start_choice_ + dir, 0, static_cast<int>(st_->replay_marks.size()));
  if (c == start_choice_) {
    play(UiSound::kLocked);
    return;
  }
  start_choice_ = c;
  armed_ = Armed::kNone;
  play(UiSound::kAdjust, 1.0f + 0.03f * static_cast<float>(std::min(c, 10)));
}

void Ui::draw_replays(const UiState &st) {
  start_shown_for_ = -1;  // set again below if this drawing shows the marks to start at
  const float u = s_, W = static_cast<float>(W_), H = static_cast<float>(H_);
  draw_backdrop_headed(0.22f);
  const float left = edge();
  draw_header(tr(S::kReplays), 170 * u);
  const float e = ease((t() - 0.05f) / 0.45f);
  const int n = static_cast<int>(st.replays.size());
  draw_tabs({tr(S::kReplaysYours), tr(S::kSharedTop), tr(S::kSharedNewest), tr(S::kSharedEnterCode)}, 0,
            std::round(250 * u), 1);
  if (n == 0) {
    // Nothing recorded yet: say what will be here, and how it gets here.
    const float pw = std::min(1400 * u, W - 2 * left), py = std::round(tall_ ? tabs_bottom_ + 50 * u : 330 * u), ph = std::round(380 * u);
    fill_rect(r_, {left, py + (1 - e) * 30 * u, pw, ph}, rgb(kDeepNavy, 0.86f * e));
    fill_rect(r_, {left, py + (1 - e) * 30 * u, 6 * u, ph}, rgb(kCrimson, e));
    std::optional<InkLog::Region> in_panel;
    in_panel.emplace(ink_log(), "the empty list's panel", SDL_FRect{left, py + (1 - e) * 30 * u, pw, ph});
    float tw = pw - 120 * u;
    const float k = piece_scale("silhouettes", pw * 0.36f, ph - 80 * u);
    int aw = 0, ah = 0;
    const float art_a = art_.ok() ? ease((now_ - art_.appeared_at) / 0.9f) : 0.0f;
    if (k > 0 && art_.get("silhouettes", &aw, &ah)) {
      const float dw = static_cast<float>(aw) * k, dh = static_cast<float>(ah) * k;
      draw_piece("silhouettes", left + pw - 50 * u - dw / 2, py + (ph - dh) / 2, static_cast<int>(k), art_a * e, true);
      tw = pw - dw - 170 * u;
    }
    type_base(tr(S::kReplaysEmptyTitle), left + 60 * u, py + 110 * u, Face::kLarge, 3, Weight::kDisplay, 50 * u,
              rgb(kCream, e));
    float y = py + 180 * u;
    for (const std::string &l : text_.wrap(tr(S::kReplaysEmptyBody), Weight::kRegular, 26 * u, tw)) {
      text_.draw(l, left + 60 * u, y, Weight::kRegular, 26 * u, rgb(kCream, 0.8f * e));
      y += 40 * u;
    }
    in_panel.reset();
    draw_keys({{cap(Nav::kBack), tr(S::kBack)}});
    return;
  }
  float ly = 0;
  {
    const std::string many = fmt(tr(S::kReplayCount), std::to_string(n));
    float x = 0, cy = 0;
    ly = beside_tabs(type_width(many, Face::kSmall, 2, Weight::kBold, 20 * u), x, cy);
    type_mid(many, x, cy, Face::kSmall, 2, Weight::kBold, 20 * u, rgb(kCream, 0.7f * e));
  }
  const int sel = std::clamp(selection(Page::kReplays), 0, n - 1);

  // The list: each credit by when it was recorded, its length, the stage it reached and its score.
  // Upright: the list across the page, the picture and its details on a panel under it (the picture at a whole-number
  // scale near 640 rows at 1920).
  const float lx = left, row_h = std::round(80 * u);
  const float lw = std::round(tall_ ? W - 2 * left : std::min(780 * u, W * 0.42f));
  const float list_pad = std::round(16 * u);
  const int tall_k = std::max(1, static_cast<int>(std::floor(640 * u / 320.0f)));
  const float tall_panel = tall_ ? static_cast<float>(320 * tall_k) + 2 * std::round(28 * u) + std::round(40 * u) : 0;
  const int visible = std::max(1, static_cast<int>((H - (tall_ ? 132 : 150) * u - tall_panel - ly - 2 * list_pad) / row_h));
  {
    const float want = std::clamp(static_cast<float>(sel) - static_cast<float>(visible) / 2 + 0.5f, 0.0f,
                                  static_cast<float>(std::max(0, n - visible)));
    const float dt = std::clamp(now_ - last_now_, 0.0f, 0.1f);
    replay_scroll_ += (std::round(want) - replay_scroll_) * (1 - std::exp(-dt * 14));
  }
  const float lh = static_cast<float>(std::min(n, visible)) * row_h + 2 * list_pad;
  fill_rect(r_, {lx, ly, lw, lh}, rgb(kDeepNavy, 0.86f * e));
  std::optional<InkLog::Region> in_list;
  in_list.emplace(ink_log(), "the replay list", SDL_FRect{lx, ly, lw, lh});
  float &anim = sel_anim_.try_emplace(Page::kReplays, static_cast<float>(sel)).first->second;
  {
    const float dt = std::clamp(now_ - last_now_, 0.0f, 0.1f);
    anim += (static_cast<float>(sel) - anim) * (1 - std::exp(-dt * 16));
  }
  const SDL_Rect clip{static_cast<int>(lx), static_cast<int>(ly + list_pad), static_cast<int>(lw),
                      static_cast<int>(lh - 2 * list_pad)};
  SDL_SetRenderClipRect(r_, &clip);
  const float shake = now_ - shake_t0_ < 0.3f ? std::sin((now_ - shake_t0_) * 60) * 6 * u * (1 - (now_ - shake_t0_) / 0.3f) : 0;
  {
    const float by = std::round(ly + list_pad + (anim - replay_scroll_) * row_h);
    fill_gradient_v(r_, {lx, by, lw, row_h}, rgb(kTealLight, 0.92f * e), rgb(kTealDark, 0.92f * e));
    fill_rect(r_, {lx, by, 5 * u, row_h}, rgb(kCrimson, e));
  }
  const int first = std::max(0, static_cast<int>(std::floor(replay_scroll_)));
  for (int i = first; i < n && i <= first + visible; ++i) {
    const ReplayView &r = st.replays[static_cast<size_t>(i)];
    const bool on = i == sel;
    const float ry = std::round(ly + list_pad + (static_cast<float>(i) - replay_scroll_) * row_h);
    const float er = ease((t() - 0.03f * static_cast<float>(i - first)) / 0.4f);
    const float x = lx + 40 * u + (on ? shake : 0);
    if (i > first) fill_rect(r_, {lx + 30 * u, ry, lw - 60 * u, 1}, rgb(kCream, 0.07f));
    if (ry + row_h > ly + list_pad && ry < ly + lh - list_pad) hits_.push_back({{lx, std::max(ry, ly), lw, row_h}, 0, i});
    const SDL_FColor ink = on ? SDL_FColor{1, 1, 1, er} : rgb(kCream, 0.9f * er);
    const SDL_FColor dim = on ? SDL_FColor{1, 1, 1, 0.78f * er} : rgb(kCream, 0.6f * er);
    if (!r.problem.empty()) {
      text_mid(text_, r.recorded.empty() ? "—" : r.recorded, x, ry + 28 * u, Weight::kBold, 24 * u, ink);
      text_mid(text_, fmt(tr(S::kReplayReadFailed), r.problem), x, ry + 56 * u, Weight::kRegular, 18 * u, dim);
      continue;
    }
    float xe = text_mid(text_, r.recorded_date, x, ry + 29 * u, Weight::kBold, 25 * u, ink);
    text_mid(text_, r.recorded_clock, xe + 14 * u, ry + 29 * u, Weight::kBold, 25 * u,
             on ? SDL_FColor{1, 1, 1, er} : rgb(kGold, 0.9f * er));
    // The second line: the stage reached and the score.
    std::string sub = r.stage;
    if (r.score >= 0) sub += (sub.empty() ? "" : "   ") + shown_score(r.score);
    xe = text_mid(text_, sub, x, ry + 58 * u, Weight::kRegular, 19 * u, dim);
    // The length at the right, in the game's letters; the badges between, cut short of it.
    const float w = type_width(r.length, Face::kSmall, 3, Weight::kBold, 28 * u);
    const float badge_room = lx + lw - 40 * u - w - 24 * u;
    if (!r.from_board.empty()) {
      // A stranger's run kept from the board: theirs, by the name they gave (plain text).
      fill_rect(r_, {std::round(xe + 17 * u), std::round(ry + 52 * u), std::round(10 * u), std::round(10 * u)},
                rgb(kGold, er));
      text_mid(text_, elide_end(text_, r.from_board, Weight::kRegular, 19 * u, std::max(0.0f, badge_room - xe - 34 * u)),
               xe + 34 * u, ry + 58 * u, Weight::kRegular, 19 * u, dim);
    } else if (r.casual) {
      fill_circle(r_, xe + 22 * u, ry + 57 * u, 5 * u, rgb(kCrimson, er));
      xe = text_mid(text_, tr(S::kBadgeCasual), xe + 34 * u, ry + 58 * u, Weight::kRegular, 19 * u, dim);
    }
    if (!r.shared_code.empty() && r.from_board.empty()) {
      // Shared: its code, small, in gold.
      const std::string c = board_code_shown(r.shared_code);
      const float cw = type_width(c, Face::kSmall, 2, Weight::kBold, 17 * u);
      if (xe + 24 * u + cw <= badge_room)
        type_mid(c, xe + 24 * u, ry + 58 * u, Face::kSmall, 2, Weight::kBold, 17 * u,
                 on ? SDL_FColor{1, 1, 1, er} : rgb(kGold, 0.9f * er));
    }
    type_mid(r.length, lx + lw - 40 * u - w, ry + row_h / 2, Face::kSmall, 3, Weight::kBold, 28 * u, ink);
  }
  SDL_SetRenderClipRect(r_, nullptr);
  in_list.reset();
  // How far the list goes on, above and below.
  if (n > visible) {
    const float track = lh - 2 * list_pad, bar = std::max(30 * u, track * static_cast<float>(visible) / static_cast<float>(n));
    const float at = (track - bar) * replay_scroll_ / static_cast<float>(n - visible);
    fill_rect(r_, {lx + lw + 10 * u, ly + list_pad, 3 * u, track}, rgb(kCream, 0.12f * e));
    fill_rect(r_, {lx + lw + 10 * u, ly + list_pad + at, 3 * u, bar}, rgb(kGold, 0.8f * e));
  }

  // Beside it: the picture the credit ended on, whole-number scaled, and what the list cannot hold.
  const ReplayView &r = st.replays[static_cast<size_t>(sel)];
  const float ex = ease((t() - 0.1f) / 0.5f);
  const float pm = std::round(28 * u);
  const float px = tall_ ? lx + pm : std::round(lx + lw + 80 * u),
              top = tall_ ? std::round(ly + lh + 40 * u + pm) : std::round(306 * u);
  const float avail_h = H - 132 * u - top;
  const int k = tall_ ? tall_k : std::max(1, static_cast<int>(std::floor(avail_h / 320.0f)));
  float pic_w = static_cast<float>(240 * k);
  if (!tall_ && W - px - pic_w - 120 * u < 300 * u) pic_w = std::round(std::max(120 * u, (W - px - 420 * u)));
  // The picture and its details on a panel of their own, clear of the backdrop's art. On a small screen, where the
  // least size sets the details larger, their column (and the panel) goes on down the room under the picture.
  const float pic_h = std::round(pic_w * 320.0f / 240.0f);
  const float col_h = !tall_ && least_cap_ > 0 ? std::max(pic_h, std::round(avail_h - 2 * pm)) : pic_h;
  const float pph = col_h + 2 * pm;
  const SDL_FRect panel{px - pm, top - pm + (1 - ex) * 30 * u, tall_ ? lw : W - (px - pm) - std::round(100 * u), pph};
  fill_rect(r_, panel, rgb(kDeepNavy, 0.88f * ex));
  fill_rect(r_, {panel.x, panel.y, panel.w, std::max(1.0f, std::round(2 * u))}, rgb(kGold, 0.6f * ex));
  std::optional<InkLog::Region> in_detail;
  in_detail.emplace(ink_log(), "the replay's panel", panel);
  draw_picture(st.replay_picture, px, top + (1 - ex) * 30 * u, pic_w, ex, pic_w != static_cast<float>(240 * k));
  if (!st.replay_picture) {
    int ew = 0, eh = 0;
    if (art_.get("emblem", &ew, &eh))
      draw_piece("emblem", px + pic_w / 2, top + pic_w * 320.0f / 240.0f / 2 - static_cast<float>(eh * 2) / 2, 2,
                 0.5f * ex, false);
  }
  const float ix = std::round(px + pic_w + 56 * u), iw = tall_ ? panel.x + panel.w - pm - ix : W - ix - 110 * u;
  float y = top + 18 * u;
  auto label = [&](const std::string &s) {
    type_mid(s, ix, y, Face::kSmall, 2, Weight::kBold, 18 * u, rgb(kGold, 0.95f * ex));
  };
  int shown_for = -1;  // the replay whose marks to start at are drawn this time
  if (iw > 160 * u) {
    // At the foot of the column: plain or casual, or where it came from and stands.
    const std::string what = st.ghost_making          ? std::string(tr(S::kGhostMaking))
                             : !r.from_board.empty()    ? format(tr(S::kShareFromBoard), {r.from_board})
                             : !r.shared_code.empty()   ? format(tr(S::kShareSharedLater), {board_code_shown(r.shared_code)})
                                                        : tr(r.casual ? S::kReplayCasualNote : S::kReplayPlainNote);
    const bool casual_badge = r.casual && r.from_board.empty();
    const std::vector<std::string> lines = text_.wrap(what, Weight::kRegular, 21 * u, iw);
    float fy = top + col_h - static_cast<float>(lines.size() - 1) * 31 * u - 6 * u;
    // Above it, under the details: where it starts, its beginning or one of its marks with the marks along a line
    // beneath (104 high). Where the details would leave it too little room (a casual replay with a stage and a score,
    // its badge above the note), their gaps close up a little, never below 78% of their own.
    const float foot = fy - (casual_badge ? 70 : 34) * u;
    // On a small screen, where the least size sets these words larger, the day and the hour share a line, and so do
    // the length and its frames, when they fit: the room their second lines took goes to the gaps.
    const std::string frames = fmt(tr(S::kReplayFrames), std::to_string(r.frames));
    const float clock_gap = 14 * u;
    const bool one_line_date =
        least_cap_ > 0 &&
        text_.width(r.recorded_date, Weight::kBold, 26 * u) + clock_gap + text_.width(r.recorded_clock, Weight::kBold, 26 * u) <= iw;
    const bool one_line_length =
        least_cap_ > 0 &&
        type_width(r.length, Face::kSmall, 3, Weight::kBold, 28 * u) + 18 * u + text_.width(frames, Weight::kRegular, 18 * u) <= iw;
    const float date_gap = one_line_date ? 96 : 130, length_gap = one_line_length ? 96 : 130;
    const float gaps = (date_gap + length_gap + (r.stage.empty() ? 0 : 104) + (r.score >= 0 ? 104 : 0)) * u;
    const float k = std::clamp((foot - y - 104 * u) / gaps, 0.78f, 1.0f);
    label(tr(S::kReplayRecorded));
    const float de = text_mid(text_, r.recorded_date, ix, y + 38 * u, Weight::kBold, 26 * u, rgb(kCream, ex));
    if (one_line_date)
      text_mid(text_, r.recorded_clock, de + clock_gap, y + 38 * u, Weight::kBold, 26 * u, rgb(kCream, 0.8f * ex));
    else
      text_mid(text_, r.recorded_clock, ix, y + 72 * u, Weight::kBold, 26 * u, rgb(kCream, 0.8f * ex));
    y += std::round(date_gap * u * k);
    label(tr(S::kReplayLength));
    const float le = type_mid(r.length, ix, y + 40 * u, Face::kSmall, 3, Weight::kBold, 28 * u, rgb(kCream, ex));
    if (one_line_length)
      text_mid(text_, frames, le + 18 * u, y + 40 * u, Weight::kRegular, 18 * u, rgb(kCream, 0.55f * ex));
    else
      text_mid(text_, frames, ix, y + 76 * u, Weight::kRegular, 18 * u, rgb(kCream, 0.55f * ex));
    y += std::round(length_gap * u * k);
    if (!r.stage.empty()) {
      label(tr(S::kReplayStage));
      int ks = 3;
      while (ks > 1 && type_width(r.stage, Face::kSmall, ks, Weight::kBold, 28 * u) > iw) --ks;
      type_mid(r.stage, ix, y + 40 * u, Face::kSmall, ks, Weight::kBold, 28 * u, rgb(kCream, ex));
      y += std::round(104 * u * k);
    }
    if (r.score >= 0) {
      label(tr(S::kReplayScore));
      int ks = 2;
      const std::string s = std::to_string(r.score);
      while (ks > 1 && type_width(s, Face::kNumerals, ks, Weight::kBold, 30 * u) > iw) --ks;
      type_mid(s, ix, y + 40 * u, Face::kNumerals, ks, Weight::kBold, 30 * u, SDL_FColor{1, 1, 1, ex});
      y += std::round(104 * u * k);
    }
    if (y + 80 * u <= foot) {
      label(tr(S::kReplayStartAt));
      const bool mine = st.replay_marks_for == sel && st.replay_marks_known;
      const std::vector<ReplayMark> &marks = st.replay_marks;
      if (mine && !marks.empty()) {
        shown_for = sel;
        const int choice = start_for_ == sel ? std::clamp(start_choice_, 0, static_cast<int>(marks.size())) : 0;
        const std::string name = choice == 0 ? tr(S::kReplayFromStart) : replay_mark_name(marks[static_cast<size_t>(choice - 1)]);
        const std::string when = choice == 0 ? shown_length(0)
                                             : shown_length(static_cast<double>(marks[static_cast<size_t>(choice - 1)].frame) / kReplayRate);
        const float vy = y + 42 * u;
        // Its time on the label's line, at the column's right, so the name has the whole row between the chevrons.
        const float ww = text_.width(when, Weight::kRegular, 20 * u);
        text_mid(text_, when, ix + iw - ww, y, Weight::kRegular, 20 * u, rgb(kCream, 0.6f * ex));
        const SDL_FColor on = rgb(kGold, (choice > 0 ? 0.95f : 0.4f) * ex), off = rgb(kGold, 0.4f * ex);
        chevron(r_, ix + 2 * u, vy, 9 * u, 2.6f * u, -1, choice > 0 ? on : off);
        hits_.push_back({{ix - 10 * u, vy - 22 * u, 34 * u, 44 * u}, 11, -1});
        // A long name ("Stage 3 mid-boss") is set a little smaller before anything of it is cut.
        const float room = std::max(40 * u, iw - 26 * u - 46 * u);
        float ns = 24 * u;
        while (ns > 19 * u && text_.width(name, Weight::kBold, ns) > room) ns -= 1 * u;
        const std::string shown = elide_end(text_, name, Weight::kBold, ns, room);
        const float xe = text_mid(text_, shown, ix + 26 * u, vy, Weight::kBold, ns, rgb(kCream, ex));
        const bool more = choice < static_cast<int>(marks.size());
        chevron(r_, xe + 22 * u, vy, 9 * u, 2.6f * u, 1, more ? rgb(kGold, 0.95f * ex) : off);
        hits_.push_back({{xe + 4 * u, vy - 22 * u, 34 * u, 44 * u}, 11, 1});
        // The line of its marks, the one chosen ringed.
        const float ly2 = std::round(y + 84 * u);
        if (ly2 + 16 * u <= foot && r.frames > 0) {
          const float lx0 = ix + 8 * u, lw2 = iw - 16 * u;
          auto at = [&](uint64_t f) { return lx0 + lw2 * static_cast<float>(std::min(f, r.frames)) / static_cast<float>(r.frames); };
          fill_rect(r_, {lx0, ly2 - 1 * u, lw2, std::max(1.0f, std::round(2 * u))}, rgb(kCream, 0.22f * ex));
          for (size_t i = 0; i < marks.size(); ++i) {
            draw_mark_shape(r_, marks[i].kind, std::round(at(marks[i].frame)), ly2, u, 0.6f, 0.9f * ex);
            hits_.push_back({{at(marks[i].frame) - 8 * u, ly2 - 14 * u, 16 * u, 28 * u}, 12, static_cast<int>(i) + 1});
          }
          const float cx = std::round(choice == 0 ? lx0 : at(marks[static_cast<size_t>(choice - 1)].frame));
          stroke_arc(r_, cx, ly2, 12 * u, 2.5f * u, 0, 6.2831853f, rgb(kGold, ex));
        }
      } else {
        // None known yet: it starts at its beginning, and says when it can start elsewhere.
        text_mid(text_, tr(S::kReplayFromStart), ix, y + 42 * u, Weight::kBold, 24 * u, rgb(kCream, ex));
        float ny = y + 76 * u;
        const std::vector<std::string> said = text_.wrap(tr(S::kReplayMarksLater), Weight::kRegular, 18 * u, iw);
        for (size_t i = 0; i < said.size() && ny + 10 * u <= foot; ++i) {
          const bool last = i + 1 < said.size() && ny + 36 * u > foot;
          text_mid(text_, last ? elide_end(text_, said[i] + " " + said[i + 1], Weight::kRegular, 18 * u, iw) : said[i], ix,
                   ny, Weight::kRegular, 18 * u, rgb(kCream, 0.55f * ex));
          ny += 26 * u;
          if (last) break;
        }
      }
    }
    if (casual_badge) {
      fill_circle(r_, ix + 6 * u, fy - 44 * u, 6 * u, rgb(kCrimson, ex));
      type_mid(tr(S::kBadgeCasual), ix + 22 * u, fy - 44 * u, Face::kSmall, 2, Weight::kBold, 18 * u, rgb(kCream, ex));
    }
    for (const std::string &l : lines) {
      text_mid(text_, l, ix, fy, Weight::kRegular, 21 * u, rgb(kCream, 0.72f * ex));
      fy += 31 * u;
    }
  }
  in_detail.reset();
  // A start chosen counts (and the keys offer one) only while the marks to choose from are on screen. The keys are
  // kept short enough (the smaller letters, closer together) to leave the line's right for the page's notes
  // ("Replay deleted", "Ghost saved: ..."), which would otherwise go up onto the panel.
  start_shown_for_ = shown_for;
  std::vector<std::pair<std::string, std::string>> keys = {{cap(Nav::kConfirm), tr(S::kWatch)}};
  if (shown_for == sel && !st.replay_marks.empty()) keys.push_back({cap(Nav::kLeft), tr(S::kReplayStartAt)});
  keys.push_back({cap(Nav::kAlt), tr(S::kMore)});
  keys.push_back({cap(Nav::kBack), tr(S::kBack)});
  if (!replay_menu_)  // else the list over the page says its own
    draw_keys(keys, 140, tall_ ? 46 : 34, tall_ ? 0.0f : std::max(400 * u, W - 140 * u - 120 * u - 700 * u));
  if (replay_menu_) draw_replay_menu();
}

void Ui::draw_replay_end(const UiState &st) {
  const float u = s_, W = static_cast<float>(W_), H = static_cast<float>(H_);
  draw_frozen_game(st, 0.72f);  // the picture the replay ended on, well back behind the card and the keys
  const float e = ease(t() / 0.45f);
  // As tall as its entries: the title and the check, then a row each, and a margin under them.
  const std::vector<Item> list = items(Page::kReplayEnd);
  const float row_h = row_for(Face::kLarge, 2, 68 * u);
  const float cw = std::round(900 * u),
              ch = std::round(std::max(430 * u, 250 * u + row_h * static_cast<float>(list.size()) + 44 * u));
  const float x = std::round((W - cw) / 2), y = std::round((H - ch) / 2 + (1 - e) * 30 * u);
  fill_rect(r_, {x, y, cw, ch}, rgb(kDeepNavy, 0.95f * e));
  fill_rect(r_, {x, y, 6 * u, ch}, rgb(kCrimson, e));
  std::optional<InkLog::Region> in_box;
  in_box.emplace(ink_log(), "the replay's end box", SDL_FRect{x, y, cw, ch});
  type_base(tr(S::kReplayEndTitle), x + 60 * u, y + 96 * u, Face::kLarge, 3, Weight::kDisplay, 50 * u, rgb(kCream, e));
  // Whether the board ended where the recording did: the replay checks itself.
  const float vy = y + 150 * u;
  if (st.replay_exact) {
    check_mark(r_, x + 62 * u, vy, u, rgb(kGold, e));
  } else {
    thick_line(r_, x + 62 * u, vy - 8 * u, x + 78 * u, vy + 8 * u, 3.2f * u, rgb(0xe0566e, e));
    thick_line(r_, x + 78 * u, vy - 8 * u, x + 62 * u, vy + 8 * u, 3.2f * u, rgb(0xe0566e, e));
  }
  text_mid(text_, tr(st.replay_exact ? S::kReplayExact : S::kReplayDiffers), x + 100 * u, vy, Weight::kRegular, 25 * u,
           rgb(kCream, 0.9f * e));
  if (!st.replay_when.empty())
    text_mid(text_, std::string(tr(S::kReplayRecorded)) + "  " + st.replay_when, x + 100 * u, vy + 40 * u,
             Weight::kRegular, 20 * u, rgb(kCream, 0.55f * e));
  // The choices, the selected one on the band.
  const int sel = selection(Page::kReplayEnd);
  float &anim = sel_anim_.try_emplace(Page::kReplayEnd, static_cast<float>(sel)).first->second;
  const float dt = std::clamp(now_ - last_now_, 0.0f, 0.1f);
  anim += (static_cast<float>(sel) - anim) * (1 - std::exp(-dt * 16));
  const float ly = y + 250 * u;
  fill_gradient_v(r_, {x + 6 * u, std::round(ly + anim * row_h), cw - 6 * u, row_h}, rgb(kTealLight, 0.95f * e),
                  rgb(kTealDark, 0.95f * e));
  for (size_t i = 0; i < list.size(); ++i) {
    const bool on = static_cast<int>(i) == sel;
    const float cy = std::round(ly + static_cast<float>(i) * row_h + row_h / 2);
    type_mid(tr(list[i].label), x + 60 * u + (on ? 10 * u : 0), cy, Face::kLarge, 2, on ? Weight::kBold : Weight::kRegular,
             32 * u, on ? SDL_FColor{1, 1, 1, e} : rgb(kCream, 0.75f * e));
    hits_.push_back({{x, ly + static_cast<float>(i) * row_h, cw, row_h}, 0, static_cast<int>(i)});
  }
  in_box.reset();
  draw_keys({{cap(Nav::kConfirm), tr(S::kSelect)},
             {cap(Nav::kBack), tr(st.replay_from_board ? S::kSharedBackToRuns : S::kBackToReplays)}});
}

}  // namespace rg
