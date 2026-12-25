// The first-start guide (ui.h): Welcome, the ROM set, the screen and the controls.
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

bool Ui::guide_shows_set() const {
  // Its ROM set page is for a set chosen in the program: one that came on the command line was chosen, and checked,
  // before the program opened.
  return st_ && st_->game && !st_->set_given;
}

void Ui::draw_first_run(const UiState &st) {
  const float u = s_, W = static_cast<float>(W_), H = static_cast<float>(H_);
  const Page p = page();
  // (The page of screens' words run across the whole width, over the rose: it is dimmed further.)
  draw_backdrop(p == Page::kWelcome ? 0.12f : p == Page::kScreenChoice && !tall_ ? 0.42f : 0.22f);
  const float left = edge(), e = ease(t() / 0.5f);
  const float art_a = art_.ok() ? ease((now_ - art_.appeared_at) / 0.9f) : 0.0f;
  // The steps, along the top: a gold numeral and the step's name, the one now bright; night across the top of the
  // sky behind them so the dim ones read over the rose.
  fill_gradient_v(r_, {0, 0, W, std::round(124 * u)}, rgb(kStepsNight, 0.90f), rgb(kStepsNight, 0.80f));
  fill_gradient_v(r_, {0, std::round(124 * u), W, std::round(96 * u)}, rgb(kStepsNight, 0.80f), rgb(kStepsNight, 0));
  {
    const S names[4] = {S::kStepWelcome, S::kStepRomSet, S::kStepScreen, S::kStepControls};
    const int at = p == Page::kWelcome ? 0 : p == Page::kRomCheck ? 1 : p == Page::kOrientation || p == Page::kScreenChoice ? 2 : 3;
    const bool with_set = guide_shows_set() || p == Page::kRomCheck;
    const float cy = std::round(84 * u);
    // At three times the letters with long rules between; on a narrow page, where that runs past its edge, at two
    // with short ones.
    auto steps = [&](bool draw, int k, float rule, float after) {
      float x = left;
      for (int i = 0; i < 4; ++i) {
        if (i == 1 && !with_set) continue;
        const bool done = i < at, now = i == at;
        const float a = now ? 1.0f : done ? 0.78f : 0.66f;
        const std::string n = std::to_string(i + 1 - (!with_set && i > 1 ? 1 : 0));
        const Weight wt = now ? Weight::kBold : Weight::kRegular;
        float end = draw ? type_mid(n, x, cy, Face::kNumerals, 2, Weight::kBold, 26 * u, SDL_FColor{1, 1, 1, a})
                         : x + type_width(n, Face::kNumerals, 2, Weight::kBold, 26 * u);
        end = draw ? type_mid(tr(names[i]), end + 14 * u, cy, Face::kSmall, k, wt, 23 * u, rgb(kCream, a))
                   : end + 14 * u + type_width(tr(names[i]), Face::kSmall, k, wt, 23 * u);
        if (done && draw) check_mark(r_, end + 12 * u, cy, 0.7f * u, rgb(kGold, 0.9f));
        x = end + (done ? 44 : 22) * u;
        if (i < 3) {
          if (draw) fill_rect(r_, {x, cy, rule, std::max(1.0f, std::round(1.5f * u))}, rgb(kCream, 0.25f));
          x += after;
        }
      }
      return x;
    };
    if (!tall_ || steps(false, 3, 50 * u, 72 * u) <= W - left)
      steps(true, 3, 50 * u, 72 * u);
    else
      steps(true, 2, 24 * u, 40 * u);
  }
  // Upright: the words across the page, each step's picture under them.
  // (The page of screens takes the whole width for its words and its desk.)
  const float cw = tall_ || p == Page::kScreenChoice ? W - 2 * left : std::min(820 * u, W * 0.46f);
  // The game being set up, by name in the leads.
  const GameDesc &named = st.game ? *st.game : default_game();
  const std::string game_title = japanese() ? named.title_ja : named.title_en;
  auto title_block = [&](const std::string &title, const std::string &lead, float y) {
    // Every page's title at the same scale, three times the chrome letters, broken onto a second line rather than
    // shrunk where it is longer than the column.
    const std::vector<std::string> lines = wrap_type(title, Face::kLarge, 3, cw);
    // Lines far enough apart that one's tails (p, y, g) stay clear of the next one's capitals.
    const float pitch = std::max(58 * u, type_depth(Face::kLarge, 3) + 8 * u);
    for (size_t l = 0; l < lines.size(); ++l) {
      if (l) y += pitch;
      type_base(lines[l], left - (1 - e) * 40 * u, y, Face::kLarge, 3, Weight::kDisplay, 68 * u, rgb(kCream, e));
    }
    y += 70 * u;
    for (const std::string &l : text_.wrap(lead, Weight::kRegular, 29 * u, cw)) {
      text_.draw(l, left, y, Weight::kRegular, 29 * u, rgb(kCream, 0.86f * e));
      y += 44 * u;
    }
    return y;
  };
  std::vector<std::pair<std::string, std::string>> keys = {{cap(Nav::kConfirm), tr(S::kNext)}};
  if (p != Page::kWelcome) keys.push_back({cap(Nav::kBack), tr(S::kBack)});
  keys.push_back({cap(Nav::kAlt), tr(S::kSkip)});

  if (p == Page::kWelcome) {
    // The poster: the sky framed on the right with the sisters' silhouettes standing over its foot; the logo and the
    // words on the left.
    const float k = tall_ ? 0.0f : piece_scale("sky", W * 0.40f, H * 0.66f);
    int w = 0, h = 0;
    if (k > 0 && art_.get("sky", &w, &h)) {
      const float dw = static_cast<float>(w) * k, cx = W - 150 * u - dw / 2 + (1 - e) * 50 * u, top = 170 * u;
      fill_glow(r_, cx, top + dw * 0.55f, dw * 0.95f, rgb(kCrimson, 0.35f * art_a));
      draw_piece("sky", cx, top, static_cast<int>(k), art_a * e, true, true);
      const float ks = std::max(1.0f, k - 1);
      int sw = 0, sh = 0;
      if (art_.get("silhouettes", &sw, &sh))
        draw_piece("silhouettes", cx, top + dw - static_cast<float>(sh) * ks * 0.7f, static_cast<int>(ks),
                   art_a * ease((t() - 0.3f) / 0.6f), true);
    }
    float y = 210 * u;
    const float kl = piece_scale("logo", cw, 190 * u);
    int lw = 0, lh = 0;
    if (kl > 0 && art_.get("logo", &lw, &lh)) {
      draw_piece("logo", left - 6 * u + static_cast<float>(lw) * kl / 2, y, static_cast<int>(kl), art_a * e, true);
      y += static_cast<float>(lh) * kl + 110 * u;
    } else {
      y += 150 * u;
    }
    y = title_block(tr(S::kWelcomeTitle), format(tr(S::kWelcomeLead), {game_title}), y);
    y += 20 * u;
    for (const std::string &l : text_.wrap(tr(S::kWelcomeBody), Weight::kRegular, 26 * u, cw)) {
      text_.draw(l, left, y, Weight::kRegular, 26 * u, rgb(kCream, 0.7f * e));
      y += 40 * u;
    }
    if (small_screen_) {
      // Set for a handheld's screen at this first start: said, in the gold of a note.
      y += 14 * u;
      for (const std::string &l : text_.wrap(tr(S::kWelcomeSmallScreen), Weight::kRegular, 22 * u, cw)) {
        text_.draw(l, left, y, Weight::kRegular, 22 * u, rgb(kGold, 0.85f * e));
        y += 34 * u * grown(22 * u);
      }
    }
    if (st.art_progress >= 0) {
      y += 30 * u;
      text_.draw(tr(S::kWelcomeNoArt), left, y, Weight::kRegular, 22 * u, rgb(kGold, 0.85f));
      fill_rect(r_, {left, y + 22 * u, 360 * u, std::round(4 * u)}, rgb(kCream, 0.15f));
      fill_rect(r_, {left, y + 22 * u, std::round(360 * u * st.art_progress), std::round(4 * u)}, rgb(kGold));
      y += 30 * u;
    }
    if (tall_) {
      // Upright: the sky framed under the words, as large as the room down to the keys holds, the silhouettes over
      // its foot.
      const float top = std::round(y + 70 * u), room = H - 190 * u - top;
      const float ks = piece_scale("sky", W * 0.78f, room);
      int sw = 0, sh = 0;
      if (ks > 0 && art_.get("sky", &sw, &sh)) {
        const float dh = static_cast<float>(sh) * ks, cx = W / 2 + (1 - e) * 50 * u, sy = top + (room - dh) / 2;
        fill_glow(r_, cx, sy + dh * 0.55f, static_cast<float>(sw) * ks * 0.95f, rgb(kCrimson, 0.35f * art_a));
        draw_piece("sky", cx, sy, static_cast<int>(ks), art_a * e, true, true);
        const float kk = std::max(1.0f, ks - 1);
        int lw2 = 0, lh2 = 0;
        if (art_.get("silhouettes", &lw2, &lh2))
          draw_piece("silhouettes", cx, sy + dh - static_cast<float>(lh2) * kk * 0.7f, static_cast<int>(kk),
                     art_a * ease((t() - 0.3f) / 0.6f), true);
      }
    }
  } else if (p == Page::kRomCheck && st.game) {
    float y = title_block(tr(S::kRomCheckTitle), tr(S::kRomCheckLead), 260 * u);
    y += 30 * u;
    const GameDesc &g = *st.game;
    const float rh = row_for(Face::kLarge, 2, 64 * u), pad = 22 * u;
    fill_rect(r_, {left, y, cw, rh * 4 + 2 * pad}, rgb(kDeepNavy, 0.82f * e));
    fill_rect(r_, {left, y, std::round(5 * u), rh * 4 + 2 * pad}, rgb(kTeal, e));
    for (int i = 0; i < 4; ++i) {
      const InkLog::Region in_files(ink_log(), "the files' box", {left, y, cw, rh * 4 + 2 * pad});
      const float cy = std::round(y + pad + rh * (static_cast<float>(i) + 0.5f));
      const float ei = ease((t() - 0.15f - 0.12f * static_cast<float>(i)) / 0.35f);
      if (i) fill_rect(r_, {left + 30 * u, cy - rh / 2, cw - 60 * u, 1}, rgb(kCream, 0.08f));
      // The file, its size and its CRC-32 (the lead names it), each in a column from the panel's right; the check
      // says it matched.
      check_mark(r_, left + 36 * u, cy, 0.85f * u, rgb(kGold, ei));
      type_mid(g.files[i].name, left + 80 * u, cy, Face::kLarge, 2, Weight::kBold, 28 * u, rgb(kCream, e));
      char size[32], crc[32];
      std::snprintf(size, sizeof size, "%.0f MB", static_cast<double>(g.files[i].size) / (1024.0 * 1024.0));
      std::snprintf(crc, sizeof crc, "%08x", g.files[i].crc);
      const float cx = left + cw - 40 * u - type_width("DDDDDDDD", Face::kSmall, 3, Weight::kRegular, 24 * u);
      const float sx = cx - 60 * u;
      type_mid(size, sx - type_width(size, Face::kSmall, 3, Weight::kRegular, 24 * u), cy, Face::kSmall, 3,
               Weight::kRegular, 24 * u, rgb(kCream, 0.8f * e));
      type_mid(crc, cx, cy, Face::kSmall, 3, Weight::kRegular, 24 * u, rgb(kGold, 0.9f * ei));
    }
    y += rh * 4 + 2 * pad + 50 * u;
    char set[96];
    std::snprintf(set, sizeof set, "%s", fmt(tr(S::kRomCheckRevision), g.mame_set).c_str());
    text_.draw(set, left, y, Weight::kBold, 24 * u, rgb(kCream, 0.85f * e));
    text_.draw(elide_mid(text_, st.set_path, Weight::kRegular, 22 * u, cw), left, y + 38 * u, Weight::kRegular, 22 * u,
               rgb(kCream, 0.55f * e));
    // The zip inside it that was read as the set, when it was wrapped in another.
    if (!st.set_inner.empty())
      text_.draw(elide_mid(text_, format(tr(S::kCheckInner), {st.set_inner}), Weight::kRegular, 22 * u, cw), left,
                 y + 72 * u, Weight::kRegular, 22 * u, rgb(kCream, 0.55f * e));
    if (tall_) {
      // Upright: the card under the set's name, in the middle of the room down to the keys.
      const float top = std::round(y + (st.set_inner.empty() ? 110 : 140) * u), room = H - 190 * u - top;
      const float k = piece_scale("card", W * 0.8f, room);
      int cw_px = 0, ch_px = 0;
      if (k > 0 && art_.get("card", &cw_px, &ch_px))
        draw_piece("card", W / 2 + (1 - e) * 50 * u, top + (room - static_cast<float>(ch_px) * k) / 2,
                   static_cast<int>(k), art_a * e, true, true);
    } else {
      const float k = piece_scale("card", W - left - cw - 260 * u, H * 0.66f);
      int cw_px = 0;
      if (k > 0 && art_.get("card", &cw_px, nullptr))
        draw_piece("card", W - 150 * u - static_cast<float>(cw_px) * k / 2 + (1 - e) * 50 * u, 200 * u,
                   static_cast<int>(k), art_a * e, true, true);
    }
  } else if (p == Page::kScreenChoice) {
    // The screens as they stand on the desk, the one the guide is on lit; what is chosen so far under the words.
    float y = title_block(tr(S::kScreensTitle), format(tr(S::kScreensLead), {std::to_string(st.screens.size())}),
                          260 * u);
    const std::string chosen =
        format(tr(S::kScreensChosen), {set_.screen.automatic ? std::string(tr(S::kScreenAuto)) : screen_value(cw)});
    text_.draw(elide_end(text_, chosen, Weight::kBold, 24 * u, cw), left, y + 4 * u, Weight::kBold, 24 * u,
               rgb(kGold, e));
    y += 60 * u;
    screens_drawn_ = draw_screens(st, {left, y, cw, H - (tall_ ? 190 : 150) * u - y}, e);
    keys.insert(keys.begin() + 1, {cap(Nav::kLeft), tr(S::kScreensChoose)});
  } else if (p == Page::kOrientation) {
    float y = title_block(tr(S::kScreenTitle), format(tr(S::kScreenLead), {game_title}), 260 * u);
    y += 30 * u;
    if (const int number = upright_screen_number()) {
      // The screen chosen stands upright: the game fills it as it is, and the page says so above the turns.
      upright_note_ = true;
      fill_rect(r_, {left, y, 44 * u, std::max(1.0f, std::round(2 * u))}, rgb(kGold, 0.95f * e));
      y += 40 * u;
      for (const std::string &l : text_.wrap(format(tr(S::kScreenUpright), {std::to_string(number)}), Weight::kBold,
                                             26 * u, cw)) {
        text_.draw(l, left, y, Weight::kBold, 26 * u, rgb(kGold, e));
        y += 40 * u;
      }
      y += 20 * u;
    }
    const int sel = selection(Page::kOrientation);
    float &anim = sel_anim_.try_emplace(p, static_cast<float>(sel)).first->second;
    const float dt = std::clamp(now_ - last_now_, 0.0f, 0.1f);
    anim += (static_cast<float>(sel) - anim) * (1 - std::exp(-dt * 16));
    const float rh = 70 * u;
    fill_gradient_v(r_, {0, std::round(y + anim * rh + 5 * u), left + cw, rh - 10 * u}, rgb(kTealLight, 0.95f),
                    rgb(kTealDark, 0.95f));
    fill_rect(r_, {left + cw - 4 * u, std::round(y + anim * rh + 5 * u), 4 * u, rh - 10 * u}, rgb(kCrimson));
    for (int i = 0; i < 4; ++i) {
      const float cy = std::round(y + rh * (static_cast<float>(i) + 0.5f));
      const bool on = i == sel;
      // A small monitor in the way it stands.
      const bool side = i == 1 || i == 3;
      const float mw = std::round((side ? 24 : 38) * u), mh = std::round((side ? 38 : 24) * u);
      stroke_rect(r_, {std::round(left + 40 * u - mw / 2), cy - std::round(mh / 2), mw, mh}, std::round(2.5f * u),
                  rgb(kCream, on ? 1.0f : 0.6f));
      const float dot = std::round(5 * u);
      const float ox = i == 1 ? -mw / 2 + 7 * u : i == 3 ? mw / 2 - 7 * u : 0;
      const float oy = i == 0 ? -mh / 2 + 7 * u : i == 2 ? mh / 2 - 7 * u : 0;
      fill_rect(r_, {std::round(left + 40 * u + ox - dot / 2), std::round(cy + oy - dot / 2), dot, dot},
                rgb(kGold, on ? 1.0f : 0.6f));
      type_mid(tr(kRotNames[i]), left + 90 * u + (on ? 8 * u : 0), cy, Face::kSmall, 3,
               on ? Weight::kBold : Weight::kRegular, 32 * u, on ? SDL_FColor{1, 1, 1, 1} : rgb(kCream, 0.8f));
      const std::string deg = std::to_string(i * 90);
      // The degrees, a small drawn ring for the degree sign.
      const float dw = type_width(deg, Face::kSmall, 3, Weight::kRegular, 24 * u);
      const float dx = left + cw - 50 * u - dw;
      type_mid(deg, dx, cy, Face::kSmall, 3, Weight::kRegular, 24 * u, rgb(kGold, on ? 1.0f : 0.7f));
      stroke_arc(r_, dx + dw + 9 * u, cy - 9 * u, 3.5f * u, 2 * u, 0, 6.2832f, rgb(kGold, on ? 1.0f : 0.7f));
      hits_.push_back({{0, cy - rh / 2, left + cw, rh}, 0, i});
    }
    // The live preview: a monitor with the picture as it will stand on it.
    // Upright: under the list, a monitor of this screen's own shape.
    const float list_end = y + rh * 4;
    float mx = std::round(left + cw + 120 * u), sw = std::round(W - mx - 140 * u), sh = std::round(sw * 9 / 16),
          top = std::round(250 * u);
    if (tall_) {
      top = std::round(list_end + 70 * u);
      sh = std::round(std::max(120 * u, H - 190 * u - 116 * u - 22 * u - top));
      sw = std::round(sh * W / H);
      mx = std::round((W - sw) / 2);
    }
    fill_rect(r_, {mx - 18 * u, top - 18 * u, sw + 36 * u, sh + 36 * u}, rgb(kPlate, 0.96f));
    stroke_rect(r_, {mx - 18 * u, top - 18 * u, sw + 36 * u, sh + 36 * u}, std::round(2 * u), rgb(kCream, 0.2f));
    fill_rect(r_, {mx + sw / 2 - 40 * u, top + sh + 18 * u, 80 * u, 50 * u}, rgb(kPlate, 0.96f));
    fill_rect(r_, {mx + sw / 2 - 150 * u, top + sh + 64 * u, 300 * u, 16 * u}, rgb(kPlate, 0.96f));
    fill_rect(r_, {mx, top, sw, sh}, rgb(0x000000));
    const float rot = static_cast<float>(set_.rotation);
    const bool side = set_.rotation == 90 || set_.rotation == 270;
    const float k = side ? std::min(sw / 320, sh / 240) : std::min(sw / 240, sh / 320);
    const SDL_FRect d{mx + sw / 2 - 120 * k, top + sh / 2 - 160 * k, 240 * k, 320 * k};
    int skw = 0, skh = 0;
    if (st.game_drawn && st.game_tex) {
      SDL_SetTextureScaleMode(st.game_tex, SDL_SCALEMODE_LINEAR);
      SDL_RenderTextureRotated(r_, st.game_tex, nullptr, &d, rot, nullptr, SDL_FLIP_NONE);
      SDL_SetTextureScaleMode(st.game_tex, SDL_SCALEMODE_NEAREST);
    } else if (SDL_Texture *sky = art_.get("sky", &skw, &skh)) {
      // Before the game has drawn: the title's sky stands in for its picture, the same shape.
      const SDL_FRect src{static_cast<float>(skw) / 8, 0, static_cast<float>(skw) * 0.75f, static_cast<float>(skh)};
      SDL_SetTextureScaleMode(sky, SDL_SCALEMODE_LINEAR);
      SDL_SetTextureAlphaModFloat(sky, art_a);
      SDL_RenderTextureRotated(r_, sky, &src, &d, rot, nullptr, SDL_FLIP_NONE);
      SDL_SetTextureAlphaModFloat(sky, 1);
      SDL_SetTextureScaleMode(sky, SDL_SCALEMODE_NEAREST);
      int lw = 0, lh = 0;
      if (SDL_Texture *logo = art_.get("logo", &lw, &lh)) {
        // The logo across the stand-in, turned with it.
        const float lk = d.w * 0.9f / static_cast<float>(lw);
        const float ccx = d.x + d.w / 2, ccy = d.y + d.h / 2;
        const float rad = rot * 3.14159265f / 180;
        const float ox = 0, oy = d.h * 0.28f;  // below the middle, before turning
        const float tx2 = ccx + ox * std::cos(rad) - oy * std::sin(rad), ty2 = ccy + ox * std::sin(rad) + oy * std::cos(rad);
        const SDL_FRect ld{tx2 - static_cast<float>(lw) * lk / 2, ty2 - static_cast<float>(lh) * lk / 2,
                           static_cast<float>(lw) * lk, static_cast<float>(lh) * lk};
        SDL_SetTextureAlphaModFloat(logo, art_a);
        SDL_RenderTextureRotated(r_, logo, nullptr, &ld, rot, nullptr, SDL_FLIP_NONE);
        SDL_SetTextureAlphaModFloat(logo, 1);
      }
    }
    // Its caption on a dark plate of the stand's colour, so it reads over the pale rose behind.
    const std::string cap_text = upper(tr(S::kPreview));
    const float capw = type_width(cap_text, Face::kSmall, 3, Weight::kBold, 20 * u);
    const float capy = std::round(top + sh + 116 * u);
    fill_rect(r_, {std::round(mx + sw / 2 - capw / 2 - 18 * u), capy - std::round(22 * u), std::round(capw + 36 * u),
                   std::round(44 * u)},
              rgb(kPlate, 0.9f));
    type_mid(cap_text, mx + sw / 2 - capw / 2, capy, Face::kSmall, 3, Weight::kBold, 20 * u, rgb(kCream, 0.88f));
    keys.insert(keys.begin() + 1, {cap(Nav::kUp), tr(S::kChange)});
  } else if (p == Page::kControlsIntro) {
    float y = title_block(tr(S::kControlsTitle), tr(pad_in_use() ? S::kControlsLeadPad : S::kControlsLead),
                          260 * u);
    y += 30 * u;
    const bool pad = !st.pad_name.empty();
    const std::string status = pad ? fmt(tr(S::kPadConnected), st.pad_name) : tr(S::kNoPad);
    float sy = y + 10 * u;
    for (const std::string &l : text_.wrap(status, Weight::kRegular, 26 * u, cw)) {
      text_.draw(l, left, sy + 26 * u, Weight::kRegular, 26 * u, rgb(pad ? kCream : kGold, 0.85f * e));
      sy += 40 * u;
    }
    // The pad under the words, the table of buttons beside them.
    if (tall_) {
      // Upright: the pad under the words, the table of buttons under it across the page.
      draw_pad(W / 2, sy + 190 * u, ease((t() - 0.1f) / 0.5f));
      draw_controls_table(left, sy + 380 * u, cw, false);
    } else {
      draw_pad(left + std::min(cw, 760 * u) / 2, std::max(sy + 170 * u, 640 * u), ease((t() - 0.1f) / 0.5f));
      const float tx = left + cw + 110 * u, tw = std::min(W - tx - 140 * u, 720 * u);
      draw_controls_table(tx, 200 * u, tw, false);
    }
    keys[0].second = tr(S::kFinish);
  }
  draw_keys(keys);
}

}  // namespace rg
