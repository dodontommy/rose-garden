// The game data panel over the game select and the dialogs (ui.h): a question the panel asks, a newer release.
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
// The game data panel (over the game select) and the dialogs: a question the panel asks, a newer release.

std::vector<Ui::Item> Ui::gd_rows() const {
  const bool has_set = st_ && st_->data.has_set;
  std::vector<Item> out;
  if (has_set) {
    out.push_back({kIdGdCheck, S::kGdCheck, S::kGdCheckNote, K::kAction});
    out.push_back({kIdGdChange, S::kGdChange, S::kGdChangeNote, K::kAction});
  } else {
    out.push_back({kIdGdChoose, S::kGdChoose, S::kGdChangeNote, K::kAction});
  }
  out.push_back({kIdGdFolder, S::kGdOpenFolder, S::kGdOpenFolderNote, K::kAction});
  out.push_back({kIdGdImport, S::kGdImport, S::kGdImportNote, K::kAction});
  out.push_back({kIdGdExport, S::kGdExport, S::kGdExportNote, K::kAction});
  if (has_set) out.push_back({kIdGdForget, S::kGdForget, S::kGdForgetNote, K::kAction});
  return out;
}

void Ui::draw_box_rows(const std::vector<Item> &list, Page p, float x, float y, float w, float row_h, float a,
                       bool targets) {
  const float u = s_;
  const int sel = selection(p);
  float &anim = sel_anim_.try_emplace(p, static_cast<float>(sel)).first->second;
  const float dt = std::clamp(now_ - last_now_, 0.0f, 0.1f);
  anim += (static_cast<float>(sel) - anim) * (1 - std::exp(-dt * 16));
  if (std::abs(anim - static_cast<float>(sel)) > 1.5f) anim = static_cast<float>(sel);
  const float shake = now_ - shake_t0_ < 0.3f ? std::sin((now_ - shake_t0_) * 60) * 6 * u * (1 - (now_ - shake_t0_) / 0.3f) : 0;
  // The band under the selected entry, a crimson edge at its end, as the menus' lists have it.
  const float by = std::round(y + anim * row_h);
  fill_gradient_v(r_, {x, by + 5 * u, w, row_h - 10 * u}, rgb(kTealLight, 0.95f * a), rgb(kTealDark, 0.95f * a));
  fill_rect(r_, {x, by + 5 * u, w, std::max(1.0f, 1.5f * u)}, rgb(kTealRule, 0.6f * a));
  fill_rect(r_, {x + w - 4 * u, by + 5 * u, 4 * u, row_h - 10 * u}, rgb(kCrimson, a));
  std::vector<std::string> labels;
  for (const Item &it : list) labels.push_back(tr(it.label));
  int k = fit_scale(labels, Face::kLarge, 2, w - 60 * u);
  while (k > 1 && type_depth(Face::kLarge, k) > row_h - 18 * u) --k;
  for (size_t i = 0; i < list.size(); ++i) {
    const bool on = static_cast<int>(i) == sel;
    const float cy = std::round(y + row_h * (static_cast<float>(i) + 0.5f));
    type_mid(tr(list[i].label), x + 28 * u + (on ? 8 * u + shake : 0), cy, Face::kLarge, k,
             on ? Weight::kBold : Weight::kRegular, 30 * u, on ? SDL_FColor{1, 1, 1, a} : rgb(kCream, 0.74f * a));
    if (targets) hits_.push_back({{x, y + row_h * static_cast<float>(i), w, row_h}, 0, static_cast<int>(i)});
  }
}

void Ui::draw_card_button(const SDL_FRect &card, int index, float alpha) {
  const float u = s_;
  const std::string key = cap(Nav::kAlt), word = upper(tr(S::kGameDataKey));
  const float kw = type_width(key, Face::kSmall, 2, Weight::kBold, 18 * u);
  const float ww = type_width(word, Face::kSmall, 2, Weight::kBold, 18 * u);
  const float bw = std::round(kw + ww + 46 * u), bh = std::round(40 * u);
  const SDL_FRect b{std::round(card.x + card.w - 26 * u - bw), std::round(card.y + card.h - 38 * u - bh / 2), bw, bh};
  fill_rect(r_, b, rgb(kNavy, 0.95f * alpha));
  stroke_rect(r_, b, std::max(1.0f, std::round(1.5f * u)), rgb(kGold, 0.55f * alpha));
  type_mid(key, b.x + 16 * u, b.y + bh / 2, Face::kSmall, 2, Weight::kBold, 18 * u, rgb(kGold, alpha));
  type_mid(word, b.x + 30 * u + kw, b.y + bh / 2, Face::kSmall, 2, Weight::kBold, 18 * u, rgb(kCream, 0.9f * alpha));
  hits_.push_back({b, 8, index});
}

