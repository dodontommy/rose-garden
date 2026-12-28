// The museum's page (ui.h, Page::kMuseum), from the title menu: the game's own art and music as the museum's engine
// made them from the player's set (museum.h; the program's side in app_museum.cpp). Two rooms, as two tabs:
//
// Pictures: one picture large, at a whole-number scale (as large as its room allows, up to eight times; Up and Down
//   zoom it by whole numbers, as far as the screen holds it), animated where the game animates it, on a stage of its
//   own; a strip of the others under it, turned through with Left and Right. What it is (its kind, its title as the
//   engine gives it, its size and frames) stands at the left. The interface goes out of the way after a few seconds
//   without input (or at once with Confirm) and comes back with any input.
// Music: the list of every sound, music then effects then voices, each kind under a heading; beside it what plays now,
//   how far it is, its level, loop or once, and the master volume. The piece goes on while the pictures are looked at.
//
// On the first visit the catalogue is made on the player's PC: the pictures' stage says how far it is, and the music
// room opens as soon as the sounds are read.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <optional>

#include "ink_log.h"
#include "replay.h"
#include "ui.h"
#include "ui_parts.h"

namespace rg {

using namespace palette;
using namespace ui_parts;

namespace {

constexpr float kHideAfter = 3.5f;  // seconds without input before the interface over the pictures goes
constexpr float kHideAfterOver = 1.0f;  // the same, with the picture zoomed past its stage (the interface over it)
constexpr float kFade = 0.6f;
constexpr double kBoardRate = 60.024;  // an animation's frames are the board's (App::kFrameRate)

// The mouse's targets on this page.
constexpr int kHitShelf = MuseumView::kHitShelf, kHitTab = MuseumView::kHitTab, kHitThumb = MuseumView::kHitThumb, kHitRow = MuseumView::kHitRow,
              kHitVolume = MuseumView::kHitVolume, kHitMode = MuseumView::kHitMode, kHitStage = MuseumView::kHitStage,
              kHitListen = MuseumView::kHitListen;

S picture_kind(int k) {
  switch (k) {
    case 0: return S::kMuseumCharacter;
    case 1: return S::kMuseumBoss;
    case 2: return S::kMuseumEnemy;
    case 3: return S::kMuseumShip;
    default: return S::kMuseumBackground;
  }
}
S sound_kind(int k) { return k == 0 ? S::kMuseumMusic : k == 1 ? S::kMuseumEffect : S::kMuseumVoice; }
S sound_heading(int k) { return k == 0 ? S::kMuseumMusic : k == 1 ? S::kMuseumEffects : S::kMuseumVoices; }

std::string clock_of(uint64_t samples) { return shown_length(static_cast<double>(samples) / MuseumView::kRate); }

std::string three_digits(int n) {
  char b[16];
  std::snprintf(b, sizeof b, "%03d", n);
  return b;
}

// Three bars rising and falling: a piece playing.
void playing_mark(SDL_Renderer *r, float x, float cy, float u, float now, SDL_FColor c) {
  for (int i = 0; i < 3; ++i) {
    const float h = (5 + 9 * (0.5f + 0.5f * std::sin(now * (7.0f + 2.3f * static_cast<float>(i)) + static_cast<float>(i) * 1.7f))) * u;
    fill_rect(r, {std::round(x + static_cast<float>(i) * 7 * u), std::round(cy + 8 * u - h), std::round(4 * u), std::round(h)}, c);
  }
}

}  // namespace

bool Ui::hit_rect(int kind, int index, SDL_FRect &out) const {
  for (const Hit &h : hits_)
    if (h.kind == kind && (index < 0 || h.index == index)) {
      out = h.r;
      return true;
    }
  return false;
}

float Ui::museum_chrome() const {
  if (museum_room_ != 0 || !st_ || !st_->museum) return 1;
  const MuseumView &m = *st_->museum;
  if (!m.pictures_ready || m.pictures.empty()) return 1;
  return 1 - clamp01((now_ - museum_wake_t_ - (museum_over_ ? kHideAfterOver : kHideAfter)) / kFade);
}

void Ui::set_museum_room(int room) {
  room = std::clamp(room, 0, 1);
  museum_wake();
  museum_hidden_ = false;
  if (room == museum_room_) return;
  museum_room_ = room;
  page_t0_ = now_ - 0.3f;  // the header stays; the room comes in
}

std::vector<int> Ui::museum_rows(const MuseumView &v) const {
  std::vector<int> rows;
  rows.reserve(v.sounds.size() + 3);
  for (size_t i = 0; i < v.sounds.size(); ++i) {
    if (i == 0 || v.sounds[i].kind != v.sounds[i - 1].kind) rows.push_back(-1 - v.sounds[i].kind);
    rows.push_back(static_cast<int>(i));
  }
  return rows;
}

void Ui::museum_select_sound(int i) {
  const int n = st_ && st_->museum ? static_cast<int>(st_->museum->sounds.size()) : 0;
  if (n == 0) return;
  i = std::clamp(i, 0, n - 1);
  if (i == museum_sound_) return;
  museum_sound_ = i;
  play(UiSound::kMove, 1.0f + 0.02f * static_cast<float>(i % 12));
}

void Ui::museum_nav(Nav n) {
  static const MuseumView none;
  const MuseumView &m = st_ && st_->museum ? *st_->museum : none;
  if (n == Nav::kPrevTab || n == Nav::kNextTab) {
    set_collection_tab(museum_room_ + (n == Nav::kNextTab ? 1 : -1));
    play(UiSound::kPage);
    return;
  }
  if (n == Nav::kAlt) {
    shelf_next();
    return;
  }
  if (museum_room_ == 0) {
    const int count = static_cast<int>(m.pictures.size());
    const int sel = count ? std::clamp(selection(Page::kMuseum), 0, count - 1) : 0;
    switch (n) {
      case Nav::kLeft:
      case Nav::kRight: {
        if (count < 2) break;
        const int d = n == Nav::kLeft ? -1 : 1, i = (sel + d + count) % count;
        sel_[Page::kMuseum] = i;
        museum_zoom_ = 0;
        museum_turn_dir_ = d;
        museum_turned_t_ = now_;
        play(UiSound::kMove, 1.0f + 0.02f * static_cast<float>(i % 12));
        break;
      }
      case Nav::kUp:
      case Nav::kDown: {
        if (!count) break;
        const int z = museum_zoom_ ? museum_zoom_ : museum_shown_.zoom;
        const int to = std::clamp(z + (n == Nav::kUp ? 1 : -1), 1, std::max(1, museum_shown_.zoom_max));
        if (to == z) {
          play(UiSound::kLocked);
          break;
        }
        museum_zoom_ = to;
        play(UiSound::kAdjust, 0.8f + 0.05f * static_cast<float>(std::min(to, 12)));
        break;
      }
      case Nav::kConfirm:
        if (!count) {
          // While the pictures are made: Confirm goes to the music, once it is there.
          if (m.sounds_ready) {
            set_museum_room(1);
            play(UiSound::kPage);
          }
          return;
        }
        // Shown: put away. Away (put away, or gone by itself after a while): back.
        museum_hidden_ = museum_chrome() >= 1;
        if (museum_hidden_)
          museum_wake_t_ = now_ - (museum_over_ ? kHideAfterOver : kHideAfter);  // it fades from now
        else
          museum_wake();
        play(UiSound::kPage, museum_hidden_ ? 0.9f : 1.1f);
        return;
      default: break;
    }
    if (!museum_hidden_) museum_wake();
    return;
  }
  // The music.
  const int count = static_cast<int>(m.sounds.size());
  museum_sound_ = count ? std::clamp(museum_sound_, 0, count - 1) : 0;
  switch (n) {
    case Nav::kUp: museum_select_sound(museum_sound_ - 1); break;
    case Nav::kDown: museum_select_sound(museum_sound_ + 1); break;
    case Nav::kLeft:
    case Nav::kRight: set_slider(kIdVolume, set_.master_volume + (n == Nav::kLeft ? -5 : 5)); break;
    case Nav::kConfirm:
      if (!count) break;
      if (m.playing == museum_sound_) {
        actions.push_back(Action::kMuseumStop);
        play(UiSound::kBack);
      } else {
        action_index = museum_sound_;
        actions.push_back(Action::kMuseumPlay);
      }
      break;
    case Nav::kAdd:
      actions.push_back(Action::kMuseumLoop);
      play(UiSound::kAdjust);
      break;
    default: break;
  }
  museum_wake();
}

void Ui::museum_mouse(int kind, int index, float x, const SDL_FRect &r) {
  // A click on the picture is Confirm: it puts the interface away, or brings it back, as it stands before the click.
  if (kind != kHitStage) museum_wake();
  switch (kind) {
    case kHitTab:
      if (index != museum_room_) {
        set_collection_tab(index);
        play(UiSound::kPage);
      }
      return;
    case kHitShelf: shelf_next(); return;
    case kHitThumb: {
      const int sel = selection(Page::kMuseum);
      if (index == sel) return;
      museum_turn_dir_ = index > sel ? 1 : -1;
      museum_turned_t_ = now_;
      museum_zoom_ = 0;
      sel_[Page::kMuseum] = index;
      play(UiSound::kMove);
      return;
    }
    case kHitStage: museum_nav(Nav::kConfirm); return;
    case kHitListen: museum_nav(Nav::kConfirm); return;
    case kHitRow:
      museum_sound_ = index;
      museum_nav(Nav::kConfirm);
      return;
    case kHitVolume: {
      const int v = static_cast<int>(std::lround(clamp01((x - r.x) / std::max(1.0f, r.w)) * 20)) * 5;
      set_slider(kIdVolume, v);
      return;
    }
    case kHitMode: {
      const bool loop = st_ && st_->museum && st_->museum->loop;
      if ((index == 0) != loop) {
        actions.push_back(Action::kMuseumLoop);
        play(UiSound::kAdjust);
      }
      return;
    }
    default: return;
  }
}

float Ui::museum_tabs(float x, float cy, float a) {
  const float u = s_, px = 30 * u;
  const std::string lb = cap(Nav::kPrevTab), rb = cap(Nav::kNextTab);
  const S names[3] = {S::kMuseumPictures, S::kMuseumMusic, S::kRecords};
  float tx = x;  // the first tab; the keys and the tabs where draw_tabs has them, so that nothing moves from tab to tab
  {
    const float kw = type_width(lb, Face::kSmall, 3, Weight::kBold, 20 * u);
    type_mid(lb, tx, cy, Face::kSmall, 3, Weight::kBold, 20 * u, rgb(kGold, 0.9f * a));
    hits_.push_back({{tx - 8 * u, cy - 20 * u, kw + 16 * u, 40 * u}, 4, static_cast<int>(Nav::kPrevTab)});
    tx += kw + 36 * u;
  }
  const float x0 = tx;
  for (int i = 0; i < 3; ++i) {
    const std::string name = tr(names[i]);
    const bool on = i == museum_room_;
    const float tw = type_width(name, Face::kLarge, 2, on ? Weight::kBold : Weight::kRegular, px);
    if (on) {
      const float half = std::max(28 * u, std::ceil(type_depth(Face::kLarge, 2) / 2 + 3 * u));
      fill_gradient_v(r_, {tx - 18 * u, cy - half, tw + 36 * u, 2 * half + 2 * u}, rgb(kTealLight, 0.95f * a),
                      rgb(kTealDark, 0.95f * a));
      fill_rect(r_, {tx - 18 * u, cy + half + 2 * u - 3 * u, tw + 36 * u, 3 * u}, rgb(kCrimson, a));
    }
    type_mid(name, tx, cy, Face::kLarge, 2, on ? Weight::kBold : Weight::kRegular, px,
             on ? SDL_FColor{1, 1, 1, a} : rgb(kCream, 0.62f * a));
    if (a > 0.05f) hits_.push_back({{tx - 18 * u, cy - 28 * u, tw + 36 * u, 58 * u}, kHitTab, i});
    tx += tw + 62 * u;
  }
  const float kw = type_width(rb, Face::kSmall, 3, Weight::kBold, 20 * u);
  type_mid(rb, tx - 26 * u, cy, Face::kSmall, 3, Weight::kBold, 20 * u, rgb(kGold, 0.9f * a));
  hits_.push_back({{tx - 34 * u, cy - 20 * u, kw + 16 * u, 40 * u}, 4, static_cast<int>(Nav::kNextTab)});
  draw_shelf(a);
  // A short rule under them, from the first.
  fill_rect(r_, {x0 - 18 * u, std::round(cy + 40 * u), tx - x0 - 26 * u, 1}, rgb(kCream, 0.18f * a));
  return tx - 26 * u + kw;
}

// ---- The Collection: the rooms and the Records page as tabs, and whose they are ----

void Ui::set_collection_tab(int t) {
  t = ((t % 3) + 3) % 3;
  if (t == collection_tab()) return;
  if (t == 2) {
    stack_.back() = Page::kRecords;
    page_t0_ = now_ - 0.3f;
    armed_ = Armed::kNone;
    return;
  }
  if (page() == Page::kRecords) {
    stack_.back() = Page::kMuseum;
    museum_zoom_ = 0;
    actions.push_back(Action::kMuseumOpen);
    page_t0_ = now_ - 0.3f;
  }
  museum_wake();
  museum_hidden_ = false;
  set_museum_room(t);
}

std::vector<const GameDesc *> Ui::shelf_games() const {
  std::vector<const GameDesc *> out;
  for (const GameDesc &g : games()) {
    const auto kept = set_.rom_set.find(g.id);
    if ((st_ && st_->game == &g) || (g.playable && kept != set_.rom_set.end() && !kept->second.empty())) out.push_back(&g);
  }
  return out;
}

void Ui::shelf_next() {
  const std::vector<const GameDesc *> list = shelf_games();
  const auto at = std::find(list.begin(), list.end(), shelf_game());
  if (list.size() < 2 || at == list.end()) {
    play(UiSound::kLocked);
    return;
  }
  shelf_ = at + 1 == list.end() ? list.front() : *(at + 1);
  sel_[Page::kMuseum] = sel_[Page::kRecords] = 0;
  sel_anim_.erase(Page::kRecords);
  records_scroll_ = 0;
  museum_sound_ = 0;
  museum_zoom_ = 0;
  museum_scroll_ = museum_strip_ = 0;
  museum_hidden_ = false;
  museum_wake();
  page_t0_ = now_ - 0.3f;
  play(UiSound::kPage);
  if (page() == Page::kMuseum) actions.push_back(Action::kMuseumOpen);
}

void Ui::draw_shelf(float a) {
  const std::vector<const GameDesc *> list = shelf_games();
  if (list.size() < 2) return;
  const float u = s_, cy = std::round(85 * u), px = 20 * u, gap = 36 * u;
  auto name = [](const GameDesc *g) { return upper(japanese() ? g->title_ja : g->title_en); };
  auto width = [&](const std::string &s) { return type_width(s, Face::kSmall, 2, Weight::kBold, px); };
  const std::string key = cap(Nav::kAlt);
  // Every game's name, the one shown bright over a red rule; the shown one alone where they do not all fit.
  std::vector<const GameDesc *> shown = list;
  const float room = static_cast<float>(W_) - 2 * edge() - 330 * u;
  auto total = [&] {
    float w = width(key) + 28 * u - gap;
    for (const GameDesc *g : shown) w += width(name(g)) + gap;
    return w;
  };
  if (total() > room) shown = {shelf_game()};
  const float w = total(), x0 = static_cast<float>(W_) - edge() - w;
  float x = type_mid(key, x0, cy, Face::kSmall, 2, Weight::kBold, px, rgb(kGold, 0.95f * a)) + 28 * u;
  for (const GameDesc *g : shown) {
    const bool on = g == shelf_game();
    const float x1 = type_mid(name(g), x, cy, Face::kSmall, 2, Weight::kBold, px, rgb(kCream, (on ? 1.0f : 0.55f) * a));
    if (on) fill_rect(r_, {x, std::round(cy + 20 * u), x1 - x, std::round(3 * u)}, rgb(kCrimson, a));
    x = x1 + gap;
  }
  if (a > 0.05f) hits_.push_back({{x0 - 10 * u, cy - 24 * u, w + 20 * u, 50 * u}, kHitShelf, 0});
}

void Ui::draw_museum(const UiState &st) {
  static const MuseumView none;
  const MuseumView &m = st.museum ? *st.museum : none;
  if (museum_room_ == 0)
    draw_museum_pictures(m);
  else
    draw_museum_music(m);
}

void Ui::draw_museum_pictures(const MuseumView &v) {
  const float u = s_, W = static_cast<float>(W_), H = static_cast<float>(H_), left = edge();
  const float e = ease((t() - 0.05f) / 0.45f);
  // Until its pictures are there, nothing counts towards the interface's going: it stands when they come.
  if (!v.pictures_ready) museum_wake();
  const float c = museum_chrome();
  museum_shown_ = MuseumShown{};
  museum_shown_.chrome = c;
  // The art behind, dimmed deep, so the picture stands on its own; darker still while the interface is away.
  draw_backdrop(0.5f);
  fill_rect(r_, {0, 0, W, H}, rgb(kShade, 0.35f + 0.35f * (1 - c)));
  // Wide: a veil where the words stand, under everything else (the picture keeps its own colours wherever it reaches).
  if (!tall_) fill_gradient_h(r_, {0, 0, left + 640 * u, H}, rgb(kNight, 0.55f * c), rgb(kNight, 0));

  // Where everything goes. Wide: the words in a column at the left, the stage at the right, the strip along the foot.
  // Upright: the stage under the header, the words under it, the strip over the keys.
  const float strip_h = std::round(96 * u);
  const float strip_y = std::round(tall_ ? H - 216 * u - strip_h : H - 108 * u - strip_h);
  SDL_FRect stage = tall_ ? SDL_FRect{left, std::round(300 * u), W - 2 * left, 0}
                          : SDL_FRect{std::round(left + 560 * u), std::round(64 * u), 0, 0};
  stage.w = tall_ ? W - 2 * left : W - stage.x - std::round(64 * u);
  stage.h = (tall_ ? strip_y - 380 * u : strip_y - 30 * u) - stage.y;
  if (!tall_) {
    // Clear of the tabs and of the games' names: right of the tabs and under the names, or under both across the whole
    // width, whichever shows the picture larger.
    const float foot = stage.y + stage.h;
    const SDL_FRect beside{std::round(left + 780 * u), std::round(124 * u), stage.x + stage.w - std::round(left + 780 * u),
                           foot - std::round(124 * u)};
    const SDL_FRect under{stage.x, std::round(300 * u), stage.w, foot - std::round(300 * u)};
    const int i = std::clamp(selection(Page::kMuseum), 0, std::max(0, static_cast<int>(v.pictures.size()) - 1));
    auto scale = [&](const SDL_FRect &r) {
      if (v.pictures.empty()) return 0.0f;
      const MuseumView::Picture &p = v.pictures[static_cast<size_t>(i)];
      return std::floor(std::min(r.w / static_cast<float>(p.w), r.h / static_cast<float>(p.h)));
    };
    stage = scale(under) >= scale(beside) ? under : beside;
  }
  const float info_y = tall_ ? stage.y + stage.h + 34 * u : std::round(330 * u);
  const float info_w = tall_ ? W - 2 * left : 520 * u;

  const int count = static_cast<int>(v.pictures.size());
  const int sel = count ? std::clamp(selection(Page::kMuseum), 0, count - 1) : 0;
  if (count) sel_[Page::kMuseum] = sel;

  // The picture.
  if (count && v.pictures_ready) {
    const MuseumView::Picture &p = v.pictures[static_cast<size_t>(sel)];
    const int fit = std::max(1, static_cast<int>(std::floor(std::min(stage.w / static_cast<float>(p.w),
                                                                      stage.h / static_cast<float>(p.h)))));
    const int most = std::max(fit, static_cast<int>(std::floor(std::min(W / static_cast<float>(p.w), H / static_cast<float>(p.h)))));
    const int cap = std::max(1, static_cast<int>(std::lround(8 * u)));
    const int k = museum_zoom_ ? std::clamp(museum_zoom_, 1, most) : std::min(fit, cap);
    const float dw = static_cast<float>(p.w * k), dh = static_cast<float>(p.h * k);
    // Turned: the new one slides a little in from the side it came from as it appears.
    const float te = ease(clamp01((now_ - museum_turned_t_) / 0.28f));
    const float slide = std::round((1 - te) * 36 * u * static_cast<float>(museum_turn_dir_));
    // On its stage; zoomed past it, in the middle of the screen (the most zoom is what the screen holds whole).
    // With the interface gone it moves to the middle of the screen, as the interface fades.
    const float alone = ease(1 - c);
    const float cx = (dw <= stage.w ? stage.x + (stage.w - dw) / 2 : (W - dw) / 2) * (1 - alone) + (W - dw) / 2 * alone;
    const float cy = (dh <= stage.h ? stage.y + (stage.h - dh) / 2 : (H - dh) / 2) * (1 - alone) + (H - dh) / 2 * alone;
    const SDL_FRect dst{std::round(cx + slide), std::round(cy), dw, dh};
    // Behind it a soft light in the game's violet, and a floor of shadow: depth, not ornament.
    fill_glow(r_, dst.x + dw / 2, dst.y + dh / 2, std::max(dw, dh) * 0.75f + 80 * u, rgb(kViolet, 0.20f * e));
    fill_glow(r_, dst.x + dw / 2, dst.y + dh + 10 * u, dw * 0.45f + 40 * u, rgb(0x000000, 0.35f * e));
    if (p.kind == 4) {  // a background is a picture with edges: in a mat with a thin rule
      const float mm = std::round(10 * u);
      fill_rect(r_, {dst.x - mm, dst.y - mm, dw + 2 * mm, dh + 2 * mm}, rgb(kDeepNavy, 0.9f * e * te));
      stroke_rect(r_, {dst.x - mm, dst.y - mm, dw + 2 * mm, dh + 2 * mm}, std::max(1.0f, std::round(1.5f * u)),
                  rgb(kCream, 0.3f * e * te));
    }
    int frame = 0;
    if (p.frames.size() > 1 && p.ticks > 0)
      frame = static_cast<int>(static_cast<int64_t>(std::floor(static_cast<double>(now_) * kBoardRate / p.ticks)) %
                               static_cast<int64_t>(p.frames.size()));
    SDL_Texture *tex = p.frames[static_cast<size_t>(frame)];
    SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_NEAREST);
    SDL_SetTextureAlphaModFloat(tex, e * te);
    SDL_RenderTexture(r_, tex, nullptr, &dst);
    SDL_SetTextureAlphaModFloat(tex, 1);
    hits_.push_back({stage, kHitStage, 0});
    museum_shown_.picture = sel;
    museum_shown_.frame = frame;
    museum_shown_.zoom = k;
    museum_shown_.zoom_max = most;
    museum_shown_.rect = dst;
    museum_over_ = dw > stage.w + 0.5f || dh > stage.h + 0.5f;
  } else {
    museum_over_ = false;
  }

