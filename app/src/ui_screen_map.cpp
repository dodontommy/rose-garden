// The page of screens (ui.h, Page::kScreenChoice): the screens connected drawn as they stand on the desk, in their
// places, shapes and proportions, each with its number, name and size; the one the game is on lit and marked, an
// upright one called out. A direction, the pad, the stick or a click chooses one, and the game moves there at once
// (App::apply_window asks to keep it). The guide's screen step begins with it when two or more screens are connected
// (ui_first_run.cpp draws it there); Settings > Display > Screen opens it too.
#include <algorithm>
#include <climits>
#include <cmath>

#include "ink_log.h"
#include "ui.h"
#include "ui_parts.h"

namespace rg {

using namespace palette;
using namespace ui_parts;

bool Ui::guide_has_screens() const { return st_ && st_->screens.size() > 1; }

bool Ui::screen_choice_in_settings() const {
  return stack_.size() >= 2 && stack_[stack_.size() - 2] == Page::kSettings;
}

int Ui::screen_here() const {
  if (!st_ || !st_->screen_on) return -1;
  for (size_t i = 0; i < st_->screens.size(); ++i)
    if (st_->screens[i].id == st_->screen_on) return static_cast<int>(i);
  return -1;
}

int Ui::upright_screen_number() const {
  if (!guide_has_screens()) return 0;
  const int i = screen_here();
  return i >= 0 && stands_upright(st_->screens[static_cast<size_t>(i)]) ? i + 1 : 0;
}

void Ui::choose_screen(int index) {
  if (!st_ || index < 0 || index >= static_cast<int>(st_->screens.size())) return;
  const ScreenInfo &s = st_->screens[static_cast<size_t>(index)];
  const ScreenChoice c = choice_of(s, st_->screens);
  if (!set_.screen.automatic && set_.screen == c) {  // the one chosen already
    play(UiSound::kMove);
    return;
  }
  set_.screen = c;
  play(UiSound::kConfirm);
  settings_changed = true;
}

void Ui::screen_choice_nav(Nav n) {
  const bool settings = screen_choice_in_settings();
  switch (n) {
    case Nav::kUp:
    case Nav::kDown:
    case Nav::kLeft:
    case Nav::kRight: {
      const int dx = n == Nav::kLeft ? -1 : n == Nav::kRight ? 1 : 0;
      const int dy = n == Nav::kUp ? -1 : n == Nav::kDown ? 1 : 0;
      const int here = screen_here();
      const int to = st_ ? screen_toward(st_->screens, here, dx, dy) : -1;
      if (to < 0 || to == here) {  // no screen that way
        play(UiSound::kLocked);
        shake_t0_ = now_;
        return;
      }
      choose_screen(to);
      return;
    }
    case Nav::kConfirm:
      if (settings) {
        back();
        return;
      }
      // The guide sets what follows for the screen it goes on from (kept, or the one it went back to): an upright
      // one shows the game as it is, unturned. Not at the choice itself: a choice sent back leaves the turn as it was.
      if (upright_screen_number() && set_.rotation != 0) {
        set_.rotation = 0;
        sel_[Page::kOrientation] = 0;
        settings_changed = true;
      }
      play(UiSound::kPage);
      push(Page::kOrientation);
      return;
    case Nav::kAlt:
      if (!settings) {  // the guide's Skip
        play(UiSound::kConfirm);
        actions.push_back(Action::kFirstRunDone);
        return;
      }
      // Settings: Automatic, which leaves the game where it is.
      if (!set_.screen.automatic) {
        set_.screen = ScreenChoice{};
        play(UiSound::kAdjust);
        settings_changed = true;
      }
      return;
    default: return;
  }
}

namespace {

// Lines of words on a small plate of their own (a note on a screen), `px` high, its top-left at x, y. Returns its
// size.
SDL_FPoint tag(SDL_Renderer *r, Text &text, const std::vector<std::string> &lines, float x, float y, float px,
               float pad, SDL_FColor ground, SDL_FColor ink, bool draw = true) {
  if (lines.empty()) return {0, 0};
  const float pitch = std::round(px * 1.3f), h = std::round(pitch * static_cast<float>(lines.size()) + pad);
  float w = 0;
  for (const std::string &l : lines) w = std::max(w, text.width(l, Weight::kBold, px));
  w = std::round(w + 2 * pad);
  if (!draw) return {w, h};
  fill_rect(r, {std::round(x), std::round(y), w, h}, ground);
  float cy = y + pad / 2 + pitch / 2;
  for (const std::string &l : lines) {
    text_mid(text, l, x + pad, std::round(cy), Weight::kBold, px, ink);
    cy += pitch;
  }
  return {w, h};
}

// The desktop's extent, in its own coordinates.
SDL_Rect extent(const std::vector<ScreenInfo> &list) {
  int x0 = INT_MAX, y0 = INT_MAX, x1 = INT_MIN, y1 = INT_MIN;
  for (const ScreenInfo &s : list) {
    x0 = std::min(x0, s.bounds.x);
    y0 = std::min(y0, s.bounds.y);
    x1 = std::max(x1, s.bounds.x + std::max(1, s.bounds.w));
    y1 = std::max(y1, s.bounds.y + std::max(1, s.bounds.h));
  }
  return {x0, y0, std::max(1, x1 - x0), std::max(1, y1 - y0)};
}

}  // namespace

int Ui::draw_screens(const UiState &st, const SDL_FRect &area, float a) {
  const int n = static_cast<int>(st.screens.size());
  if (n == 0 || area.w <= 0 || area.h <= 0) return 0;
  const float u = s_;
  const InkLog::Region in_screens(ink_log(), "the screens", area);
  if (!tall_) {
    draw_screen_map(st, area, a, false, true);
    return n;
  }
  // Upright: the desk across the page, as high as its width allows, and under it a row for each screen, in large
  // letters; the two together nearer the words above than the keys below.
  const float row_h = std::round(96 * u), gap = std::round(56 * u);
  const float rows_h = row_h * static_cast<float>(n);
  const SDL_Rect ext = extent(st.screens);
  const float natural = static_cast<float>(ext.h) * area.w / static_cast<float>(ext.w) + std::round(43 * u);
  const float map_h = std::max(60 * u, std::min(area.h - rows_h - gap, natural));
  const float total = map_h + gap + rows_h;
  const float top = std::round(area.y + std::max(0.0f, (area.h - total) * 0.3f));
  const float under = draw_screen_map(st, {area.x, top, area.w, map_h}, a, true, false);
  draw_screen_rows(st, area.x, under + gap, area.w, row_h, a);
  return n;
}

float Ui::draw_screen_map(const UiState &st, const SDL_FRect &area, float a, bool at_top, bool tags) {
  const std::vector<ScreenInfo> &list = st.screens;
  const int n = static_cast<int>(list.size());
  const float u = s_;
  const int here = screen_here();
  const SDL_Rect ext = extent(list);
  const float bw = static_cast<float>(ext.w), bh = static_cast<float>(ext.h);
  // Room under them for the stands; the desk as large as the rest holds.
  const float neck_h = std::round(26 * u), foot_h = std::round(9 * u), stand_h = neck_h + foot_h;
  const float k = std::min(area.w / bw, (area.h - stand_h - 8 * u) / bh);
  if (k <= 0) return area.y;
  const float ox = std::round(area.x + (area.w - bw * k) / 2);
  const float oy = std::round(at_top ? area.y : area.y + (area.h - stand_h - bh * k) / 2);
  const float gap = std::max(2.0f, std::round(7 * u));  // between two screens side by side: twice this
  const float bz = std::max(2.0f, std::round(7 * u));   // the bezel
  const float line = std::max(1.0f, std::round(1.5f * u));

  std::vector<SDL_FRect> outer(static_cast<size_t>(n));
  for (int i = 0; i < n; ++i) {
    const SDL_Rect &b = list[static_cast<size_t>(i)].bounds;
    const float x = std::round(ox + static_cast<float>(b.x - ext.x) * k + gap);
    const float y = std::round(oy + static_cast<float>(b.y - ext.y) * k + gap);
    outer[static_cast<size_t>(i)] = {x, y, std::round(ox + static_cast<float>(b.x - ext.x + b.w) * k - gap) - x,
                                     std::round(oy + static_cast<float>(b.y - ext.y + b.h) * k - gap) - y};
  }
  // The stands first, behind: under each screen with nothing standing below it.
  for (int i = 0; i < n; ++i) {
    const SDL_FRect &o = outer[static_cast<size_t>(i)];
    bool below = false;
    for (int j = 0; j < n; ++j) {
      const SDL_FRect &p = outer[static_cast<size_t>(j)];
      if (j != i && p.x < o.x + o.w && p.x + p.w > o.x && p.y >= o.y + o.h - 1 && p.y < o.y + o.h + stand_h + gap * 2)
        below = true;
    }
    if (below) continue;
    const float cx = o.x + o.w / 2, bottom = o.y + o.h;
    const float nw = std::round(std::clamp(o.w * 0.12f, 10 * u, 44 * u));
    const float fw = std::round(std::clamp(o.w * 0.45f, 40 * u, 220 * u));
    // In the bezel's plate and with its thin light edge, so a stand reads on the night as well as over the rose.
    const SDL_FRect neck{std::round(cx - nw / 2), bottom - line, nw, neck_h + line};
    const SDL_FRect base{std::round(cx - fw / 2), bottom + neck_h, fw, foot_h};
    fill_rect(r_, neck, rgb(kPlate, 0.97f * a));
    fill_rect(r_, base, rgb(kPlate, 0.97f * a));
    fill_rect(r_, {neck.x, neck.y, line, neck.h}, rgb(kCream, 0.22f * a));
    fill_rect(r_, {neck.x + neck.w - line, neck.y, line, neck.h}, rgb(kCream, 0.22f * a));
    stroke_rect(r_, base, line, rgb(kCream, 0.22f * a));
  }
  for (int i = 0; i < n; ++i) {
    const ScreenInfo &s = list[static_cast<size_t>(i)];
    const SDL_FRect &o = outer[static_cast<size_t>(i)];
    const bool on = i == here;
    if (on) fill_glow(r_, o.x + o.w / 2, o.y + o.h / 2, std::max(o.w, o.h) * 0.8f, rgb(kTealLight, 0.20f * a));
    fill_rect(r_, {o.x + 8 * u, o.y + 14 * u, o.w, o.h}, rgb(0x000000, 0.35f * a));
    fill_rect(r_, o, rgb(kPlate, 0.97f * a));
    const SDL_FRect face{o.x + bz, o.y + bz, std::max(1.0f, o.w - 2 * bz), std::max(1.0f, o.h - 2 * bz)};
    if (on) {
      // The one the game is on, on the grey-teal band that carries the selected item, the crimson rule at its foot.
      fill_gradient_v(r_, face, rgb(kTealLight, 0.96f * a), rgb(kTealDark, 0.96f * a));
      fill_rect(r_, {face.x, face.y, face.w, line}, rgb(kTealRule, 0.6f * a));
      const float rule = std::round(5 * u);
      fill_rect(r_, {face.x, face.y + face.h - rule, face.w, rule}, rgb(kCrimson, a));
      stroke_rect(r_, o, std::max(1.0f, std::round(2.5f * u)), rgb(kGold, 0.95f * a));
    } else {
      fill_gradient_v(r_, face, rgb(kNavy, 0.96f * a), rgb(kDeepNavy, 0.96f * a));
      stroke_rect(r_, o, line, rgb(kCream, 0.22f * a));
    }
    hits_.push_back({o, 10, i});

    // Its words, from the top: the number, the name, the size; at the foot (`tags`), an upright one's note and where
    // the game is. Smaller on a small screen; what has no room is left out, the size first, the name last.
    const float f = std::clamp(std::min(face.w / (280 * u), face.h / (190 * u)), 0.74f, 1.0f);
    const float pad = std::round(std::clamp(std::min(face.w, face.h) * 0.08f, 8 * u, 22 * u));
    const float room_w = face.w - 2 * pad;
    const int nk = f >= 0.85f ? 3 : 2;
    const std::string num = std::to_string(i + 1);
    const float num_h = type_depth(Face::kNumerals, nk) > 0 ? type_depth(Face::kNumerals, nk) : 40 * u * f;
    const float name_px = std::round(26 * u * f), size_px = std::round(21 * u * f), tag_px = std::round(20 * u * f);
    const float tag_pad = std::round(8 * u * f);
    const std::string name = elide_end(text_, s.name.empty() ? std::string(tr(S::kScreenUnnamed)) : s.name,
                                       Weight::kBold, name_px, room_w);
    const std::string size = std::to_string(s.pixel_w()) + " x " + std::to_string(s.pixel_h());
    std::vector<std::string> up_lines, here_lines;
    if (tags && stands_upright(s)) {
      // On one line where it fits; else broken after its colon ("Upright:" over "suits these games"), each part
      // wrapped only if it must be.
      const std::string note = tr(S::kScreensUpright);
      const float room = room_w - 2 * tag_pad;
      size_t cut = std::string::npos, skip = 0;
      if (const size_t c = note.find("\xEF\xBC\x9A"); c != std::string::npos) cut = c + 3;  // a full-width colon
      else if (const size_t c2 = note.find(": "); c2 != std::string::npos) cut = c2 + 1, skip = 1;
      if (text_.width(note, Weight::kBold, tag_px) <= room || cut == std::string::npos) {
        up_lines = text_.wrap(note, Weight::kBold, tag_px, room);
      } else {
        for (const std::string &part : {note.substr(0, cut), note.substr(cut + skip)})
          for (const std::string &l : text_.wrap(part, Weight::kBold, tag_px, room)) up_lines.push_back(l);
      }
    }
    if (tags && on) here_lines = text_.wrap(tr(S::kScreensHere), Weight::kBold, tag_px, room_w - 2 * tag_pad);
    auto tag_h = [&](const std::vector<std::string> &l) {
      return tag(r_, text_, l, 0, 0, tag_px, tag_pad, {}, {}, false).y;
    };
    bool show_name = true, show_size = true, show_up = !up_lines.empty();
    auto total = [&] {
      float h = num_h;
      if (show_name) h += 10 * u * f + name_px * 1.25f;
      if (show_size) h += 4 * u * f + size_px * 1.25f;
      if (show_up) h += 10 * u * f + tag_h(up_lines);
      if (!here_lines.empty()) h += 10 * u * f + tag_h(here_lines);
      return h;
    };
    if (total() > face.h - 2 * pad) show_size = false;
    if (total() > face.h - 2 * pad) show_up = false;
    if (total() > face.h - 2 * pad) show_name = false;
    const SDL_FColor ink = on ? SDL_FColor{1, 1, 1, a} : rgb(kCream, 0.92f * a);
    float y = face.y + pad;
    type_mid(num, face.x + pad, std::round(y + num_h / 2), Face::kNumerals, nk, Weight::kBold, 40 * u * f,
             on ? SDL_FColor{1, 1, 1, a} : rgb(kGold, a));
    y += num_h;
    if (show_name) {
      y += 10 * u * f;
      text_mid(text_, name, face.x + pad, std::round(y + name_px * 0.625f), Weight::kBold, name_px, ink);
      y += name_px * 1.25f;
    }
    if (show_size) {
      y += 4 * u * f;
      text_mid(text_, size, face.x + pad, std::round(y + size_px * 0.625f), Weight::kRegular, size_px,
               on ? rgb(kCream, 0.95f * a) : rgb(kCream, 0.7f * a));
    }
    float foot = face.y + face.h - pad;
    if (!here_lines.empty()) {
      foot -= tag_h(here_lines);
      tag(r_, text_, here_lines, face.x + pad, foot, tag_px, tag_pad, rgb(kCrimson, a), SDL_FColor{1, 1, 1, a});
      foot -= 10 * u * f;
    }
    if (show_up) {
      foot -= tag_h(up_lines);
      tag(r_, text_, up_lines, face.x + pad, foot, tag_px, tag_pad, rgb(kDeepNavy, 0.9f * a), rgb(kGold, a));
    }
  }
  return oy + bh * k + stand_h;
}

float Ui::draw_screen_rows(const UiState &st, float x, float y, float w, float row_h, float a) {
  const std::vector<ScreenInfo> &list = st.screens;
  const float u = s_;
  const int here = screen_here();
  const float tag_px = std::round(22 * u), tag_pad = std::round(10 * u);
  for (size_t i = 0; i < list.size(); ++i) {
    const ScreenInfo &s = list[i];
    const bool on = static_cast<int>(i) == here;
    const float top = y + row_h * static_cast<float>(i), cy = std::round(top + row_h / 2);
    if (on) {
      // On the band, as the selected entry of every list: from the screen's edge, the crimson mark at its end.
      fill_gradient_v(r_, {0, top + 5 * u, x + w, row_h - 10 * u}, rgb(kTealLight, 0.95f * a),
                      rgb(kTealDark, 0.95f * a));
      fill_rect(r_, {x + w - 4 * u, top + 5 * u, 4 * u, row_h - 10 * u}, rgb(kCrimson, a));
    } else if (i) {
      fill_rect(r_, {x + 30 * u, top, w - 60 * u, 1}, rgb(kCream, 0.08f * a));
    }
    type_mid(std::to_string(i + 1), x + 24 * u, cy, Face::kNumerals, 3, Weight::kBold, 40 * u,
             on ? SDL_FColor{1, 1, 1, a} : rgb(kGold, a));
    // The notes at the right: upright, then where the game is.
    std::vector<std::pair<std::string, bool>> notes;  // words, where the game is (else upright)
    if (stands_upright(s)) notes.push_back({tr(S::kScreensUpright), false});
    if (on) notes.push_back({tr(S::kScreensHere), true});
    float tx = x + w - 24 * u;
    for (auto it = notes.rbegin(); it != notes.rend(); ++it) {
      const SDL_FPoint size = tag(r_, text_, {it->first}, 0, 0, tag_px, tag_pad, {}, {}, false);
      tx -= size.x;
      tag(r_, text_, {it->first}, tx, std::round(cy - size.y / 2), tag_px, tag_pad,
          it->second ? rgb(kCrimson, a) : rgb(kDeepNavy, 0.9f * a), it->second ? SDL_FColor{1, 1, 1, a} : rgb(kGold, a));
      tx -= 14 * u;
    }
    const float nx = x + 100 * u, room = tx - 26 * u - nx;
    const std::string name = s.name.empty() ? std::string(tr(S::kScreenUnnamed)) : s.name;
    text_mid(text_, elide_end(text_, name, Weight::kBold, 30 * u, room), nx, cy - 15 * u, Weight::kBold, 30 * u,
             on ? SDL_FColor{1, 1, 1, a} : rgb(kCream, 0.92f * a));
    text_mid(text_, std::to_string(s.pixel_w()) + " x " + std::to_string(s.pixel_h()), nx, cy + 20 * u,
             Weight::kRegular, 22 * u, on ? rgb(kCream, 0.95f * a) : rgb(kCream, 0.7f * a));
    hits_.push_back({{x, top, w, row_h}, 10, static_cast<int>(i)});
  }
  return y + row_h * static_cast<float>(list.size());
}

void Ui::draw_screen_choice(const UiState &st) {
  // As Settings opens it: the page over the menu's ground, its title as the settings pages' is, the desk under it.
  const float u = s_, W = static_cast<float>(W_), H = static_cast<float>(H_);
  if (covers_game())
    draw_frozen_game(st, 1.0f), fill_rect(r_, {0, 0, W, H}, rgb(kDeepNavy, 0.35f));
  else
    draw_backdrop(tall_ ? 0.18f : 0.42f);
  const float left = edge(), cw = W - 2 * left, e = ease(t() / 0.5f);
  draw_header(tr(S::kScreensTitle), 170 * u);
  float y = std::round(240 * u);
  for (const std::string &l :
       text_.wrap(format(tr(S::kScreensLead), {std::to_string(st.screens.size())}), Weight::kRegular, 26 * u, cw)) {
    text_.draw(l, left, y + 26 * u, Weight::kRegular, 26 * u, rgb(kCream, 0.86f * e));
    y += 40 * u;
  }
  const std::string chosen =
      format(tr(S::kScreensChosen), {set_.screen.automatic ? std::string(tr(S::kScreenAuto)) : screen_value(cw)});
  text_.draw(elide_end(text_, chosen, Weight::kBold, 24 * u, cw), left, y + 34 * u, Weight::kBold, 24 * u,
             rgb(kGold, e));
  y += 80 * u;
  const float bottom = H - (tall_ ? 190 : 150) * u;
  screens_drawn_ = draw_screens(st, {left, y, cw, bottom - y}, e);
  draw_keys({{cap(Nav::kLeft), tr(S::kScreensChoose)},
             {cap(Nav::kAlt), tr(S::kScreenAuto)},
             {cap(Nav::kBack), tr(S::kBack)}});
}

}  // namespace rg