SDL_FRect Ui::draw_dialog(const std::string &title, const std::vector<std::string> &body, Page p, float width) {
  const float u = s_, W = static_cast<float>(W_), H = static_cast<float>(H_);
  const float e = ease((now_ - (p == Page::kGameData ? ask_t0_ : page_t0_)) / 0.35f);
  const std::vector<Item> list = items(p);
  const float bw = std::round(tall_ ? std::min(width, W - 80 * u) : width), pad = std::round(56 * u);
  std::vector<std::string> lines;
  for (const std::string &para : body)
    for (const std::string &l : text_.wrap(para, Weight::kRegular, 25 * u, bw - 2 * pad)) lines.push_back(l);
  const float row_h = row_for(Face::kLarge, 2, 62 * u), band_h = std::round(92 * u), line_h = std::round(38 * u);
  const float bh = std::round(band_h + 36 * u + line_h * static_cast<float>(lines.size()) + 30 * u +
                              row_h * static_cast<float>(list.size()) + 36 * u);
  const SDL_FRect box{std::round((W - bw) / 2), std::round((H - bh) / 2 + (1 - e) * 24 * u), bw, bh};
  // A shadow, the deep body, the title on the grey-teal band with the crimson rule at its left.
  const InkLog::Region in_box(ink_log(), "the dialog", box);  // the self-test's measure: its words stay inside
  fill_rect(r_, {box.x + 10 * u, box.y + 24 * u, bw, bh}, rgb(0x000000, 0.4f * e));
  fill_rect(r_, box, rgb(kDeepNavy, 0.97f * e));
  stroke_rect(r_, box, std::max(1.0f, std::round(1.5f * u)), rgb(kCream, 0.16f * e));
  fill_gradient_v(r_, {box.x, box.y, bw * e, band_h}, rgb(kTealLight, 0.95f * e), rgb(kTealDark, 0.95f * e));
  fill_rect(r_, {box.x, box.y, std::round(6 * u), band_h}, rgb(kCrimson, e));
  const int k = fit_scale({title}, Face::kLarge, 3, bw - 2 * pad);
  type_mid(title, box.x + pad - (1 - e) * 20 * u, box.y + band_h / 2, Face::kLarge, k, Weight::kDisplay, 44 * u,
           rgb(kCream, e));
  float y = box.y + band_h + 36 * u;
  for (const std::string &l : lines) {
    text_.draw(l, box.x + pad, y + 26 * u, Weight::kRegular, 25 * u, rgb(kCream, 0.86f * e));
    y += line_h;
  }
  y += 30 * u;
  draw_box_rows(list, p, box.x + pad - 28 * u, y, bw - 2 * pad + 28 * u, row_h, e, true);
  return box;
}