  // What is not a picture: being made, failed, none.
  if (!v.pictures_ready || count == 0) {
    const float pw = std::min(stage.w - 40 * u, 900 * u);
    const SDL_FRect panel{std::round(stage.x + (stage.w - pw) / 2), std::round(stage.y + stage.h * 0.22f), pw, 0};
    std::vector<std::string> body;
    std::string head;
    bool bar = false;
    if (!v.has) {
      head = tr(S::kMuseumNone);
    } else if (v.failed) {
      head = tr(S::kMuseumFailed);
    } else if (v.making || (v.pictures_ready && count == 0)) {
      head = v.pictures_ready ? tr(S::kMuseumFailed) : tr(S::kMuseumMaking);
      bar = !v.pictures_ready;
      if (bar) body = text_.wrap(tr(S::kMuseumMakingNote), Weight::kRegular, 24 * u, pw - 120 * u);
    }
    if (!head.empty()) {
      const std::vector<std::string> head_lines = text_.wrap(head, Weight::kBold, 34 * u, pw - 120 * u);
      const float ph = std::round(60 * u + static_cast<float>(head_lines.size()) * 50 * u +
                                  static_cast<float>(body.size()) * 36 * u + (bar ? 190 * u : 30 * u));
      const SDL_FRect box{panel.x, panel.y + (1 - e) * 30 * u, pw, ph};
      fill_rect(r_, box, rgb(kDeepNavy, 0.9f * e));
      fill_rect(r_, {box.x, box.y, std::round(6 * u), ph}, rgb(kCrimson, e));
      const InkLog::Region in_box(ink_log(), "the museum's panel", box);
      float y = box.y + 70 * u;
      for (const std::string &l : head_lines) {
        text_.draw(l, box.x + 60 * u, y, Weight::kBold, 34 * u, rgb(kCream, e));
        y += 50 * u;
      }
      for (const std::string &l : body) {
        text_.draw(l, box.x + 60 * u, y, Weight::kRegular, 24 * u, rgb(kCream, 0.78f * e));
        y += 36 * u;
      }
      if (bar) {
        // How far: a gold bar and the share in the game's numerals.
        const float bw = pw - 120 * u, by = std::round(y + 30 * u);
        fill_rect(r_, {box.x + 60 * u, by, bw, std::round(8 * u)}, rgb(kCream, 0.15f * e));
        fill_rect(r_, {box.x + 60 * u, by, std::round(bw * clamp01(v.progress)), std::round(8 * u)}, rgb(kGold, e));
        const std::string pct = std::to_string(static_cast<int>(std::floor(clamp01(v.progress) * 100))) + "%";
        type_mid(pct, box.x + 60 * u, by + 52 * u, Face::kNumerals, 2, Weight::kBold, 26 * u, SDL_FColor{1, 1, 1, e});
        // What is ready meanwhile: the music, once its sounds are read.
        const float ly = by + 110 * u;
        if (v.sounds_ready) {
          fill_circle(r_, box.x + 67 * u, ly, 6 * u, rgb(kGold, e));
          float x = text_mid(text_, tr(S::kMuseumMusicReady), box.x + 86 * u, ly, Weight::kRegular, 22 * u,
                             rgb(kCream, 0.9f * e));
          // Its key, as a button.
          const std::string key = cap(Nav::kConfirm), what = tr(S::kMuseumListen);
          x += 26 * u;
          if (x + 200 * u > box.x + pw - 30 * u) x = box.x + 86 * u;  // no room on the line: under it
          const float ky = x == box.x + 86 * u ? ly + 40 * u : ly;
          const float x1 = type_mid(key, x, ky, Face::kSmall, 2, Weight::kBold, 20 * u, rgb(kGold, e));
          const float x2 = type_mid(what, x1 + 12 * u, ky, Face::kSmall, 2, Weight::kRegular, 22 * u, rgb(kCream, e));
          hits_.push_back({{x - 8 * u, ky - 20 * u, x2 - x + 16 * u, 40 * u}, kHitListen, 0});
        } else {
          fill_circle(r_, box.x + 67 * u, ly, 6 * u, rgb(kCream, 0.3f * e));
          text_mid(text_, tr(S::kMuseumMusicWaiting), box.x + 86 * u, ly, Weight::kRegular, 22 * u,
                   rgb(kCream, 0.6f * e));
        }
      }
    }
  }

