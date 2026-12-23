// The game select (ui.h): a card for each game.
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

void Ui::draw_game_select(const UiState &st) {
  const float u = s_, W = static_cast<float>(W_);
  draw_backdrop(0.30f);
  draw_header(tr(S::kChooseGame), 170 * u);
  const auto list = games();
  const int sel = selection(Page::kGameSelect);
  float &anim = sel_anim_.try_emplace(Page::kGameSelect, static_cast<float>(sel)).first->second;
  const float dt = std::clamp(now_ - last_now_, 0.0f, 0.1f);
  anim += (static_cast<float>(sel) - anim) * (1 - std::exp(-dt * 14));
  // Every card is one size, its picture one frame at one place in it (games.h, CardLayer: twice its size at 1080 rows)
  // and its lines on the same heights, so nothing about one game moves another's words. Whole pixels throughout, so
  // the three stay equal at every screen's size.
  // On an upright screen the cards lie one under another across the page, the picture at the left, the words at its
  // right.
  const bool stack = tall_;
  const float pad = std::round(30 * u);
  const float art_w = std::round(static_cast<float>(2 * kCardPictureW) * u);
  const float art_h = std::round(static_cast<float>(2 * kCardPictureH) * u);
  const float cw = stack ? std::round(std::min(W - 2 * edge(), 1100 * u)) : std::round(520 * u);
  const float ch = stack ? art_h + 2 * pad : std::round(720 * u), gap = std::round((stack ? 20 : 40) * u);
  const float total = cw * static_cast<float>(list.size()) + gap * static_cast<float>(list.size() - 1);
  const float x0 = std::round((W - (stack ? cw : total)) / 2), y0 = std::round(222 * u);
  const float art_a = art_.ok() ? ease((now_ - art_.appeared_at) / 0.9f) : 0.0f;
  const float text_dx = stack ? art_w + std::round(36 * u) : 0;  // the words' left, from the picture's
  const float room = stack ? cw - 2 * pad - text_dx : art_w;
  // The titles, each on one line or two, all at one size: the chrome letters where they can set every title, else the
  // shipped face at the largest size at which every title fits.
  const bool ja = japanese();
  const auto title_of = [&](const GameDesc &g) { return std::string(ja ? g.title_ja : g.title_en); };
  const auto broken = [&](const std::string &title, const auto &width) {
    // One line if it fits; else broken after a colon, or at the space that leaves the two lines most alike.
    std::vector<std::string> best;
    if (width(title) <= room) return std::vector<std::string>{title};
    float least = room + 0.5f;
    for (size_t sp = title.find(' '); sp != std::string::npos; sp = title.find(' ', sp + 1)) {
      const std::string a = title.substr(0, sp), b = title.substr(sp + 1);
      const float wide = std::max(width(a), width(b));
      if (a.empty() || b.empty() || wide > room) continue;
      if (a.back() == ':') return std::vector<std::string>{a, b};
      if (wide < least) {
        least = wide;
        best = {a, b};
      }
    }
    return best;
  };
  bool chrome = true;
  for (const GameDesc &g : list) chrome = chrome && game_face(title_of(g), Face::kLarge);
  std::vector<std::vector<std::string>> titles;
  int title_k = 2;
  float title_px = std::round(36 * u);
  for (;;) {
    titles.clear();
    bool fits = true;
    for (const GameDesc &g : list) {
      titles.push_back(broken(title_of(g), [&](const std::string &s) {
        return chrome ? type_width(s, Face::kLarge, title_k, Weight::kDisplay, title_px)
                      : text_.width(s, Weight::kDisplay, title_px);
      }));
      fits = fits && !titles.back().empty();
    }
    if (fits) break;
    if (chrome && title_k > 1) {
      --title_k;
    } else if (chrome) {
      chrome = false;
    } else if (title_px > 22 * u) {
      title_px = std::round(title_px - std::max(1.0f, 2 * u));
    } else {
      for (size_t i = 0; i < titles.size(); ++i)
        if (titles[i].empty()) titles[i] = {elide_end(text_, title_of(list[i]), Weight::kDisplay, title_px, room)};
      break;
    }
  }
  // The heights of a card's lines, from its picture's foot. A title of one line leaves the second one's room.
  const float line1 = std::round(52 * u);
  const float line2 = line1 + std::round(std::max(40 * u, type_depth(Face::kLarge, title_k) + 6 * u));
  const float other_line = line2 + std::round(42 * u), maker_line = other_line + std::round(28 * u);
  for (size_t i = 0; i < list.size(); ++i) {
    const GameDesc &g = list[i];
    const float e = ease((t() - 0.07f * static_cast<float>(i)) / 0.5f);
    const float near = clamp01(1 - std::abs(anim - static_cast<float>(i)));
    const bool on = static_cast<int>(i) == sel;
    // Ready: the game running, or one whose set is remembered (chosen, it is checked again and started).
    const bool running = g.playable && st.game == &g && st.machine_running;
    const auto kept_set = set_.rom_set.find(g.id);
    const bool ready = running || (g.playable && kept_set != set_.rom_set.end() && !kept_set->second.empty());
    const float x = stack ? x0 : x0 + static_cast<float>(i) * (cw + gap);
    const float y = stack ? y0 + static_cast<float>(i) * (ch + gap) : y0;
    const float shake = on && now_ - shake_t0_ < 0.3f ? std::sin((now_ - shake_t0_) * 60) * 6 * u * (1 - (now_ - shake_t0_) / 0.3f) : 0;
    const SDL_FRect card{std::round(x + shake), std::round(y + (1 - e) * 60 * u), cw, ch};
    // Shadow, body, and the game's accent round the selected card.
    fill_rect(r_, {card.x + std::round(8 * u), card.y + std::round(16 * u), cw, ch}, rgb(0x000000, 0.35f * e));
    if (near > 0.01f) {
      const float m = std::round(5 * u);
      fill_rect(r_, {card.x - m, card.y - m, cw + 2 * m, ch + 2 * m}, rgb(g.accent, near * e));
    }
    fill_rect(r_, card, rgb(kDeepNavy, (0.94f + 0.06f * near) * e));
    const InkLog::Region in_card(ink_log(), "its card", card);  // the self-test's measure
    hits_.push_back({card, 6, static_cast<int>(i)});
    // The picture: the game's own when it is there, else its ground colour and its mark in type.
    const SDL_FRect art{card.x + pad, card.y + pad, art_w, art_h};
    SDL_Texture *picture = running ? art_.card() : i < st.card_art.size() ? st.card_art[i] : nullptr;
    if (picture) {
      fill_rect(r_, art, rgb(g.ground, e));
      // Its pixels sharp: as they are at a whole-number scale, and even in size at any other.
      const bool whole = std::fmod(art.w, static_cast<float>(kCardPictureW)) == 0 &&
                         std::fmod(art.h, static_cast<float>(kCardPictureH)) == 0;
      SDL_SetTextureScaleMode(picture, whole ? SDL_SCALEMODE_NEAREST : SDL_SCALEMODE_PIXELART);
      SDL_SetTextureAlphaModFloat(picture, running ? art_a * e : e);
      SDL_RenderTexture(r_, picture, nullptr, &art);
      SDL_SetTextureAlphaModFloat(picture, 1);
    } else if (!st.game) {
      fill_rect(r_, art, rgb(g.ground, e));  // no game's art behind the cards: this one's colour, flat
    } else {
      fill_gradient_v(r_, art, rgb(g.ground, e), rgb(kDeepNavy, e));
      const char *mark = g.id == std::string("ibarablk") ? "黒" : g.id == std::string("pinkswts") ? "桃" : "薔";
      const float px = 250 * u, mw = text_.width(mark, Weight::kDisplay, px);
      const InkLog::Mute drawn(ink_log());  // a picture, not words
      text_mid(text_, mark, art.x + (art.w - mw) / 2, art.y + art.h / 2, Weight::kDisplay, px,
               rgb(g.accent, 0.35f * e));
    }
    // A set given for a game a later release plays (--rom, from the launcher) is kept for it: said on the band across
    // the head of its picture, with the set's name.
    // One given at start for a game this release plays that is not right is named there too, whether or not the game
    // has a set that works; the game data panel says what is wrong with it.
    const std::string refused = i < st.refused_sets.size() ? st.refused_sets[i] : std::string();
    const bool kept_for_later = !g.playable && kept_set != set_.rom_set.end() && !kept_set->second.empty();
    if (kept_for_later || !refused.empty()) {
      const float bh = std::round(92 * u), in = std::round(22 * u);
      const SDL_FRect band{art.x, art.y, art.w, bh};
      const float across = band.w - 2 * in - 34 * u;
      if (refused.empty()) {
        fill_gradient_v(r_, band, rgb(kTealLight, 0.94f * e), rgb(kTealDark, 0.94f * e));
        fill_rect(r_, {band.x, band.y + bh - std::round(2 * u), band.w, std::round(2 * u)}, rgb(kCream, 0.35f * e));
        check_mark(r_, band.x + in, band.y + 30 * u, 0.85f * u, rgb(kCream, e));
      } else {
        fill_rect(r_, band, rgb(kDeepNavy, 0.94f * e));
        fill_rect(r_, {band.x, band.y, std::round(4 * u), bh}, rgb(kCrimson, e));
        cross_mark(r_, band.x + in, band.y + 30 * u, u, rgb(kPaleRose, e));
      }
      const SDL_FColor words = refused.empty() ? rgb(kCream, e) : rgb(kPaleRose, e);
      text_mid(text_, elide_end(text_, tr(refused.empty() ? S::kCardSetKept : S::kBadSetTitle), Weight::kBold, 22 * u, across),
               band.x + in + 34 * u, band.y + 30 * u, Weight::kBold, 22 * u, words);
      const std::string name =
          refused.empty() ? path_to_utf8(path_from_utf8(kept_set->second).filename()) : refused;
      text_mid(text_, elide_mid(text_, name, Weight::kRegular, 19 * u, across), band.x + in + 34 * u, band.y + 62 * u,
               Weight::kRegular, 19 * u, rgb(kCream, 0.78f * e));
    }
    // The band the menus carry the selected item on, behind the selected card's title, as deep as its lines. Upright,
    // the lines start at the picture's head, right of it.
    const float foot = stack ? std::round(art.y - 6 * u) : art.y + art.h;
    const float tx = art.x + text_dx;
    if (near > 0.01f) {
      const float top = std::round(foot + 10 * u), bottom = std::round(foot + (titles[i].size() > 1 ? line2 : line1) + 14 * u);
      const float bx = stack ? std::round(tx - 18 * u) : card.x, bw = stack ? card.x + cw - bx : cw;
      fill_gradient_v(r_, {bx, top, bw, bottom - top}, rgb(kTealLight, 0.95f * near * e), rgb(kTealDark, 0.95f * near * e));
      fill_rect(r_, {bx, top, bw, std::max(1.0f, std::round(1.5f * u))}, rgb(kTealRule, 0.6f * near * e));
    }
    // Words: the title, then the other language's, the maker and the year.
    const SDL_FColor tc = on ? SDL_FColor{1, 1, 1, e} : rgb(kCream, (g.playable ? 0.9f : 0.6f) * e);
    for (size_t l = 0; l < titles[i].size(); ++l) {
      const float base = foot + (l ? line2 : line1);
      if (chrome)
        type_base(titles[i][l], tx, base, Face::kLarge, title_k, Weight::kDisplay, title_px, tc);
      else
        text_.draw(titles[i][l], tx, base, Weight::kDisplay, title_px, tc);
    }
    text_.draw(elide_end(text_, ja ? g.title_en : g.title_ja, Weight::kRegular, 20 * u, room), tx, foot + other_line,
               Weight::kRegular, 20 * u, rgb(kCream, 0.68f * e));
    text_.draw(ja ? g.subtitle_ja : g.subtitle_en, tx, foot + maker_line, Weight::kRegular, 20 * u,
               rgb(kCream, 0.52f * e));
    // Its state: a check, a cross or a lock, and a word, level with the Game data button.
    const float ty = std::round(card.y + ch - 38 * u);
    const bool bad = !ready && !refused.empty();
    const std::string chip = tr(ready        ? S::kCardReady
                                : bad        ? S::kCardSetBad
                                : g.playable ? S::kCardNoSet
                                             : S::kCardLater);
    if (ready)
      check_mark(r_, tx + 2 * u, ty - 2 * u, 0.85f * u, rgb(kGold, e));
    else if (bad)
      cross_mark(r_, tx + 2 * u, ty - u, u, rgb(kPaleRose, e));
    else
      padlock(r_, tx + 2 * u, ty - 7 * u, u, rgb(kCream, 0.5f * e));
    type_mid(chip, tx + 32 * u, ty, Face::kSmall, 3, Weight::kBold, 20 * u,
             ready ? rgb(kGold, e) : bad ? rgb(kPaleRose, e) : rgb(kCream, 0.6f * e));
    // The Game data button on a card that can be played; a card with no set has none (chosen, it opens the panel to
    // choose one), so its longer "No ROM set" keeps the row.
    if (ready) draw_card_button(card, static_cast<int>(i), e * (0.55f + 0.45f * near));
  }
  draw_keys({{cap(Nav::kConfirm), tr(S::kSelect)},
             {cap(Nav::kAlt), tr(S::kGameDataKey)},
             {cap(Nav::kBack), tr(st.machine_running ? S::kBack : S::kQuit)}});
}

}  // namespace rg