void Ui::draw_game_data(const UiState &st) {
  const float u = s_, W = static_cast<float>(W_), H = static_cast<float>(H_);
  draw_under(st, 0.62f);
  const GameDataView &d = st.data;
  const auto all = games();
  if (d.game < 0 || d.game >= static_cast<int>(all.size())) return;
  const GameDesc &g = all[static_cast<size_t>(d.game)];
  const float e = ease(t() / 0.4f);
  const bool ja = japanese();
  // The panel: under the game select's heading (left in view), the game's accent along its left edge, its title on
  // the grey-teal band. It covers the row of cards whole (draw_game_select: 1640 wide, and the selected one's border),
  // and is solid, so nothing of one shows beside it or through it.
  // Upright: across the page and down past the column of cards (draw_game_select), the rows over the facts.
  const float pw = std::round(tall_ ? W - 80 * u : std::min(1660 * u, W - 160 * u)),
              ph = std::round((tall_ ? 1602 : 772) * u);
  const SDL_FRect box{std::round((W - pw) / 2), std::round(198 * u + (1 - e) * 30 * u), pw, ph};
  fill_rect(r_, {box.x + 12 * u, box.y + 28 * u, pw, ph}, rgb(0x000000, 0.4f * e));
  fill_rect(r_, box, rgb(kDeepNavy, e));
  stroke_rect(r_, box, std::max(1.0f, std::round(1.5f * u)), rgb(kCream, 0.14f * e));
  fill_rect(r_, {box.x, box.y, std::round(6 * u), ph}, rgb(g.accent, e));
  const float band_h = std::round(104 * u), pad = std::round(60 * u);
  // For the self-test's measure: the panel's words stay inside it; under a question they are not the page's.
  std::optional<InkLog::Region> in_panel;
  std::optional<InkLog::Mute> asked;
  in_panel.emplace(ink_log(), "the game data panel", box);
  if (ask_) asked.emplace(ink_log());
  fill_gradient_v(r_, {box.x + 6 * u, box.y, (pw - 6 * u) * e, band_h}, rgb(kTealLight, 0.95f * e),
                  rgb(kTealDark, 0.95f * e));
  fill_rect(r_, {box.x + 6 * u, box.y, (pw - 6 * u) * e, std::max(1.0f, 1.5f * u)}, rgb(kTealRule, 0.55f * e));
  const float title_end = type_mid(tr(S::kGdTitle), box.x + pad - (1 - e) * 30 * u, box.y + band_h / 2,
                                   Face::kLarge, 3, Weight::kDisplay, 50 * u, rgb(kCream, e));
  {
    // The game's name at the band's right, in its own language's title.
    const std::string name = ja ? g.title_ja : g.title_en;
    const float room = box.x + pw - pad - title_end - 60 * u;
    const int k = fit_scale({name}, Face::kLarge, 2, room);
    const float nw = type_width(name, Face::kLarge, k, Weight::kBold, 30 * u);
    if (nw <= room)
      type_mid(name, box.x + pw - pad - nw, box.y + band_h / 2, Face::kLarge, k, Weight::kBold, 30 * u,
               rgb(kCream, 0.85f * e));
  }

  // Left: what can be done, and the selected entry's note under them.
  const float top = box.y + band_h + 40 * u;
  const float lw = std::round(tall_ ? pw - 2 * pad : 560 * u), lx = box.x + pad - 28 * u;
  float note_end = top;
  const std::vector<Item> rows = gd_rows();
  const float row_h = row_for(Face::kLarge, 2, 64 * u);
  {
    const int keep = selection(Page::kGameData);
    if (ask_) sel_[Page::kGameData] = std::clamp(ask_sel_, 0, static_cast<int>(rows.size()) - 1);
    draw_box_rows(rows, Page::kGameData, lx, top, lw, row_h, e * (ask_ ? 0.5f : 1.0f), !ask_);
    if (ask_) sel_[Page::kGameData] = keep;
  }
  const int sel = std::clamp(ask_ ? ask_sel_ : selection(Page::kGameData), 0, static_cast<int>(rows.size()) - 1);
  const Item &it = rows[static_cast<size_t>(sel)];
  {
    std::string note = tr(it.note);
    if (it.id == kIdGdChange || it.id == kIdGdChoose) note = format(note.c_str(), {cap(Nav::kConfirm), cap(Nav::kAlt)});
    if (it.id == kIdGdImport) note = format(note.c_str(), {g.mame_set, cap(Nav::kConfirm), cap(Nav::kAlt)});
    if (it.id == kIdGdExport) note = format(note.c_str(), {g.mame_set});
    float ny = top + row_h * static_cast<float>(rows.size()) + 34 * u;
    fill_rect(r_, {box.x + pad, ny, 44 * u, std::max(1.0f, std::round(2 * u))}, rgb(kCream, 0.22f * e));
    ny += 40 * u;
    for (const std::string &l : text_.wrap(note, Weight::kRegular, 22 * u, lw - 40 * u)) {
      text_.draw(l, box.x + pad, ny, Weight::kRegular, 22 * u, rgb(kCream, 0.72f * e));
      ny += 34 * u;
    }
    note_end = ny;
  }

  // Right: where the set is, how big, the scores kept; then what the last check found, and the last outcome.
  // Upright: under the rows and their note, after a rule across.
  const float rx = std::round(tall_ ? box.x + pad : box.x + pad + lw + 60 * u), rw = std::round(box.x + pw - pad - rx);
  const float info_top = tall_ ? std::round(note_end + 20 * u) : top;
  if (tall_)
    fill_rect(r_, {rx, info_top, rw, std::max(1.0f, std::round(1.5f * u))}, rgb(kCream, 0.10f * e));
  else
    fill_rect(r_, {rx - 30 * u, top, std::max(1.0f, std::round(1.5f * u)), ph - (top - box.y) - 40 * u},
              rgb(kCream, 0.10f * e));
  float y = info_top + (tall_ ? 48 : 18) * u;
  auto label = [&](S s) {
    type_mid(upper(tr(s)), rx, y, Face::kSmall, 2, Weight::kBold, 18 * u, rgb(kGold, e));
    y += std::round(40 * u * 0.5f * (1 + grown(18 * u, Weight::kBold)));  // more where the least size sets it larger
  };
  label(S::kGdLocation);
  if (d.has_set) {
    text_.draw(elide_mid(text_, d.set_path, Weight::kRegular, 24 * u, rw), rx, y, Weight::kRegular, 24 * u,
               rgb(kCream, 0.92f * e));
    y += 40 * u;
    if (!d.set_inner.empty()) {
      // The zip inside it that is read as the set.
      text_.draw(elide_mid(text_, format(tr(S::kCheckInner), {d.set_inner}), Weight::kRegular, 22 * u, rw), rx, y,
                 Weight::kRegular, 22 * u, rgb(kCream, 0.62f * e));
      y += 38 * u;
    }
    float x = text_.draw(d.size, rx, y, Weight::kRegular, 22 * u, rgb(kCream, 0.62f * e));
    if (d.in_use) {
      check_mark(r_, x + 24 * u, y - 8 * u, 0.7f * u, rgb(kGold, e));
      text_.draw(tr(S::kGdInUse), x + 50 * u, y, Weight::kRegular, 22 * u, rgb(kGold, 0.9f * e));
    }
  } else {
    text_.draw(tr(S::kGdNoSet), rx, y, Weight::kBold, 24 * u, rgb(kCream, 0.92f * e));
    y += 38 * u;
    for (const std::string &l :
         text_.wrap(format(tr(S::kGdNoSetLead), {g.mame_set}), Weight::kRegular, 22 * u, rw)) {
      text_.draw(l, rx, y, Weight::kRegular, 22 * u, rgb(kCream, 0.62f * e));
      y += 32 * u;
    }
    y -= 32 * u;
  }
  y += 56 * u;
  label(S::kGdScores);
  text_.draw(d.scores.empty() ? tr(S::kGdScoresNone) : d.scores, rx, y, Weight::kRegular, 24 * u,
             rgb(kCream, (d.scores.empty() ? 0.55f : 0.92f) * e));
  y += 58 * u;

  if (!d.busy.empty()) {
    // Under way: the words and a turning arc.
    const float a0 = now_ * 5.5f;
    stroke_arc(r_, rx + 14 * u, y, 12 * u, 3 * u, a0, a0 + 4.2f, rgb(kGold, e));
    text_mid(text_, d.busy, rx + 44 * u, y, Weight::kRegular, 24 * u, rgb(kCream, 0.9f * e));
    y += 56 * u;
  } else if (d.checked) {
    // The check: a line for the whole, then each file, a check or a cross, and what is wrong with it.
    if (d.check_ok)
      check_mark(r_, rx, y, 0.8f * u, rgb(kGold, e));
    else
      cross_mark(r_, rx, y, u, rgb(kPaleRose, e));
    float hy = y + 9 * u;
    const std::string verdict = !d.verdict.empty() ? d.verdict : tr(d.check_ok ? S::kGdCheckOk : S::kGdCheckBad);
    for (const std::string &l : text_.wrap(verdict, Weight::kBold, 23 * u, rw - 40 * u)) {
      text_.draw(l, rx + 36 * u, hy, Weight::kBold, 23 * u, rgb(d.check_ok ? kGold : kPaleRose, e));
      hy += 34 * u;
    }
    if (!d.check_inner.empty()) {
      // What was read: the zip inside the one checked.
      text_.draw(elide_mid(text_, format(tr(S::kCheckInner), {d.check_inner}), Weight::kRegular, 21 * u, rw - 36 * u),
                 rx + 36 * u, hy, Weight::kRegular, 21 * u, rgb(kCream, 0.62f * e));
      hy += 34 * u;
    }
    y = hy + 18 * u;
    // The names in a column, "matches" in the next, both lined up.
    float name_w = 0;
    for (const auto &f : d.files) name_w = std::max(name_w, type_width(f.first, Face::kLarge, 2, Weight::kBold, 24 * u));
    const float col = std::max(name_w + 28 * u, 180 * u);
    // Where the faults set under their names would run past the panel's foot, a short one goes beside its name.
    float stacked = y;
    for (const auto &f : d.files) {
      const float wrapped = static_cast<float>(text_.wrap(f.second, Weight::kRegular, 21 * u, rw - 36 * u).size());
      stacked += f.second.empty() ? 44 * u : 38 * u + 30 * u * wrapped + 16 * u;
    }
    const bool beside = stacked - 30 * u > box.y + ph - 24 * u;
    for (const auto &[file, what] : d.files) {
      const bool ok = what.empty();
      if (ok)
        check_mark(r_, rx + 4 * u, y, 0.6f * u, rgb(kGold, 0.85f * e));
      else
        cross_mark(r_, rx + 2 * u, y, 0.8f * u, rgb(kPaleRose, e));
      const float fx = rx + 36 * u;
      type_mid(file, fx, y, Face::kLarge, 2, Weight::kBold, 24 * u, rgb(kCream, e));
      if (ok) {
        text_mid(text_, tr(S::kGdFileOk), fx + col, y, Weight::kRegular, 21 * u, rgb(kCream, 0.55f * e));
        y += 44 * u;
        continue;
      }
      if (beside && text_.width(what, Weight::kRegular, 21 * u) <= rw - 36 * u - col) {
        text_mid(text_, what, fx + col, y, Weight::kRegular, 21 * u, rgb(kPaleRose, 0.9f * e));
        y += 44 * u;
        continue;
      }
      // What is wrong, under the name where it is long.
      const auto wrapped = text_.wrap(what, Weight::kRegular, 21 * u, rw - 36 * u);
      float wy = y + 38 * u;
      for (const std::string &l : wrapped) {
        text_.draw(l, fx, wy, Weight::kRegular, 21 * u, rgb(kPaleRose, 0.9f * e));
        wy += 30 * u;
      }
      y = wy + 16 * u;
    }
  }
  if (tall_) {
    // Upright, the room left between the facts and the last outcome holds the game's own picture, as its card on the
    // game select has it, at a whole-number scale where it fits.
    const float msg_h = d.message.empty() ? 0.0f
                                          : 32 * u * static_cast<float>(text_.wrap(d.message, Weight::kRegular, 22 * u,
                                                                                   rw - 30 * u).size()) + 40 * u;
    const float room_top = y + 10 * u, room_bot = box.y + ph - 50 * u - msg_h;
    const size_t gi = static_cast<size_t>(d.game);
    const bool running = g.playable && st.game == &g && st.machine_running;
    SDL_Texture *picture = running ? art_.card() : gi < st.card_art.size() ? st.card_art[gi] : nullptr;
    const float kw = static_cast<float>(kCardPictureW), kh = static_cast<float>(kCardPictureH);
    float k = std::min(rw / kw, (room_bot - room_top) / kh);
    if (k >= 1) k = std::floor(k);
    if (k >= 1) {
      const SDL_FRect art{std::round(rx + (rw - kw * k) / 2), std::round(room_top + (room_bot - room_top - kh * k) / 2),
                          kw * k, kh * k};
      if (picture) {
        fill_rect(r_, art, rgb(g.ground, e));
        SDL_SetTextureScaleMode(picture, SDL_SCALEMODE_NEAREST);
        SDL_SetTextureAlphaModFloat(picture, e);
        SDL_RenderTexture(r_, picture, nullptr, &art);
        SDL_SetTextureAlphaModFloat(picture, 1);
      } else {
        // No picture yet (no set): its ground and its mark in type, as on its card.
        fill_gradient_v(r_, art, rgb(g.ground, e), rgb(kDeepNavy, e));
        const char *mark = g.id == std::string("ibarablk") ? "黒" : g.id == std::string("pinkswts") ? "桃" : "薔";
        const float px = std::min(250 * u, art.h * 0.6f), mw = text_.width(mark, Weight::kDisplay, px);
        const InkLog::Mute drawn(ink_log());  // a picture, not words
        text_mid(text_, mark, art.x + (art.w - mw) / 2, art.y + art.h / 2, Weight::kDisplay, px,
                 rgb(g.accent, 0.35f * e));
      }
      const float m = std::round(6 * u);
      stroke_rect(r_, {art.x - m, art.y - m, art.w + 2 * m, art.h + 2 * m}, std::max(1.0f, std::round(1.5f * u)),
                  rgb(g.accent, 0.7f * e));
    }
  }
  if (!d.message.empty()) {
    // The last outcome, at the foot of the right side.
    const auto lines = text_.wrap(d.message, Weight::kRegular, 22 * u, rw - 30 * u);
    float my = box.y + ph - 40 * u - 32 * u * static_cast<float>(lines.size());
    my = std::max(my, y + 10 * u);
    fill_rect(r_, {rx, my - 30 * u, std::round(4 * u), 32 * u * static_cast<float>(lines.size()) + 10 * u},
              rgb(d.message_bad ? kCrimson : kGold, e));
    for (const std::string &l : lines) {
      text_.draw(l, rx + 22 * u, my, Weight::kRegular, 22 * u, rgb(d.message_bad ? kPaleRose : kCream, 0.92f * e));
      my += 32 * u;
    }
  }

  asked.reset();
  in_panel.reset();
  if (ask_) {
    // The question, over the panel: what it does, Cancel first.
    fill_rect(r_, {0, 0, W, H}, rgb(kShade, 0.45f * ease((now_ - ask_t0_) / 0.3f)));
    const std::string body = ask_ == 1 ? std::string(tr(S::kGdForgetAskBody)) : ask_body_;
    draw_dialog(tr(ask_ == 1 ? S::kGdForgetAsk : S::kGdImportAsk), {body}, Page::kGameData, 980 * u);
    draw_keys({{cap(Nav::kConfirm), tr(S::kSelect)}, {cap(Nav::kBack), tr(S::kCancel)}});
    return;
  }
  std::vector<std::pair<std::string, std::string>> keys = {{cap(Nav::kConfirm), tr(S::kSelect)}};
  if (it.id == kIdGdChange || it.id == kIdGdChoose || it.id == kIdGdImport) {
    keys[0].second = tr(S::kGdZipKey);
    if (it.id == kIdGdImport) keys[0].second = "eeprom";
    keys.push_back({cap(Nav::kAlt), tr(S::kGdFolderKey)});
  }
  keys.push_back({cap(Nav::kBack), tr(S::kBack)});
  draw_keys(keys);
}

void Ui::draw_update(const UiState &st) {
  const float u = s_;
  draw_under(st, 0.6f);
  // The release's file made for this system, named when it has one (on Linux the tarball or the AppImage).
  std::vector<std::string> body = {format(tr(S::kUpdateBody), {st.update.version, st.update.current})};
  if (!st.update.file.empty())
    body.push_back(format(tr(on_this_system(S::kUpdateFile, S::kUpdateFileMac)), {st.update.file}));
  draw_dialog(tr(S::kUpdateTitle), body, Page::kUpdate, 1000 * u);
  draw_keys({{cap(Nav::kConfirm), tr(S::kSelect)}, {cap(Nav::kBack), tr(S::kUpdateLater)}});
}

}  // namespace rg