  // The interface: the header and the rooms, what the picture is, the strip of the others, the keys. It goes when the
  // pictures are looked at alone.
  if (c <= 0.001f) {
    museum_shown_.strip = {};
    return;
  }
  const float a = c;
  {
    // The header, faded with the rest (draw_header eases in with the page).
    const float hy = 170 * u;
    draw_header_name(hy, e * a);
    const std::string title = tr(S::kCollection);
    const int k = fit_scale({title}, Face::kLarge, 4, tall_ ? W - 2 * left : 520 * u);
    type_base(title, left - (1 - e) * 40 * u, hy, Face::kLarge, k, Weight::kDisplay, 74 * u, rgb(kCream, e * a));
    museum_tabs(tall_ ? left : std::round(140 * u) - 36 * u - type_width(cap(Nav::kPrevTab), Face::kSmall, 3, Weight::kBold, 20 * u), std::round(250 * u), e * a);
  }
  if (count && v.pictures_ready) {
    const MuseumView::Picture &p = v.pictures[static_cast<size_t>(sel)];
    const SDL_FRect info{left, info_y, info_w, 0};
    const InkLog::Region in_info(ink_log(), "the picture's words", {left - 10 * u, info_y - 30 * u, info_w + 20 * u, 420 * u});
    float y = info_y;
    // Its kind, small, in gold; its number among them.
    {
      const float x = type_mid(upper(tr(picture_kind(p.kind))), left, y, Face::kSmall, 2, Weight::kBold, 18 * u, rgb(kGold, a));
      type_mid(format(tr(S::kMuseumCount), {std::to_string(sel + 1), std::to_string(count)}), x + 24 * u, y, Face::kSmall,
               2, Weight::kBold, 18 * u, rgb(kCream, 0.6f * a));
      y += 40 * u;
    }
    // Its title, as the engine gives it, large.
    {
      int k = 3;
      std::vector<std::string> lines = wrap_type(p.title, Face::kLarge, k, info.w);
      while (k > 2 && lines.size() > 2) lines = wrap_type(p.title, Face::kLarge, --k, info.w);
      if (!game_face(p.title, Face::kLarge)) lines = text_.wrap(p.title, Weight::kDisplay, 44 * u, info.w);
      const float lh = std::max(type_depth(Face::kLarge, k) + 12 * u, 56 * u);
      y += std::round(lh * 0.62f);
      for (const std::string &l : lines) {
        type_base(l, left, y, Face::kLarge, k, Weight::kDisplay, 44 * u, rgb(kCream, a));
        y += lh;
      }
      y -= lh * 0.3f;
      fill_rect(r_, {left, std::round(y), 44 * u, std::max(1.0f, std::round(2 * u))}, rgb(kGold, 0.95f * a));
      y += 40 * u;
    }
    // Its size, its frames, the scale it is shown at.
    {
      const std::string size = format(tr(S::kMuseumSize), {std::to_string(p.w), std::to_string(p.h)});
      const std::string frames = p.frames.size() > 1 ? format(tr(S::kMuseumFrames), {std::to_string(p.frames.size())})
                                                     : std::string(tr(S::kMuseumStill));
      for (const std::string &l : {size, frames}) {
        text_mid(text_, l, left, y, Weight::kRegular, 22 * u, rgb(kCream, 0.78f * a));
        y += 34 * u;
      }
      const float x = text_mid(text_, tr(S::kMuseumZoom), left, y, Weight::kRegular, 22 * u, rgb(kCream, 0.78f * a));
      type_mid("x" + std::to_string(museum_shown_.zoom), x + 14 * u, y, Face::kNumerals, 2, Weight::kBold, 22 * u,
               SDL_FColor{1, 1, 1, a});
      y += 34 * u;
    }
    if (v.partly) {
      y += 10 * u;
      fill_circle(r_, left + 6 * u, y, 6 * u, rgb(kCrimson, a));
      for (const std::string &l : text_.wrap(tr(S::kMuseumPartly), Weight::kRegular, 20 * u, info.w - 24 * u)) {
        text_mid(text_, l, left + 22 * u, y, Weight::kRegular, 20 * u, rgb(kCream, 0.7f * a));
        y += 30 * u;
      }
    }
  }
  // The piece going on while the pictures are looked at: small, low in the words' column (upright, under the strip).
  if (v.playing >= 0 && v.playing < static_cast<int>(v.sounds.size())) {
    const float ny = tall_ ? strip_y + strip_h + 52 * u : strip_y - 50 * u;
    const float room = tall_ ? W - 2 * left : info_w;
    const SDL_FRect box{left - 10 * u, ny - 24 * u, room + 20 * u, 48 * u};
    const InkLog::Region in_note(ink_log(), "the piece playing", box);
    playing_mark(r_, left, ny, u, now_, rgb(kGold, a));
    const float x = type_mid(upper(tr(S::kMuseumNowPlaying)), left + 34 * u, ny, Face::kSmall, 2, Weight::kBold, 17 * u,
                             rgb(kGold, a));
    const std::string title = elide_end(text_, v.sounds[static_cast<size_t>(v.playing)].title, Weight::kRegular, 22 * u,
                                        left + room - x - 20 * u);
    text_mid(text_, title, x + 16 * u, ny, Weight::kRegular, 22 * u, rgb(kCream, 0.9f * a));
  }
  // The strip: every picture small, the one shown on the band; it scrolls to keep that one in view.
  if (count && v.pictures_ready) {
    const float x0 = left, x1 = W - left, box_w = std::round(108 * u), gap = std::round(12 * u);
    const float total = static_cast<float>(count) * (box_w + gap) - gap;
    float want = 0;
    if (total > x1 - x0)
      want = std::clamp(static_cast<float>(sel) * (box_w + gap) + box_w / 2 - (x1 - x0) / 2, 0.0f, total - (x1 - x0));
    const float dt = std::clamp(now_ - last_now_, 0.0f, 0.1f);
    museum_strip_ += (want - museum_strip_) * (1 - std::exp(-dt * 14));
    if (museum_laid_w_ != W_) museum_strip_ = want;  // laid out anew (the screen changed): at its place at once
    const SDL_Rect clip{static_cast<int>(x0), static_cast<int>(strip_y - 8 * u), static_cast<int>(x1 - x0),
                        static_cast<int>(strip_h + 16 * u)};
    museum_shown_.strip = {x0, strip_y, x1 - x0, strip_h};
    SDL_SetRenderClipRect(r_, &clip);
    const float start = total < x1 - x0 ? x0 + (x1 - x0 - total) / 2 : x0 - std::round(museum_strip_);
    for (int i = 0; i < count; ++i) {
      const MuseumView::Picture &p = v.pictures[static_cast<size_t>(i)];
      const SDL_FRect box{std::round(start + static_cast<float>(i) * (box_w + gap)), strip_y, box_w, strip_h};
      if (box.x + box.w < x0 || box.x > x1) continue;
      const bool on = i == sel;
      const float ei = ease((t() - 0.03f * static_cast<float>(i)) / 0.4f);
      if (on) {
        fill_gradient_v(r_, box, rgb(kTealLight, 0.95f * a * ei), rgb(kTealDark, 0.95f * a * ei));
        fill_rect(r_, {box.x, box.y + box.h - 4 * u, box.w, 4 * u}, rgb(kCrimson, a * ei));
      } else {
        fill_rect(r_, box, rgb(kDeepNavy, 0.7f * a * ei));
      }
      // The picture inside at a whole-number scale, or a whole-number part of its size where it is larger (smoothed
      // then, so nothing shimmers).
      const float room_w = box.w - 14 * u, room_h = box.h - 14 * u;
      const float s = std::min(room_w / static_cast<float>(p.w), room_h / static_cast<float>(p.h));
      const float k = s >= 1 ? std::floor(s) : 1.0f / std::ceil(1.0f / s);
      const float tw = std::round(static_cast<float>(p.w) * k), th = std::round(static_cast<float>(p.h) * k);
      SDL_Texture *tex = p.frames.front();
      SDL_SetTextureScaleMode(tex, k < 1 ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST);
      SDL_SetTextureAlphaModFloat(tex, a * ei * (on ? 1.0f : 0.72f));
      const SDL_FRect d{std::round(box.x + (box.w - tw) / 2), std::round(box.y + (box.h - 4 * u - th) / 2), tw, th};
      SDL_RenderTexture(r_, tex, nullptr, &d);
      SDL_SetTextureAlphaModFloat(tex, 1);
      SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_NEAREST);
      hits_.push_back({box, kHitThumb, i});
    }
    SDL_SetRenderClipRect(r_, nullptr);
    museum_laid_w_ = W_;
  }
  // The keys, faded with the rest.
  if (a > 0.05f) {
    std::vector<std::pair<std::string, std::string>> keys;
    if (count && v.pictures_ready) {
      keys = {{cap(Nav::kLeft), tr(S::kMuseumTurn)}, {cap(Nav::kUp), tr(S::kMuseumZoom)},
              {cap(Nav::kConfirm), tr(S::kMuseumHide)}, {cap(Nav::kBack), tr(S::kBack)}};
    } else {
      if (v.sounds_ready) keys.push_back({cap(Nav::kConfirm), tr(S::kMuseumListen)});
      keys.push_back({cap(Nav::kBack), tr(S::kBack)});
    }
    // draw_keys eases in with the page: as the interface fades, its ease is set back to where it stands as faint.
    const float t0 = page_t0_;
    if (a < 1) page_t0_ = now_ - 0.15f - 0.5f * a;
    draw_keys(keys);
    page_t0_ = t0;
  }
}

void Ui::draw_museum_music(const MuseumView &v) {
  const float u = s_, W = static_cast<float>(W_), H = static_cast<float>(H_), left = edge();
  const float e = ease((t() - 0.05f) / 0.45f);
  museum_shown_ = MuseumShown{};
  draw_backdrop_headed(0.22f);
  draw_header(tr(S::kCollection), 170 * u);
  museum_tabs(tall_ ? left : std::round(140 * u) - 36 * u - type_width(cap(Nav::kPrevTab), Face::kSmall, 3, Weight::kBold, 20 * u), std::round(250 * u), e);
  // Confirm on the piece playing stops it (museum_nav); on any other row it plays that one.
  const bool on_playing = v.playing >= 0 && v.playing == museum_sound_;
  const std::vector<std::pair<std::string, std::string>> keys = {{cap(Nav::kUp), tr(S::kMuseumChoose)},
                                                                 {cap(Nav::kConfirm), tr(on_playing ? S::kMuseumStop : S::kMuseumPlay)},
                                                                 {cap(Nav::kLeft), tr(S::kMasterVolume)},
                                                                 {cap(Nav::kAdd), tr(S::kMuseumPlayMode)},
                                                                 {cap(Nav::kBack), tr(S::kBack)}};
  const int count = static_cast<int>(v.sounds.size());
  if (!v.sounds_ready || count == 0) {
    // Nothing to list yet (the sounds being read), or nothing could be read.
    const float pw = std::min(1100 * u, W - 2 * left), py = std::round(340 * u);
    const bool reading = v.has && !v.failed && !(v.pictures_ready && count == 0);
    const std::string head = !v.has ? tr(S::kMuseumNone) : reading ? tr(S::kMuseumMusicWaiting) : tr(S::kMuseumFailed);
    const std::vector<std::string> lines = text_.wrap(head, Weight::kBold, 34 * u, pw - 120 * u);
    const float ph = std::round(80 * u + static_cast<float>(lines.size()) * 50 * u + (reading ? 60 * u : 0));
    const SDL_FRect panel{left, py + (1 - e) * 30 * u, pw, ph};
    fill_rect(r_, panel, rgb(kDeepNavy, 0.88f * e));
    fill_rect(r_, {panel.x, panel.y, std::round(6 * u), ph}, rgb(kCrimson, e));
    const InkLog::Region in_panel(ink_log(), "the music's panel", panel);
    float y = panel.y + 76 * u;
    for (const std::string &l : lines) {
      text_.draw(l, left + 60 * u, y, Weight::kBold, 34 * u, rgb(kCream, e));
      y += 50 * u;
    }
    if (reading) {
      // A slow pulse of three dots: work under way, not a figure the program does not have.
      for (int i = 0; i < 3; ++i) {
        const float p = 0.5f + 0.5f * std::sin(now_ * 4 - static_cast<float>(i) * 0.9f);
        fill_circle(r_, left + 66 * u + static_cast<float>(i) * 26 * u, y - 4 * u, 6 * u, rgb(kGold, (0.3f + 0.7f * p) * e));
      }
    }
    draw_keys({{cap(Nav::kPrevTab), tr(S::kMuseumPictures)}, {cap(Nav::kBack), tr(S::kBack)}});
    return;
  }
  museum_sound_ = std::clamp(museum_sound_, 0, count - 1);
  const int sel = museum_sound_;
  const std::vector<int> rows = museum_rows(v);
  int sel_row = 0;
  for (size_t i = 0; i < rows.size(); ++i)
    if (rows[i] == sel) sel_row = static_cast<int>(i);

  // The list (upright: across the page, the panel under it).
  const float lx = left, ly = std::round(318 * u);
  const float lw = std::round(tall_ ? W - 2 * left : std::min(860 * u, W * 0.45f));
  const float panel_h = tall_ ? std::round(680 * u) : 0, gap = tall_ ? std::round(36 * u) : 0;
  const float pad = std::round(12 * u), foot = 150 * u;
  const bool laid_anew = museum_laid_w_ != W_;  // the screen changed: the list at its place at once
  museum_laid_w_ = W_;
  const float room = H - foot - ly - 2 * pad - panel_h - gap;
  const int visible = std::max(3, static_cast<int>(room / (56 * u)));
  const float row_h = std::floor(room / static_cast<float>(visible));
  const int nrows = static_cast<int>(rows.size());
  {
    const float want = std::clamp(static_cast<float>(sel_row) - static_cast<float>(visible) / 2 + 0.5f, 0.0f,
                                  static_cast<float>(std::max(0, nrows - visible)));
    const float dt = std::clamp(now_ - last_now_, 0.0f, 0.1f);
    museum_scroll_ += (std::round(want) - museum_scroll_) * (1 - std::exp(-dt * 14));
    if (laid_anew || std::abs(std::round(want) - museum_scroll_) < 0.01f) museum_scroll_ = std::round(want);
  }
  const float lh = static_cast<float>(std::min(nrows, visible)) * row_h + 2 * pad;
  fill_rect(r_, {lx, ly, lw, lh}, rgb(kDeepNavy, 0.86f * e));
  std::optional<InkLog::Region> in_list;
  in_list.emplace(ink_log(), "the sound list", SDL_FRect{lx, ly, lw, lh});
  const SDL_Rect clip{static_cast<int>(lx), static_cast<int>(ly + pad), static_cast<int>(lw), static_cast<int>(lh - 2 * pad)};
  SDL_SetRenderClipRect(r_, &clip);
  {
    // The band under the selected sound, gliding to it.
    float &anim = sel_anim_.try_emplace(Page::kMuseum, static_cast<float>(sel_row)).first->second;
    const float dt = std::clamp(now_ - last_now_, 0.0f, 0.1f);
    anim += (static_cast<float>(sel_row) - anim) * (1 - std::exp(-dt * 16));
    const float by = std::round(ly + pad + (anim - museum_scroll_) * row_h);
    fill_gradient_v(r_, {lx, by, lw, row_h}, rgb(kTealLight, 0.92f * e), rgb(kTealDark, 0.92f * e));
    fill_rect(r_, {lx, by, std::round(5 * u), row_h}, rgb(kCrimson, e));
  }
  const int first = std::max(0, static_cast<int>(std::floor(museum_scroll_)));
  const float num_w = type_width("000", Face::kNumerals, 2, Weight::kBold, 20 * u);
  for (int ri = first; ri < nrows && ri <= first + visible; ++ri) {
    const int id = rows[static_cast<size_t>(ri)];
    const float ry = std::round(ly + pad + (static_cast<float>(ri) - museum_scroll_) * row_h), mid = ry + row_h / 2;
    const float er = ease((t() - 0.02f * static_cast<float>(ri - first)) / 0.4f);
    if (id < 0) {
      // A heading: the kind, small, in gold, on a rule.
      const int kind = -1 - id;
      const float x = type_mid(upper(tr(sound_heading(kind))), lx + 32 * u, mid + 4 * u, Face::kSmall, 2, Weight::kBold,
                               18 * u, rgb(kGold, er));
      fill_rect(r_, {x + 18 * u, std::round(mid + 4 * u), lx + lw - 32 * u - x - 18 * u, 1}, rgb(kGold, 0.3f * er));
      continue;
    }
    const MuseumView::Sound &s = v.sounds[static_cast<size_t>(id)];
    const bool on = id == sel, now = id == v.playing;
    if (ry + row_h > ly + pad && ry < ly + lh - pad) hits_.push_back({{lx, std::max(ry, ly), lw, row_h}, kHitRow, id});
    // The chip's number, dim; the title; at the right its length (and, playing, the bars).
    type_mid(three_digits(s.phrase), lx + 32 * u, mid, Face::kNumerals, 2, Weight::kBold, 20 * u,
             on ? SDL_FColor{1, 1, 1, 0.7f * er} : rgb(kCream, 0.38f * er));
    const std::string len = clock_of(s.samples);
    const float len_w = text_.width(len, Weight::kRegular, 20 * u);
    const float right = lx + lw - 30 * u;
    text_mid(text_, len, right - len_w, mid, Weight::kRegular, 20 * u, on ? SDL_FColor{1, 1, 1, 0.85f * er} : rgb(kCream, 0.55f * er));
    float title_end = right - len_w - 24 * u;
    if (now) {
      playing_mark(r_, title_end - 22 * u, mid, u, now_, on ? SDL_FColor{1, 1, 1, er} : rgb(kGold, er));
      title_end -= 40 * u;
    }
    const float tx = lx + 32 * u + num_w + 26 * u;
    const std::string title = elide_end(text_, s.title, on ? Weight::kBold : Weight::kRegular, 24 * u, title_end - tx);
    text_mid(text_, title, tx, mid, on ? Weight::kBold : Weight::kRegular, 24 * u,
             on ? SDL_FColor{1, 1, 1, er} : now ? rgb(kGold, er) : rgb(kCream, 0.85f * er));
  }
  SDL_SetRenderClipRect(r_, nullptr);
  in_list.reset();
  if (nrows > visible) {
    const float track = lh - 2 * pad, bar = std::max(30 * u, track * static_cast<float>(visible) / static_cast<float>(nrows));
    const float at = (track - bar) * museum_scroll_ / static_cast<float>(nrows - visible);
    fill_rect(r_, {lx + lw + 10 * u, ly + pad, 3 * u, track}, rgb(kCream, 0.12f * e));
    fill_rect(r_, {lx + lw + 10 * u, ly + pad + at, 3 * u, bar}, rgb(kGold, 0.8f * e));
  }

  // Beside it (upright: under it): what plays now, or the one selected; its level; loop or once; the volume.
  const float ex = ease((t() - 0.1f) / 0.5f);
  const float px = tall_ ? lx : std::round(lx + lw + 64 * u), top = tall_ ? std::round(ly + lh + gap) : ly;
  const SDL_FRect panel{px, top + (1 - ex) * 30 * u, tall_ ? lw : W - px - left, tall_ ? panel_h : H - foot - top};
  fill_rect(r_, panel, rgb(kDeepNavy, 0.88f * ex));
  fill_rect(r_, {panel.x, panel.y, panel.w, std::max(1.0f, std::round(2 * u))}, rgb(kGold, 0.6f * ex));
  std::optional<InkLog::Region> in_panel;
  in_panel.emplace(ink_log(), "the player", panel);
  const float ix = panel.x + 44 * u, iw = panel.w - 88 * u;
  const bool playing = v.playing >= 0 && v.playing < count;
  const MuseumView::Sound &s = v.sounds[static_cast<size_t>(playing ? v.playing : sel)];
  float y = panel.y + 48 * u;
  {
    // Playing now, or not; then the title as large as fits, its kind and its number.
    if (playing) playing_mark(r_, ix, y, u, now_, rgb(kGold, ex));
    type_mid(upper(tr(playing ? S::kMuseumNowPlaying : S::kMuseumStopped)), ix + (playing ? 34 * u : 0), y, Face::kSmall,
             2, Weight::kBold, 18 * u, playing ? rgb(kGold, ex) : rgb(kCream, 0.6f * ex));
    y += 58 * u;
    int k = 3;
    while (k > 1 && type_width(s.title, Face::kLarge, k, Weight::kDisplay, 44 * u) > iw) --k;
    if (!game_face(s.title, Face::kLarge)) {
      type_base(elide_end(text_, s.title, Weight::kDisplay, 44 * u, iw), ix, y + 12 * u, Face::kLarge, k, Weight::kDisplay,
                44 * u, rgb(kCream, ex));
    } else {
      type_base(s.title, ix, y + 12 * u, Face::kLarge, k, Weight::kDisplay, 44 * u, rgb(kCream, ex));
    }
    y += 50 * u;
    const std::string line = std::string(tr(sound_kind(s.kind))) + "  ·  " + format(tr(S::kMuseumPhrase), {std::to_string(s.phrase)});
    text_mid(text_, elide_end(text_, line, Weight::kRegular, 22 * u, iw), ix, y, Weight::kRegular, 22 * u,
             rgb(kCream, 0.75f * ex));
    y += 34 * u;
    text_mid(text_, tr(s.loops ? S::kMuseumLoopsInGame : S::kMuseumOnceInGame), ix, y, Weight::kRegular, 22 * u,
             rgb(kCream, 0.55f * ex));
    y += 56 * u;
  }
  {
    // How far: the bar over the piece's length (a loop goes round it again), the time heard and the length.
    const uint64_t len = std::max<uint32_t>(1, s.samples);
    const uint64_t at = playing ? v.played % len : 0;
    const float bh = std::round(6 * u);
    fill_rect(r_, {ix, y, iw, bh}, rgb(kCream, 0.15f * ex));
    fill_rect(r_, {ix, y, std::round(iw * static_cast<float>(at) / static_cast<float>(len)), bh}, rgb(kGold, ex));
    y += 36 * u;
    const std::string heard = clock_of(at), whole = clock_of(len);
    text_mid(text_, heard, ix, y, Weight::kBold, 22 * u, playing ? SDL_FColor{1, 1, 1, ex} : rgb(kCream, 0.5f * ex));
    const float ww = text_.width(whole, Weight::kRegular, 22 * u);
    text_mid(text_, whole, ix + iw - ww, y, Weight::kRegular, 22 * u, rgb(kCream, 0.6f * ex));
    y += 44 * u;
  }
  {
    // The level of what is heard: a bar each sixtieth of a second, newest at the right, mirrored about a line.
    const float mh = std::round(std::min(130 * u, std::max(60 * u, panel.y + panel.h - y - 300 * u)));
    const int nb = static_cast<int>(v.levels.size());
    const float bw = iw / static_cast<float>(nb);
    const float cy = std::round(y + mh / 2);
    for (int b = 0; b < nb; ++b) {
      const float lv = playing ? v.levels[static_cast<size_t>(b)] : 0.0f;
      const float h = std::max(2 * u, lv * mh);
      const float fade = 0.35f + 0.65f * static_cast<float>(b + 1) / static_cast<float>(nb);
      fill_rect(r_, {std::round(ix + static_cast<float>(b) * bw + bw * 0.18f), std::round(cy - h / 2), std::max(1.0f, std::round(bw * 0.64f)),
                     std::round(h)},
                playing ? rgb(lv > 0.75f ? kPaleRose : kGold, fade * ex) : rgb(kCream, 0.12f * ex));
    }
    y += mh + 40 * u;
  }
  if (!playing) {
    text_mid(text_, format(tr(S::kMuseumPressPlay), {cap(Nav::kConfirm)}), ix, y - 16 * u, Weight::kRegular, 22 * u,
             rgb(kCream, 0.7f * ex));
    y += 30 * u;
  }
  {
    // Loop or once: two marks, the one chosen on the band; Tab (Y) changes it, a click chooses.
    const float row = std::round(52 * u);
    const float lab = text_mid(text_, tr(S::kMuseumPlayMode), ix, y + row / 2, Weight::kRegular, 22 * u, rgb(kCream, 0.75f * ex));
    float x = std::max(lab + 30 * u, ix + 260 * u);
    if (x + 300 * u > ix + iw) {  // no room beside its name: under it
      y += 40 * u;
      x = ix;
    }
    for (int i = 0; i < 2; ++i) {
      const bool on = (i == 0) == v.loop;
      const std::string name = tr(i == 0 ? S::kMuseumLoop : S::kMuseumOnce);
      const float tw = text_.width(name, Weight::kBold, 22 * u);
      const SDL_FRect pill{x, y + 6 * u, tw + 40 * u, row - 12 * u};
      if (on) {
        fill_gradient_v(r_, pill, rgb(kTealLight, 0.95f * ex), rgb(kTealDark, 0.95f * ex));
        fill_rect(r_, {pill.x, pill.y + pill.h - 3 * u, pill.w, 3 * u}, rgb(kCrimson, ex));
      } else {
        stroke_rect(r_, pill, std::max(1.0f, std::round(1.5f * u)), rgb(kCream, 0.25f * ex));
      }
      text_mid(text_, name, pill.x + 20 * u, y + row / 2, on ? Weight::kBold : Weight::kRegular, 22 * u,
               on ? SDL_FColor{1, 1, 1, ex} : rgb(kCream, 0.6f * ex));
      hits_.push_back({pill, kHitMode, i});
      x += pill.w + 14 * u;
    }
    y += row + 22 * u;
  }
  {
    // The master volume, as on the Sound page: its name, a track to click, the share.
    const float row = std::round(52 * u);
    const float lab = text_mid(text_, tr(S::kMasterVolume), ix, y + row / 2, Weight::kRegular, 22 * u, rgb(kCream, 0.75f * ex));
    float x = std::max(lab + 30 * u, ix + 260 * u);
    if (x + 300 * u > ix + iw) {
      y += 40 * u;
      x = ix;
    }
    const std::string pct = std::to_string(set_.master_volume) + "%";
    const float pw = text_.width("100%", Weight::kBold, 22 * u);
    const float tx0 = x + 30 * u, tx1 = ix + iw - pw - 50 * u;
    chevron(r_, x + 6 * u, y + row / 2, 8 * u, std::max(2.0f, 3 * u), -1, rgb(kGold, 0.9f * ex));
    const SDL_FRect track{tx0, y + row / 2 - 3 * u, std::max(40 * u, tx1 - tx0), std::round(6 * u)};
    fill_rect(r_, track, rgb(kCream, 0.15f * ex));
    fill_rect(r_, {track.x, track.y, std::round(track.w * static_cast<float>(set_.master_volume) / 100.0f), track.h},
              rgb(kGold, ex));
    fill_circle(r_, track.x + track.w * static_cast<float>(set_.master_volume) / 100.0f, track.y + track.h / 2, 9 * u,
                rgb(kCream, ex));
    chevron(r_, track.x + track.w + 22 * u, y + row / 2, 8 * u, std::max(2.0f, 3 * u), 1, rgb(kGold, 0.9f * ex));
    text_mid(text_, pct, ix + iw - pw, y + row / 2, Weight::kBold, 22 * u, SDL_FColor{1, 1, 1, ex});
    hits_.push_back({{track.x, y, track.w, row}, kHitVolume, 0});
  }
  in_panel.reset();
  draw_keys(keys);
}

}  // namespace rg
