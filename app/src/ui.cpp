#include "ui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>

#include "utf8.h"

namespace rg {

using namespace palette;

namespace {

enum Id {
  kIdPlay, kIdPractice, kIdReplays, kIdSettings, kIdControls, kIdRecords, kIdQuit,
  kIdResume, kIdSave, kIdLoad, kIdRestart, kIdQuitToMenu,
  kIdRotation, kIdFullscreen, kIdScaling, kIdSmoothing, kIdScanlines, kIdBrightness, kIdVsync, kIdSide,
  kIdVolume, kIdLatency, kIdUiSounds,
  kIdRebind, kIdRapid, kIdFreePlay,
  kIdOperator, kIdResetScores,
  kIdLanguage, kIdDataFolder, kIdGuide, kIdAbout,
};

enum class K { kAction, kLink, kChoice, kSlider, kToggle, kLocked };

const S kTabs[5] = {S::kTabDisplay, S::kTabSound, S::kTabControls, S::kTabGame, S::kTabSystem};
const S kRotNames[4] = {S::kRot0, S::kRot90, S::kRot180, S::kRot270};
const S kRotNotes[4] = {S::kScreenRot0, S::kScreenRot90, S::kScreenRot180, S::kScreenRot270};

float clamp01(float v) { return std::clamp(v, 0.0f, 1.0f); }
float ease(float t) { return ease_out_cubic(t); }
float ease_io(float t) {
  t = clamp01(t);
  return t * t * (3 - 2 * t);
}

std::string fmt(const char *pattern, const std::string &arg) {
  std::string out = pattern;
  const size_t at = out.find("%s");
  if (at != std::string::npos) out.replace(at, 2, arg);
  return out;
}

const char *L(const char *en, const char *ja) { return language() == Lang::kJa ? ja : en; }

SDL_FColor with_a(SDL_FColor c, float a) { return {c.r, c.g, c.b, c.a * a}; }

bool inside(const SDL_FRect &r, float x, float y) { return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h; }

// `s` shortened at its end with an ellipsis to fit `max_w`.
std::string elide_end(const Text &text, const std::string &s, Weight w, float px, float max_w) {
  if (text.width(s, w, px) <= max_w) return s;
  std::vector<size_t> starts;
  for (size_t i = 0; i < s.size();) {
    starts.push_back(i);
    next_code_point(s, i);
  }
  auto head = [&](size_t k) { return (k < starts.size() ? s.substr(0, starts[k]) : s) + "…"; };
  size_t lo = 0, hi = starts.size();  // code points kept
  while (lo < hi) {
    const size_t mid = (lo + hi + 1) / 2;
    if (text.width(head(mid), w, px) <= max_w)
      lo = mid;
    else
      hi = mid - 1;
  }
  return head(lo);
}

// `s` shortened in the middle (a path keeps its drive and its last folder).
std::string elide_mid(const Text &text, const std::string &s, Weight w, float px, float max_w) {
  if (text.width(s, w, px) <= max_w) return s;
  std::vector<size_t> starts;
  for (size_t i = 0; i < s.size();) {
    starts.push_back(i);
    next_code_point(s, i);
  }
  const size_t n = starts.size();
  auto cut = [&](size_t keep) {
    const size_t head = keep / 2, tail = keep - head;
    return s.substr(0, starts[head]) + "…" + s.substr(starts[n - tail]);
  };
  size_t lo = 0, hi = n - 1;
  while (lo < hi) {
    const size_t mid = (lo + hi + 1) / 2;
    if (text.width(cut(mid), w, px) <= max_w)
      lo = mid;
    else
      hi = mid - 1;
  }
  return cut(lo);
}

}  // namespace

struct Ui::Item {
  int id;
  S label;
  S note;
  K kind;
};

Ui::Ui(SDL_Renderer *r, Text &text, Backdrop &backdrop, ArtTextures &art, Audio &audio, Settings &settings)
    : r_(r), text_(text), backdrop_(backdrop), art_(art), audio_(audio), set_(settings) {
  tab_ = std::clamp(settings.settings_tab, 0, 4);
  sel_[Page::kTitle] = std::clamp(settings.title_index, 0, 6);
  sel_[Page::kOrientation] = settings.rotation / 90;
}

Ui::~Ui() {
  if (blur_small_) SDL_DestroyTexture(blur_small_);
  if (blur_mid_) SDL_DestroyTexture(blur_mid_);
}

void Ui::load_legal(const std::filesystem::path &dir) {
  legal_.clear();
  for (const char *name : {"THIRD_PARTY.md", "LICENSE"}) {
    std::ifstream in(dir / name, std::ios::binary);
    if (!in) continue;
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
    if (!legal_.empty()) legal_ += "\n# Rose Garden: LICENSE\n\n";
    legal_ += text;
  }
  legal_wrap_w_ = 0;
}

// ---------------------------------------------------------------------------------------------------------------
// Pages and their entries

std::vector<Ui::Item> Ui::items(Page p) const {
  switch (p) {
    case Page::kTitle:
      return {{kIdPlay, S::kPlay, S::kPlayNote, K::kAction},
              {kIdPractice, S::kPractice, S::kPracticeNote, K::kLocked},
              {kIdReplays, S::kReplays, S::kReplaysNote, K::kLocked},
              {kIdSettings, S::kSettings, S::kSettingsNote, K::kLink},
              {kIdControls, S::kControls, S::kControlsNote, K::kLink},
              {kIdRecords, S::kRecords, S::kRecordsNote, K::kLocked},
              {kIdQuit, S::kQuit, S::kQuitNote, K::kAction}};
    case Page::kPause:
      return {{kIdResume, S::kResume, S::kResumeNote, K::kAction},
              {kIdSave, S::kSaveState, S::kSaveStateNote, K::kLocked},
              {kIdLoad, S::kLoadState, S::kLoadStateNote, K::kLocked},
              {kIdRestart, S::kRestartCredit, S::kRestartCreditNote, K::kAction},
              {kIdSettings, S::kSettings, S::kSettingsNote, K::kLink},
              {kIdControls, S::kControls, S::kControlsNote, K::kLink},
              {kIdQuitToMenu, S::kQuitToMenu, S::kQuitToMenuNote, K::kAction}};
    case Page::kSettings:
      switch (tab_) {
        case 0:
          return {{kIdRotation, S::kOrientation, S::kOrientationNote, K::kChoice},
                  {kIdFullscreen, S::kFullscreen, S::kFullscreenNote, K::kToggle},
                  {kIdScaling, S::kScaling, S::kScalingNote, K::kLocked},
                  {kIdSmoothing, S::kSmoothing, S::kSmoothingNote, K::kLocked},
                  {kIdScanlines, S::kScanlines, S::kScanlinesNote, K::kLocked},
                  {kIdBrightness, S::kBrightness, S::kBrightnessNote, K::kLocked},
                  {kIdVsync, S::kVsync, S::kVsyncNote, K::kLocked},
                  {kIdSide, S::kSidePanels, S::kSidePanelsNote, K::kLocked}};
        case 1:
          return {{kIdVolume, S::kMasterVolume, S::kMasterVolumeNote, K::kSlider},
                  {kIdLatency, S::kLatency, S::kLatencyNote, K::kChoice},
                  {kIdUiSounds, S::kUiSounds, S::kUiSoundsNote, K::kToggle}};
        case 2:
          return {{kIdRebind, S::kRebind, S::kRebindNote, K::kLocked},
                  {kIdRapid, S::kRapidFire, S::kRapidFireNote, K::kLocked},
                  {kIdFreePlay, S::kFreePlay, S::kFreePlayNote, K::kLocked}};
        case 3:
          return {{kIdOperator, S::kOperatorMenu, S::kOperatorMenuNote, K::kAction},
                  {kIdResetScores, S::kResetScores, S::kResetScoresNote, K::kLocked}};
        default:
          return {{kIdLanguage, S::kLanguage, S::kLanguageNote, K::kChoice},
                  {kIdDataFolder, S::kDataFolder, S::kDataFolderNote, K::kAction},
                  {kIdGuide, S::kGuideAgain, S::kGuideAgainNote, K::kAction},
                  {kIdAbout, S::kAbout, S::kAboutNote, K::kLink}};
      }
    default: return {};
  }
}

int Ui::count(Page p) const {
  switch (p) {
    case Page::kGameSelect: return static_cast<int>(games().size());
    case Page::kOrientation: return 4;
    default: return static_cast<int>(items(p).size());
  }
}

int Ui::selection(Page p) const {
  const auto it = sel_.find(p);
  return it == sel_.end() ? 0 : it->second;
}

void Ui::set_selection(Page p, int i) {
  const int n = std::max(1, count(p));
  sel_[p] = std::clamp(i, 0, n - 1);
}

void Ui::set_tab(int t) {
  t = ((t % 5) + 5) % 5;
  if (t == tab_) return;
  tab_ = t;
  sel_[Page::kSettings] = 0;
  sel_anim_.erase(Page::kSettings);
  set_.settings_tab = t;
  settings_changed = true;
}

bool Ui::covers_game() const {
  return !stack_.empty() && (stack_.front() == Page::kPause || stack_.front() == Page::kRestarting);
}

void Ui::open(Page p) {
  stack_.clear();
  if (p == Page::kTitle) stack_.push_back(Page::kGameSelect);  // the level above every game's own menu
  stack_.push_back(p);
  page_t0_ = now_;
  scroll_ = scroll_anim_ = 0;
  if (p == Page::kGameSelect && set_.last_game.size()) {
    const auto g = games();
    for (size_t i = 0; i < g.size(); ++i)
      if (set_.last_game == g[i].id) sel_[p] = static_cast<int>(i);
  }
}

void Ui::push(Page p) {
  stack_.push_back(p);
  page_t0_ = now_;
  if (p == Page::kAbout) scroll_ = scroll_anim_ = 0;
  if (p == Page::kSettings) sel_[Page::kSettings] = 0;
}

void Ui::back() {
  const Page p = page();
  switch (p) {
    case Page::kWelcome:
    case Page::kRestarting: return;
    case Page::kPause:
      play(UiSound::kBack);
      actions.push_back(Action::kResume);
      return;
    case Page::kGameSelect:
      // Back from the top level returns to the game's menu it came from.
      play(UiSound::kBack);
      stack_.push_back(Page::kTitle);
      page_t0_ = now_;
      return;
    default: break;
  }
  if (stack_.size() <= 1) return;
  play(UiSound::kBack);
  stack_.pop_back();
  page_t0_ = now_;
}

void Ui::play(UiSound s, float pitch) { audio_.ui(s, pitch); }

void Ui::toast(const std::string &s) {
  toast_ = s;
  toast_t0_ = now_;
}

void Ui::move(int delta) {
  const Page p = page();
  const int n = count(p);
  if (n <= 0) return;
  int i = selection(p) + delta;
  if (p == Page::kSettings || p == Page::kGameSelect || p == Page::kOrientation)
    i = std::clamp(i, 0, n - 1);
  else
    i = ((i % n) + n) % n;
  if (i == selection(p)) return;
  sel_[p] = i;
  if (p == Page::kTitle) {
    // The next start opens on the entry chosen last, but never on Quit.
    set_.title_index = items(p)[static_cast<size_t>(i)].id == kIdQuit ? 0 : i;
    settings_changed = true;
  }
  if (p == Page::kOrientation) {
    set_.rotation = i * 90;
    settings_changed = true;
  }
  play(UiSound::kMove, 1.0f + 0.03f * static_cast<float>(i));
}

std::string Ui::row_value(S label) const {
  for (const Item &it : items(Page::kSettings)) {
    if (it.label != label) continue;
    switch (it.id) {
      case kIdRotation: return tr(kRotNames[set_.rotation / 90]);
      case kIdFullscreen: return tr(set_.fullscreen ? S::kOn : S::kOff);
      case kIdVolume: return std::to_string(set_.master_volume) + "%";
      case kIdLatency: return std::to_string(set_.latency_ms) + " " + tr(S::kMs);
      case kIdUiSounds: return tr(set_.interface_sounds ? S::kOn : S::kOff);
      case kIdLanguage: return set_.language == Lang::kJa ? "日本語" : "English";
      default: return {};
    }
  }
  return {};
}

void Ui::adjust(const Item &it, int dir) {
  switch (it.id) {
    case kIdRotation: set_.rotation = ((set_.rotation / 90 + dir + 4) % 4) * 90; break;
    case kIdFullscreen: set_.fullscreen = !set_.fullscreen; break;
    case kIdVolume: {
      const int v = std::clamp(set_.master_volume + 5 * dir, 0, 100);
      if (v == set_.master_volume) return;
      set_.master_volume = v;
      audio_.set_master(static_cast<float>(v) / 100.0f);
      play(UiSound::kAdjust, 0.7f + static_cast<float>(v) / 160.0f);
      settings_changed = true;
      return;
    }
    case kIdLatency: {
      int i = 0;
      for (int k = 0; k < 4; ++k)
        if (Settings::kLatencies[k] == set_.latency_ms) i = k;
      i = std::clamp(i + dir, 0, 3);
      if (Settings::kLatencies[i] == set_.latency_ms) return;
      set_.latency_ms = Settings::kLatencies[i];
      break;
    }
    case kIdUiSounds:
      set_.interface_sounds = !set_.interface_sounds;
      audio_.set_ui_enabled(set_.interface_sounds);
      break;
    case kIdLanguage:
      set_.language = set_.language == Lang::kJa ? Lang::kEn : Lang::kJa;
      set_language(set_.language);
      break;
    default: return;
  }
  play(UiSound::kAdjust);
  settings_changed = true;
}

void Ui::activate(const Item &it) {
  if (it.kind == K::kLocked) {
    play(UiSound::kLocked);
    shake_t0_ = now_;
    toast(tr(it.note));
    return;
  }
  switch (it.id) {
    case kIdPlay: play(UiSound::kConfirm); actions.push_back(Action::kPlay); return;
    case kIdQuit: play(UiSound::kConfirm); actions.push_back(Action::kQuit); return;
    case kIdResume: play(UiSound::kConfirm); actions.push_back(Action::kResume); return;
    case kIdRestart: play(UiSound::kConfirm); actions.push_back(Action::kRestartCredit); return;
    case kIdQuitToMenu: play(UiSound::kConfirm); actions.push_back(Action::kQuitToMenu); return;
    case kIdSettings:
      play(UiSound::kConfirm);
      tab_ = std::clamp(set_.settings_tab, 0, 4);
      if (tab_ == 2) tab_ = 1;
      push(Page::kSettings);
      return;
    case kIdControls:
      play(UiSound::kConfirm);
      tab_ = 2;
      push(Page::kSettings);
      return;
    case kIdAbout: play(UiSound::kConfirm); push(Page::kAbout); return;
    case kIdDataFolder: play(UiSound::kConfirm); actions.push_back(Action::kOpenDataFolder); return;
    case kIdGuide: play(UiSound::kConfirm); open(Page::kWelcome); return;
    case kIdOperator:
      if (st_ && !st_->machine_running) {
        play(UiSound::kLocked);
        toast(tr(S::kOperatorUnavailable));
        return;
      }
      play(UiSound::kConfirm);
      actions.push_back(Action::kOperatorMenu);
      return;
    default: break;
  }
  if (it.kind == K::kChoice || it.kind == K::kToggle) adjust(it, +1);
}

void Ui::nav(Nav n, Device d) {
  if (d != Device::kMouse) device_ = d;
  const Page p = page();
  if (n == Nav::kBack) {
    back();
    return;
  }
  switch (p) {
    case Page::kWelcome:
    case Page::kRomCheck:
    case Page::kOrientation:
    case Page::kControlsIntro: {
      if (n == Nav::kAlt) {
        play(UiSound::kConfirm);
        actions.push_back(Action::kFirstRunDone);
        return;
      }
      if (p == Page::kOrientation) {
        if (n == Nav::kUp || n == Nav::kLeft) move(-1);
        if (n == Nav::kDown || n == Nav::kRight) move(+1);
      }
      if (n == Nav::kConfirm) {
        play(UiSound::kPage);
        if (p == Page::kWelcome) push(st_ && st_->game ? Page::kRomCheck : Page::kOrientation);
        if (p == Page::kRomCheck) push(Page::kOrientation);
        if (p == Page::kOrientation) push(Page::kControlsIntro);
        if (p == Page::kControlsIntro) actions.push_back(Action::kFirstRunDone);
      }
      return;
    }
    case Page::kGameSelect: {
      if (n == Nav::kLeft || n == Nav::kUp) move(-1);
      if (n == Nav::kRight || n == Nav::kDown) move(+1);
      if (n == Nav::kConfirm) {
        const GameDesc &g = games()[static_cast<size_t>(selection(p))];
        if (!g.playable || !st_ || st_->game != &g) {
          play(UiSound::kLocked);
          shake_t0_ = now_;
          toast(tr(g.playable ? S::kCardNoSet : S::kCardLaterNote));
          return;
        }
        play(UiSound::kConfirm);
        set_.last_game = g.id;
        settings_changed = true;
        stack_.push_back(Page::kTitle);
        page_t0_ = now_;
      }
      return;
    }
    case Page::kAbout:
      if (n == Nav::kUp) scroll_ -= 90 * s_;
      if (n == Nav::kDown) scroll_ += 90 * s_;
      if (n == Nav::kPrevTab || n == Nav::kLeft) scroll_ -= 600 * s_;
      if (n == Nav::kNextTab || n == Nav::kRight) scroll_ += 600 * s_;
      scroll_ = std::clamp(scroll_, 0.0f, scroll_max_);
      return;
    case Page::kRestarting: return;
    default: break;
  }
  // The list pages: title, pause, settings.
  const std::vector<Item> list = items(p);
  if (n == Nav::kUp) move(-1);
  if (n == Nav::kDown) move(+1);
  if (p == Page::kSettings) {
    if (n == Nav::kPrevTab) {
      set_tab(tab_ - 1);
      play(UiSound::kPage);
    }
    if (n == Nav::kNextTab) {
      set_tab(tab_ + 1);
      play(UiSound::kPage);
    }
    const int i = selection(p);
    if (i < static_cast<int>(list.size()) && (n == Nav::kLeft || n == Nav::kRight)) {
      const Item &it = list[static_cast<size_t>(i)];
      if (it.kind == K::kChoice || it.kind == K::kSlider || it.kind == K::kToggle)
        adjust(it, n == Nav::kLeft ? -1 : +1);
    }
  }
  if (n == Nav::kConfirm) {
    const int i = selection(p);
    if (i < static_cast<int>(list.size())) activate(list[static_cast<size_t>(i)]);
  }
}

void Ui::mouse_move(float x, float y) {
  for (const Hit &h : hits_) {
    if (!inside(h.r, x, y)) continue;
    device_ = Device::kMouse;
    if (h.kind == 0 || h.kind == 6) {
      const Page p = page();
      if (h.index != selection(p)) {
        sel_[p] = h.index;
        if (p == Page::kOrientation) {
          set_.rotation = h.index * 90;
          settings_changed = true;
        }
        play(UiSound::kMove);
      }
    }
    return;
  }
}

void Ui::mouse_down(float x, float y, int button) {
  device_ = Device::kMouse;
  if (button == SDL_BUTTON_RIGHT) {
    back();
    return;
  }
  if (button != SDL_BUTTON_LEFT) return;
  for (const Hit &h : hits_) {
    if (!inside(h.r, x, y)) continue;
    const Page p = page();
    switch (h.kind) {
      case 0:
      case 6:
        sel_[p] = h.index;
        if (p == Page::kOrientation) {
          set_.rotation = h.index * 90;
          settings_changed = true;
        }
        nav(Nav::kConfirm, Device::kMouse);
        break;
      case 1:
        set_tab(h.index);
        play(UiSound::kPage);
        break;
      case 2:
      case 3: {
        const auto list = items(p);
        sel_[p] = h.index;
        if (h.index < static_cast<int>(list.size())) adjust(list[static_cast<size_t>(h.index)], h.kind == 2 ? -1 : 1);
        break;
      }
      case 4: nav(static_cast<Nav>(h.index), Device::kMouse); break;
      case 5: {  // the volume slider's track
        sel_[p] = h.index;
        const int v = std::clamp(static_cast<int>(std::lround((x - h.r.x) / h.r.w * 20.0f)) * 5, 0, 100);
        if (v != set_.master_volume) {
          set_.master_volume = v;
          audio_.set_master(static_cast<float>(v) / 100.0f);
          play(UiSound::kAdjust, 0.7f + static_cast<float>(v) / 160.0f);
          settings_changed = true;
        }
        break;
      }
      default: break;
    }
    return;
  }
}

void Ui::wheel(float dy) {
  device_ = Device::kMouse;
  if (page() == Page::kAbout) {
    scroll_ = std::clamp(scroll_ - dy * 120 * s_, 0.0f, scroll_max_);
    return;
  }
  if (dy > 0) nav(Nav::kUp, Device::kMouse);
  if (dy < 0) nav(Nav::kDown, Device::kMouse);
}

// ---------------------------------------------------------------------------------------------------------------
// Drawing

namespace {

// Text with its middle (between ascent and descent) at `cy`.
float text_mid(Text &t, const std::string &s, float x, float cy, Weight w, float px, SDL_FColor c, float tr = 0) {
  const float base = cy + (t.ascent(w, px) - t.descent(w, px)) / 2;
  return t.draw(s, x, base, w, px, c, tr);
}

void padlock(SDL_Renderer *r, float x, float cy, float u, SDL_FColor c) {
  const float bw = 15 * u, bh = 12 * u;
  stroke_arc(r, x + bw / 2, cy - 1 * u, 4.6f * u, 2.2f * u, 3.14159f, 6.28318f, c);
  thick_line(r, x + bw / 2 - 4.6f * u, cy - 1 * u, x + bw / 2 - 4.6f * u, cy + 1 * u, 2.2f * u, c);
  thick_line(r, x + bw / 2 + 4.6f * u, cy - 1 * u, x + bw / 2 + 4.6f * u, cy + 1 * u, 2.2f * u, c);
  fill_rounded(r, {x, cy, bw, bh}, 2.5f * u, c);
}

void check_mark(SDL_Renderer *r, float x, float cy, float u, SDL_FColor c) {
  thick_line(r, x, cy, x + 6 * u, cy + 6 * u, 3.2f * u, c);
  thick_line(r, x + 6 * u, cy + 6 * u, x + 17 * u, cy - 7 * u, 3.2f * u, c);
}

}  // namespace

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
    // A thin cream rule and a deep mat around a rectangular picture.
    const float m = std::round(10 * s_);
    fill_rect(r_, {dst.x - m, dst.y - m, dw + 2 * m, dh + 2 * m}, rgb(kDeepNavy, 0.85f * alpha));
    stroke_rounded(r_, {dst.x - m, dst.y - m, dw + 2 * m, dh + 2 * m}, 3 * s_, std::max(1.0f, 1.5f * s_),
                   rgb(kCream, 0.35f * alpha));
  }
  SDL_SetTextureAlphaModFloat(tex, alpha);
  SDL_RenderTexture(r_, tex, nullptr, &dst);
  SDL_SetTextureAlphaModFloat(tex, 1);
}

void Ui::draw_backdrop(float dim) {
  const float W = static_cast<float>(W_), H = static_cast<float>(H_);
  const float art_a = art_.ok() ? ease((now_ - art_.appeared_at) / 0.9f) : 0.0f;
  if (art_a < 1) backdrop_.draw(r_, W_, H_);
  if (SDL_Texture *sky = art_.sky_blur(); sky && art_a > 0) {
    // The title's sky, softened, slowly drifting: the poster's crimson cloud and its pale rose as a field of colour.
    const float drift = std::sin(now_ * 0.07f) * 26 * s_, lift = std::cos(now_ * 0.05f) * 14 * s_;
    const float over = 1.10f;
    const SDL_FRect dst{(W - W * over) / 2 + drift, (H - H * over) / 2 + lift, W * over, H * over};
    SDL_SetTextureBlendMode(sky, SDL_BLENDMODE_BLEND);
    SDL_SetTextureAlphaModFloat(sky, art_a);
    SDL_RenderTexture(r_, sky, nullptr, &dst);
    // The program's own cloud and gold light over it, faintly, so the field has grain and depth.
    backdrop_.draw(r_, W_, H_, 0.30f * art_a);
  }
  // Deepen toward navy at the foot and at the left, where the words are.
  fill_gradient_v(r_, {0, H * 0.45f, W, H * 0.55f}, rgb(kDeepNavy, 0), rgb(kDeepNavy, 0.62f));
  fill_gradient_h(r_, {0, 0, W * 0.62f, H}, rgb(kDeepNavy, 0.70f), rgb(kDeepNavy, 0));
  fill_gradient_v(r_, {0, 0, W, H * 0.16f}, rgb(0x08060e, 0.45f), rgb(0x08060e, 0));
  if (dim > 0) fill_rect(r_, {0, 0, W, H}, rgb(kDeepNavy, dim));
}

void Ui::draw_header(const std::string &title, float y) {
  const float u = s_, left = std::round(140 * u);
  const float e = ease(t() / 0.5f);
  // The program's name, small and spaced, with a gold rule; the page's title large in the display face.
  fill_rect(r_, {left, y - 86 * u, 44 * u, std::max(1.0f, 2 * u)}, rgb(kGold, 0.95f * e));
  text_.draw("ROSE GARDEN", left + 60 * u, y - 78 * u, Weight::kBold, 19 * u, rgb(kCream, 0.75f * e), 0.34f);
  text_.draw(title, left - (1 - e) * 40 * u, y, Weight::kDisplay, 74 * u, rgb(kCream, e));
}

std::string Ui::cap(Nav n) const {
  const bool pad = device_ == Device::kPad;
  switch (n) {
    case Nav::kConfirm: return pad ? "A" : "Enter";
    case Nav::kBack: return pad ? "B" : "Esc";
    case Nav::kPrevTab: return pad ? "LB" : "Q";
    case Nav::kNextTab: return pad ? "RB" : "E";
    case Nav::kAlt: return pad ? "Y" : "Tab";
    case Nav::kUp:
    case Nav::kDown: return "↑↓";
    case Nav::kLeft:
    case Nav::kRight: return "←→";
  }
  return {};
}

void Ui::draw_keys(const std::vector<std::pair<std::string, std::string>> &keys, float left_px, float gap_px) {
  const float u = s_, left = std::round(left_px * u), ky = static_cast<float>(H_) - 64 * u;
  const float cap_px = 21 * u, label_px = 24 * u, ch = 42 * u;
  float kx = left;
  const float e = ease((t() - 0.15f) / 0.5f);
  for (const auto &[key, what] : keys) {
    const bool round = device_ == Device::kPad && key.size() == 1;
    const float cw = round ? ch : std::max(54 * u, text_.width(key, Weight::kBold, cap_px) + 28 * u);
    const SDL_FRect capr{kx, ky - ch / 2, cw, ch};
    if (round)
      fill_circle(r_, kx + ch / 2, ky, ch / 2, rgb(kTeal, 0.95f * e));
    else
      fill_rounded(r_, capr, 9 * u, rgb(kTeal, 0.95f * e));
    text_mid(text_, key, kx + (cw - text_.width(key, Weight::kBold, cap_px)) / 2, ky, Weight::kBold, cap_px,
             rgb(kCream, e));
    const float end = text_mid(text_, what, kx + cw + 14 * u, ky, Weight::kRegular, label_px, rgb(kCream, 0.82f * e));
    // The key cap and its words are a button for the mouse.
    Nav which = Nav::kConfirm;
    for (const Nav n : {Nav::kConfirm, Nav::kBack, Nav::kPrevTab, Nav::kNextTab, Nav::kAlt})
      if (cap(n) == key) which = n;
    if (key != "↑↓" && key != "←→") hits_.push_back({{kx, ky - ch / 2, end - kx, ch}, 4, static_cast<int>(which)});
    kx = end + gap_px * u;
  }
  // A short note (a locked entry chosen), fading after a few seconds.
  const float age = now_ - toast_t0_;
  if (!toast_.empty() && age < 3.2f) {
    const float a = clamp01(age / 0.15f) * clamp01((3.2f - age) / 0.5f);
    const float px = 24 * u, tw = text_.width(toast_, Weight::kRegular, px);
    const float x = static_cast<float>(W_) - 140 * u - tw;
    fill_rounded(r_, {x - 56 * u, ky - 26 * u, tw + 80 * u, 52 * u}, 26 * u, rgb(kDeepNavy, 0.92f * a));
    padlock(r_, x - 38 * u, ky - 5 * u, u, rgb(kGold, a));
    text_mid(text_, toast_, x, ky, Weight::kRegular, px, rgb(kCream, 0.92f * a));
  }
}

void Ui::draw_note(const std::string &note, float x, float y, float w) {
  const float px = 26 * s_;
  float yy = y;
  for (const std::string &l : text_.wrap(note, Weight::kRegular, px, w)) {
    text_.draw(l, x, yy, Weight::kRegular, px, rgb(kCream, 0.74f));
    yy += 40 * s_;
  }
}

// A vertical list with the grey-teal band carrying the selected entry, the band sliding to it.
void Ui::draw_list(const std::vector<Item> &list, Page p, float x, float y, float row_h, float band_w, float px,
                   bool emblem) {
  const float u = s_;
  const int sel = selection(p);
  float &anim = sel_anim_.try_emplace(p, static_cast<float>(sel)).first->second;
  const float dt = std::clamp(now_ - last_now_, 0.0f, 0.1f);
  anim += (static_cast<float>(sel) - anim) * (1 - std::exp(-dt * 16));
  const float shake = now_ - shake_t0_ < 0.3f ? std::sin((now_ - shake_t0_) * 60) * 7 * u * (1 - (now_ - shake_t0_) / 0.3f) : 0;
  // The band.
  {
    const float by = y + anim * row_h, e = ease(t() / 0.45f);
    const float bw = band_w * e;
    fill_gradient_v(r_, {0, by + 6 * u, bw, row_h - 12 * u}, rgb(0x7d999b, 0.95f), rgb(kTealDark, 0.95f));
    fill_rect(r_, {0, by + 6 * u, bw, std::max(1.0f, 1.5f * u)}, rgb(0xb9cfcf, 0.6f));
    fill_rect(r_, {bw - 4 * u, by + 6 * u, 4 * u, row_h - 12 * u}, rgb(kCrimson, e));
    int ew = 0, eh = 0;
    if (emblem && art_.get("emblem", &ew, &eh)) {
      const int k = std::max(1, static_cast<int>(std::floor((row_h - 6 * u) / static_cast<float>(eh))));
      draw_piece("emblem", x - 26 * u - static_cast<float>(ew * k) / 2, by + (row_h - static_cast<float>(eh * k)) / 2,
                 k, e, false);
    } else if (emblem) {
      fill_circle(r_, x - 26 * u - 18 * u, by + row_h / 2, 15 * u, rgb(kPaleRose, 0.9f * e));
      fill_circle(r_, x - 26 * u - 18 * u, by + row_h / 2, 7 * u, rgb(kCrimson, 0.9f * e));
    }
  }
  for (size_t i = 0; i < list.size(); ++i) {
    const Item &it = list[i];
    const float e = ease((t() - 0.04f * static_cast<float>(i)) / 0.45f);
    const bool on = static_cast<int>(i) == sel;
    const float ry = y + static_cast<float>(i) * row_h, cy = ry + row_h / 2;
    const float xx = x + (1 - e) * -50 * u + (on ? 10 * u + shake : 0);
    const bool locked = it.kind == K::kLocked;
    const float a = (locked ? 0.42f : on ? 1.0f : 0.74f) * e;
    const float end = text_mid(text_, tr(it.label), xx, cy, on ? Weight::kBold : Weight::kRegular, px, rgb(kCream, a));
    if (locked) {
      padlock(r_, end + 18 * u, cy - 6 * u, u, rgb(kCream, 0.5f * e));
      const float tw = text_.width(tr(S::kLater), Weight::kBold, 17 * u);
      fill_rounded(r_, {end + 44 * u, cy - 14 * u, tw + 20 * u, 28 * u}, 14 * u, rgb(kCream, 0.12f * e));
      text_mid(text_, tr(S::kLater), end + 54 * u, cy, Weight::kBold, 17 * u, rgb(kCream, 0.6f * e));
    }
    hits_.push_back({{0, ry, std::max(band_w, end - 0 + 160 * u), row_h}, 0, static_cast<int>(i)});
  }
}

void Ui::draw_title(const UiState &st) {
  const float u = s_, W = static_cast<float>(W_), H = static_cast<float>(H_);
  draw_backdrop(0);
  const float art_a = art_.ok() ? ease((now_ - art_.appeared_at) / 0.9f) : 0.0f;
  const float e = ease(t() / 0.7f);
  const float left = std::round(150 * u);

  // The Rose sisters, at a whole-number scale on the right, over a pale rose light and the gold light below.
  {
    const float k = piece_scale("sisters", W * 0.42f, H * 0.80f);
    int w = 0, h = 0;
    if (k > 0 && art_.get("sisters", &w, &h)) {
      const float dw = static_cast<float>(w) * k, dh = static_cast<float>(h) * k;
      const float cx = W - 130 * u - dw / 2 + (1 - e) * 70 * u + std::sin(now_ * 0.11f) * 4 * u;
      const float top = H - dh;  // standing on the screen's lower edge, where the game's picture is cut
      fill_glow(r_, cx, top + dh * 0.42f, dw * 0.85f, rgb(kPaleRose, 0.22f * art_a));
      fill_glow(r_, cx - dw * 0.2f, H + 40 * u, dw * 0.9f, rgb(kGold, 0.30f * art_a));
      draw_piece("sisters", cx, top, static_cast<int>(k), art_a * e, true);
    } else {
      // Before the art: the rose as type, large and pale.
      const float px = std::round(H * 0.34f);
      text_.draw("薔", W - 160 * u - px, H * 0.47f, Weight::kDisplay, px, rgb(kPaleRose, 0.14f * e));
      text_.draw("薇", W - 160 * u - px, H * 0.47f + px, Weight::kDisplay, px, rgb(kPaleRose, 0.14f * e));
    }
  }

  // The logo, or the title in type until the art is there.
  float y = 96 * u;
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
  // A small line under it: the game and the program.
  {
    const std::string line = st.game ? std::string(language() == Lang::kJa ? st.game->subtitle_ja : st.game->subtitle_en)
                                     : std::string();
    fill_rect(r_, {left, y + 18 * u, 44 * u, std::max(1.0f, 2 * u)}, rgb(kGold, 0.95f * e));
    text_.draw("ROSE GARDEN" + (line.empty() ? "" : "   ·   " + line), left + 60 * u, y + 26 * u, Weight::kBold,
               19 * u, rgb(kCream, 0.78f * e), 0.22f);
  }

  const std::vector<Item> list = items(Page::kTitle);
  const float row_h = 70 * u, list_y = std::max(y + 70 * u, 400 * u);
  draw_list(list, Page::kTitle, left + 44 * u, list_y, row_h, left + 560 * u, 42 * u, true);
  const int sel = selection(Page::kTitle);
  draw_note(tr(list[static_cast<size_t>(sel)].note), left + 44 * u, list_y + row_h * 7 + 46 * u, 640 * u);

  // The board's state, small, top right.
  {
    std::string status;
    SDL_FColor dot = rgb(0x7fd1b9);
    if (st.art_progress >= 0) {
      status = std::string(tr(S::kArtMaking)) + "  " + std::to_string(static_cast<int>(st.art_progress * 100)) + "%";
      dot = rgb(kGold);
    } else if (st.machine_running) {
      status = tr(st.game_drawn ? S::kReadyNote : S::kBootingNote);
      if (!st.game_drawn) dot = rgb(kGold);
    }
    if (!status.empty()) {
      const float px = 21 * u, tw = text_.width(status, Weight::kRegular, px);
      const float x = W - 140 * u - tw, cy = 70 * u;
      const float pulse = 0.65f + 0.35f * std::sin(now_ * 3.0f);
      fill_circle(r_, x - 20 * u, cy, 6 * u, with_a(dot, pulse * e));
      text_mid(text_, status, x, cy, Weight::kRegular, px, rgb(kCream, 0.8f * e));
    }
  }
  draw_keys({{cap(Nav::kConfirm), tr(S::kSelect)}, {cap(Nav::kBack), tr(S::kGamesKey)}});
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

void Ui::draw_pause(const UiState &st) {
  const float u = s_, W = static_cast<float>(W_), H = static_cast<float>(H_);
  const float e = ease(t() / 0.4f);
  draw_frozen_game(st, 0.25f + 0.2f * e);
  // The panel: deep navy from the left edge, a crimson rule at its edge.
  const float pw = std::min(620 * u, std::max(520 * u, st.game_rect.x - 10 * u)) * (0.6f + 0.4f * e);
  fill_gradient_h(r_, {0, 0, pw, H}, rgb(kDeepNavy, 0.94f), rgb(kNavy, 0.90f));
  fill_rect(r_, {pw - 3 * u, 0, 3 * u, H}, rgb(kCrimson, 0.9f * e));
  fill_gradient_h(r_, {pw, 0, 60 * u, H}, rgb(0x000000, 0.35f * e), rgb(0x000000, 0));
  const float left = 120 * u;
  // The title on the grey-teal band.
  {
    const float by = 120 * u, bh = 104 * u;
    fill_gradient_v(r_, {0, by, (pw - 3 * u) * e, bh}, rgb(0x7d999b, 0.95f), rgb(kTealDark, 0.95f));
    fill_rect(r_, {0, by, (pw - 3 * u) * e, std::max(1.0f, 1.5f * u)}, rgb(0xb9cfcf, 0.55f));
    text_mid(text_, tr(S::kPaused), left - (1 - e) * 40 * u, by + bh / 2 + 2 * u, Weight::kDisplay, 60 * u,
             rgb(kCream, e));
    fill_rect(r_, {left, by - 34 * u, 44 * u, std::max(1.0f, 2 * u)}, rgb(kGold, 0.95f * e));
    text_.draw("ROSE GARDEN", left + 60 * u, by - 26 * u, Weight::kBold, 19 * u, rgb(kCream, 0.75f * e), 0.34f);
  }
  const std::vector<Item> list = items(Page::kPause);
  const float row_h = 66 * u, ly = 290 * u;
  // Without a band reaching past the panel: the band ends at the panel's edge.
  draw_list(list, Page::kPause, left, ly, row_h, pw - 3 * u, 36 * u, false);
  draw_note(tr(list[static_cast<size_t>(selection(Page::kPause))].note), left, ly + row_h * 7 + 44 * u,
            pw - left - 50 * u);
  // Right of the game, the logo small, if there is room.
  {
    const float room = W - (st.game_rect.x + st.game_rect.w);
    const float k = piece_scale("logo", room - 120 * u, 160 * u);
    int w = 0, h = 0;
    if (k > 0 && room > 300 * u && art_.get("logo", &w, &h)) {
      const float cx = st.game_rect.x + st.game_rect.w + room / 2;
      draw_piece("logo", cx, 110 * u, static_cast<int>(k), 0.9f * e, true);
      const std::string s = tr(S::kFrozen);
      const float px = 21 * u;
      text_.draw(s, cx - text_.width(s, Weight::kRegular, px) / 2, 110 * u + static_cast<float>(h) * k + 50 * u,
                 Weight::kRegular, px, rgb(kCream, 0.7f * e));
    }
  }
  // Inside the panel, in line with the list.
  draw_keys({{cap(Nav::kConfirm), tr(S::kSelect)}, {cap(Nav::kBack), tr(S::kResume)}}, 120, 32);
}

void Ui::draw_restarting(const UiState &st) {
  const float u = s_, W = static_cast<float>(W_), H = static_cast<float>(H_);
  draw_frozen_game(st, 0.6f);
  const float e = ease(t() / 0.4f);
  const float cw = 860 * u, ch = 300 * u, x = (W - cw) / 2, y = (H - ch) / 2;
  fill_rounded(r_, {x, y, cw, ch}, 18 * u, rgb(kDeepNavy, 0.94f * e));
  fill_rounded(r_, {x, y, 6 * u, ch}, 3 * u, rgb(kCrimson, e));
  text_.draw(tr(S::kRestarting), x + 60 * u, y + 100 * u, Weight::kDisplay, 50 * u, rgb(kCream, e));
  float yy = y + 160 * u;
  for (const std::string &l : text_.wrap(tr(S::kRestartingNote), Weight::kRegular, 25 * u, cw - 120 * u)) {
    text_.draw(l, x + 60 * u, yy, Weight::kRegular, 25 * u, rgb(kCream, 0.78f * e));
    yy += 38 * u;
  }
  const float bw = cw - 120 * u, by = y + ch - 50 * u;
  fill_rounded(r_, {x + 60 * u, by, bw, 8 * u}, 4 * u, rgb(kCream, 0.15f * e));
  fill_rounded(r_, {x + 60 * u, by, bw * clamp01(st.restart_progress), 8 * u}, 4 * u, rgb(kGold, e));
}

void Ui::draw_rows(const std::vector<Item> &list, float x, float y, float w, float row_h) {
  const float u = s_;
  const int sel = selection(Page::kSettings);
  float &anim = sel_anim_.try_emplace(Page::kSettings, static_cast<float>(sel)).first->second;
  const float dt = std::clamp(now_ - last_now_, 0.0f, 0.1f);
  anim += (static_cast<float>(sel) - anim) * (1 - std::exp(-dt * 16));
  const float shake = now_ - shake_t0_ < 0.3f ? std::sin((now_ - shake_t0_) * 60) * 6 * u * (1 - (now_ - shake_t0_) / 0.3f) : 0;
  const float pad = 26 * u;
  // The panel, and the band on the selected row.
  fill_rounded(r_, {x, y, w, row_h * static_cast<float>(list.size()) + 2 * pad}, 16 * u, rgb(kDeepNavy, 0.78f));
  {
    const float by = y + pad + anim * row_h;
    fill_gradient_v(r_, {x, by, w, row_h}, rgb(0x7d999b, 0.92f), rgb(kTealDark, 0.92f));
    fill_rect(r_, {x, by, 5 * u, row_h}, rgb(kCrimson, 1));
  }
  for (size_t i = 0; i < list.size(); ++i) {
    const Item &it = list[i];
    const bool on = static_cast<int>(i) == sel;
    const float ry = y + pad + static_cast<float>(i) * row_h, cy = ry + row_h / 2;
    const float e = ease((t() - 0.03f * static_cast<float>(i)) / 0.4f);
    const bool locked = it.kind == K::kLocked;
    const float a = (locked ? 0.45f : on ? 1.0f : 0.82f) * e;
    const float lx = x + 40 * u + (on ? shake : 0);
    if (i) fill_rect(r_, {x + 30 * u, ry, w - 60 * u, 1}, rgb(kCream, 0.07f));
    text_mid(text_, tr(it.label), lx, cy, on ? Weight::kBold : Weight::kRegular, 31 * u, rgb(kCream, a));
    hits_.push_back({{x, ry, w, row_h}, 0, static_cast<int>(i)});
    const float rx = x + w - 40 * u;  // values end here
    const float vpx = 28 * u;
    switch (it.kind) {
      case K::kChoice: {
        const std::string v = row_value(it.label);
        const float vw = text_.width(v, Weight::kBold, vpx);
        const float arrows = on ? 1.0f : 0.35f;
        text_mid(text_, "‹", rx - vw - 46 * u, cy, Weight::kBold, 34 * u, rgb(kGold, arrows * e));
        text_mid(text_, v, rx - vw - 14 * u, cy, Weight::kBold, vpx, rgb(kCream, a));
        text_mid(text_, "›", rx, cy, Weight::kBold, 34 * u, rgb(kGold, arrows * e));
        hits_.push_back({{rx - vw - 60 * u, ry, 40 * u, row_h}, 2, static_cast<int>(i)});
        hits_.push_back({{rx - 10 * u, ry, 40 * u, row_h}, 3, static_cast<int>(i)});
        break;
      }
      case K::kToggle: {
        const bool v = it.id == kIdFullscreen ? set_.fullscreen : set_.interface_sounds;
        const float tw = 74 * u, th = 38 * u, tx = rx - tw;
        fill_rounded(r_, {tx, cy - th / 2, tw, th}, th / 2, v ? rgb(kCrimson, e) : rgb(kCream, 0.18f * e));
        fill_circle(r_, v ? tx + tw - th / 2 : tx + th / 2, cy, th / 2 - 5 * u, rgb(kCream, e));
        const std::string label = tr(v ? S::kOn : S::kOff);
        text_mid(text_, label, tx - 18 * u - text_.width(label, Weight::kRegular, 24 * u), cy, Weight::kRegular,
                 24 * u, rgb(kCream, 0.8f * a));
        break;
      }
      case K::kSlider: {
        const std::string v = std::to_string(set_.master_volume) + "%";
        const float vw = 86 * u, tw = 320 * u, tx = rx - vw - tw;
        const float f = static_cast<float>(set_.master_volume) / 100.0f;
        fill_rounded(r_, {tx, cy - 4 * u, tw, 8 * u}, 4 * u, rgb(kCream, 0.18f * e));
        fill_rounded(r_, {tx, cy - 4 * u, tw * f, 8 * u}, 4 * u, rgb(kPaleRose, e));
        fill_circle(r_, tx + tw * f, cy, (on ? 13 : 10) * u, rgb(kGold, e));
        text_mid(text_, v, rx - text_.width(v, Weight::kBold, vpx), cy, Weight::kBold, vpx, rgb(kCream, a));
        hits_.push_back({{tx - 10 * u, ry, tw + 20 * u, row_h}, 5, static_cast<int>(i)});
        break;
      }
      case K::kLink: text_mid(text_, "›", rx, cy, Weight::kBold, 38 * u, rgb(kGold, (on ? 1.0f : 0.5f) * e)); break;
      case K::kAction:
        if (it.id == kIdDataFolder && st_) {
          const std::string path = elide_mid(text_, st_->data_dir, Weight::kRegular, 22 * u, w * 0.45f);
          text_mid(text_, path, rx - text_.width(path, Weight::kRegular, 22 * u), cy, Weight::kRegular, 22 * u,
                   rgb(kCream, 0.62f * e));
        } else {
          text_mid(text_, "›", rx, cy, Weight::kBold, 38 * u, rgb(kGold, (on ? 1.0f : 0.5f) * e));
        }
        break;
      case K::kLocked: {
        const float tw = text_.width(tr(S::kLater), Weight::kBold, 18 * u);
        fill_rounded(r_, {rx - tw - 22 * u, cy - 15 * u, tw + 22 * u, 30 * u}, 15 * u, rgb(kCream, 0.12f * e));
        text_mid(text_, tr(S::kLater), rx - tw - 11 * u, cy, Weight::kBold, 18 * u, rgb(kCream, 0.6f * e));
        padlock(r_, rx - tw - 52 * u, cy - 6 * u, u, rgb(kCream, 0.5f * e));
        break;
      }
    }
  }
}

// The default buttons: keycaps for the keyboard and the pad, side by side, and a drawing of a pad above.
void Ui::draw_pad(float cx, float cy, float e) {
  // A pad, drawn as one shape: grips and body in one colour, a soft shadow under it, the d-pad, the four face
  // buttons in a diamond in their usual colours, Back, Guide and Start, and the two sticks.
  const float u = s_, bw = 400 * u, bh = 170 * u;
  const SDL_FColor body = rgb(0x2a3358, e), shade = rgb(0x000000, 0.28f * e);
  fill_circle(r_, cx - bw * 0.32f, cy + 58 * u, 76 * u, shade);
  fill_circle(r_, cx + bw * 0.32f, cy + 58 * u, 76 * u, shade);
  fill_rounded(r_, {cx - bw / 2, cy - bh / 2 + 12 * u, bw, bh}, 80 * u, shade);
  fill_circle(r_, cx - bw * 0.32f, cy + 44 * u, 76 * u, body);
  fill_circle(r_, cx + bw * 0.32f, cy + 44 * u, 76 * u, body);
  fill_rounded(r_, {cx - bw / 2, cy - bh / 2, bw, bh}, 80 * u, body);
  fill_rounded(r_, {cx - bw / 2 + 40 * u, cy - bh / 2 + 6 * u, bw - 80 * u, 26 * u}, 13 * u, rgb(kCream, 0.05f * e));
  const float dx = cx - bw * 0.30f, dy = cy - 12 * u;
  fill_rounded(r_, {dx - 34 * u, dy - 11 * u, 68 * u, 22 * u}, 5 * u, rgb(kCream, 0.85f * e));
  fill_rounded(r_, {dx - 11 * u, dy - 34 * u, 22 * u, 68 * u}, 5 * u, rgb(kCream, 0.85f * e));
  const float fx = cx + bw * 0.30f, fy = cy - 12 * u, d = 30 * u;
  struct Face {
    float ox, oy;
    const char *l;
    uint32_t c;
  } faces[4] = {{0, d, "A", kCrimson}, {d, 0, "B", 0xc08a2e}, {-d, 0, "X", kTealDark}, {0, -d, "Y", kViolet}};
  for (const Face &f : faces) {
    fill_circle(r_, fx + f.ox, fy + f.oy, 17 * u, rgb(f.c, e));
    text_mid(text_, f.l, fx + f.ox - text_.width(f.l, Weight::kBold, 18 * u) / 2, fy + f.oy, Weight::kBold, 18 * u,
             rgb(kCream, e));
  }
  fill_rounded(r_, {cx - 56 * u, cy - 36 * u, 34 * u, 14 * u}, 7 * u, rgb(kCream, 0.55f * e));
  fill_rounded(r_, {cx + 22 * u, cy - 36 * u, 34 * u, 14 * u}, 7 * u, rgb(kCream, 0.55f * e));
  fill_circle(r_, cx, cy - 29 * u, 12 * u, rgb(kCream, 0.22f * e));
  for (const float sx : {cx - 72 * u, cx + 72 * u}) {
    fill_circle(r_, sx, cy + 46 * u, 30 * u, rgb(0x1b2244, e));
    fill_circle(r_, sx, cy + 46 * u, 21 * u, rgb(0x343e68, e));
  }
}

void Ui::draw_controls_table(float x, float y, float w, bool with_pad) {
  const float u = s_;
  const float e = ease((t() - 0.1f) / 0.5f);
  float yy = y;
  if (with_pad) {
    draw_pad(x + w / 2, y + 120 * u, e);
    yy = y + 300 * u;
  }
  struct Row {
    S action;
    std::vector<const char *> keys;
    std::vector<const char *> pad;
  };
  const Row rows[] = {
      {S::kActMove, {"↑", "↓", "←", "→"}, {L("D-pad", "十字キー"), L("L stick", "左スティック")}},
      {S::kActShot, {"Z"}, {"A"}},
      {S::kActBomb, {"X"}, {"B"}},
      {S::kActC, {"C"}, {"X"}},
      {S::kActD, {"V"}, {"Y"}},
      {S::kActStart, {"1"}, {"Start"}},
      {S::kActCoin, {"5"}, {"Back"}},
      {S::kActMenu, {"Esc"}, {L("Guide", "ガイド"), "R3"}},
  };
  const float row_h = 50 * u, c1 = x + 20 * u, c2 = x + w * 0.36f, c3 = x + w * 0.68f;
  fill_rounded(r_, {x, yy, w, row_h * (std::size(rows) + 1) + 30 * u}, 16 * u, rgb(kDeepNavy, 0.78f * e));
  text_mid(text_, tr(S::kKeyboard), c2, yy + 38 * u, Weight::kBold, 20 * u, rgb(kGold, e), 0.08f);
  text_mid(text_, tr(S::kGamepad), c3, yy + 38 * u, Weight::kBold, 20 * u, rgb(kGold, e), 0.08f);
  yy += row_h + 14 * u;
  auto caps = [&](const std::vector<const char *> &list, float cx, float cy) {
    for (const char *k : list) {
      const float px = 19 * u, cw = std::max(38 * u, text_.width(k, Weight::kBold, px) + 22 * u), ch = 36 * u;
      fill_rounded(r_, {cx, cy - ch / 2, cw, ch}, 7 * u, rgb(kTeal, 0.95f * e));
      text_mid(text_, k, cx + (cw - text_.width(k, Weight::kBold, px)) / 2, cy, Weight::kBold, px, rgb(kCream, e));
      cx += cw + 8 * u;
    }
  };
  for (const Row &row : rows) {
    const float cy = yy + row_h / 2;
    text_mid(text_, tr(row.action), c1 + 10 * u, cy, Weight::kRegular, 25 * u, rgb(kCream, 0.9f * e));
    caps(row.keys, c2, cy);
    caps(row.pad, c3, cy);
    yy += row_h;
  }
  const std::string p2 = L("Player 2: R F D G to move, A S Q W, 2 start, 6 coin, or the second pad. F11 full screen.",
                           "2P：R F D G で移動、A S Q W、2 でスタート、6 でコイン、または 2 台目のパッド。F11 でフルスクリーン。");
  float ny = yy + 52 * u;
  for (const std::string &l : text_.wrap(p2, Weight::kRegular, 21 * u, w)) {
    text_.draw(l, x, ny, Weight::kRegular, 21 * u, rgb(kCream, 0.6f * e));
    ny += 32 * u;
  }
}

void Ui::draw_settings(const UiState &st) {
  const float u = s_, W = static_cast<float>(W_), H = static_cast<float>(H_);
  if (covers_game())
    draw_frozen_game(st, 1.0f), fill_rect(r_, {0, 0, W, H}, rgb(kDeepNavy, 0.35f));
  else
    draw_backdrop(0.18f);
  const float left = std::round(140 * u);
  draw_header(tr(S::kSettings), 170 * u);
  // The tabs, on a rule; the current one carried by the band's colour beneath it.
  float tx = left;
  const float ty = 246 * u;
  {
    const float capw = 0;
    (void)capw;
    const std::string lb = cap(Nav::kPrevTab), rb = cap(Nav::kNextTab);
    fill_rect(r_, {left, ty + 30 * u, W - 2 * left, 1}, rgb(kCream, 0.18f));
    for (int i = 0; i < 5; ++i) {
      const std::string name = tr(kTabs[i]);
      const bool on = i == tab_;
      const float px = 30 * u, tw = text_.width(name, on ? Weight::kBold : Weight::kRegular, px);
      if (on) {
        fill_rounded(r_, {tx - 18 * u, ty - 26 * u, tw + 36 * u, 52 * u}, 10 * u, rgb(kTeal, 0.95f));
        fill_rect(r_, {tx - 18 * u, ty + 28 * u, tw + 36 * u, 3 * u}, rgb(kCrimson));
      }
      text_mid(text_, name, tx, ty, on ? Weight::kBold : Weight::kRegular, px, rgb(kCream, on ? 1.0f : 0.66f));
      hits_.push_back({{tx - 18 * u, ty - 26 * u, tw + 36 * u, 56 * u}, 1, i});
      tx += tw + 62 * u;
    }
    // Which keys change the page.
    const float px = 19 * u;
    const float cw = std::max(44 * u, text_.width(lb, Weight::kBold, px) + 20 * u);
    float kx = tx + 10 * u;
    for (const std::string &k : {lb, rb}) {
      const float w2 = std::max(cw, text_.width(k, Weight::kBold, px) + 20 * u);
      fill_rounded(r_, {kx, ty - 17 * u, w2, 34 * u}, 7 * u, rgb(kCream, 0.14f));
      text_mid(text_, k, kx + (w2 - text_.width(k, Weight::kBold, px)) / 2, ty, Weight::kBold, px, rgb(kCream, 0.8f));
      hits_.push_back({{kx, ty - 17 * u, w2, 34 * u}, 4,
                       static_cast<int>(k == lb ? Nav::kPrevTab : Nav::kNextTab)});
      kx += w2 + 8 * u;
    }
  }
  const std::vector<Item> list = items(Page::kSettings);
  const float pw = std::min(940 * u, W * 0.52f), py = 330 * u, row_h = 70 * u;
  draw_rows(list, left, py, pw, row_h);
  const int sel = std::min(selection(Page::kSettings), static_cast<int>(list.size()) - 1);
  if (sel >= 0) {
    const float ny = py + row_h * static_cast<float>(list.size()) + 52 * u + 40 * u;
    draw_note(tr(list[static_cast<size_t>(sel)].note), left + 6 * u, ny, pw - 20 * u);
  }
  // Right of the rows: the tab's picture, or the controls.
  const float rx = left + pw + 80 * u, rw = W - rx - 120 * u, ry = 330 * u, rh = H - ry - 130 * u;
  const float e = ease((t() - 0.1f) / 0.6f);
  const float art_a = art_.ok() ? ease((now_ - art_.appeared_at) / 0.9f) : 0.0f;
  if (tab_ == 2) {
    draw_controls_table(rx, ry - 20 * u, std::min(rw, 640 * u), false);
  } else {
    const char *piece = tab_ == 0 ? "sky" : tab_ == 1 ? "metal_rose" : tab_ == 3 ? "card" : "silhouettes";
    const float k = piece_scale(piece, rw, rh);
    int w = 0, h = 0;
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

void Ui::draw_about(const UiState &st) {
  const float u = s_, W = static_cast<float>(W_), H = static_cast<float>(H_);
  if (covers_game())
    draw_frozen_game(st, 1.0f), fill_rect(r_, {0, 0, W, H}, rgb(kDeepNavy, 0.4f));
  else
    draw_backdrop(0.25f);
  const float left = std::round(140 * u);
  draw_header(tr(S::kAboutTitle), 170 * u);
  const float e = ease((t() - 0.05f) / 0.5f);
  // Left: what the program is.
  const float lw = std::min(640 * u, W * 0.34f);
  float y = 270 * u;
  for (const S para : {S::kAboutLead, S::kAboutBuild, S::kAboutNoData}) {
    for (const std::string &l : text_.wrap(tr(para), Weight::kRegular, 26 * u, lw)) {
      text_.draw(l, left, y, Weight::kRegular, 26 * u, rgb(kCream, (para == S::kAboutLead ? 0.95f : 0.74f) * e));
      y += 40 * u;
    }
    y += 22 * u;
  }
  {
    const float k = piece_scale("silhouettes", lw, H - y - 140 * u);
    int w = 0, h = 0;
    const float art_a = art_.ok() ? ease((now_ - art_.appeared_at) / 0.9f) : 0.0f;
    if (k > 0 && art_.get("silhouettes", &w, &h) && y + static_cast<float>(h) * std::min(k, 2.0f) < H - 110 * u)
      draw_piece("silhouettes", left + static_cast<float>(w) * std::min(k, 2.0f) / 2, H - 110 * u - static_cast<float>(h) * std::min(k, 2.0f),
                 static_cast<int>(std::min(k, 2.0f)), art_a * e, true);
  }
  // Right: the licences, scrolled.
  const float px = left + lw + 90 * u, pw = W - px - 120 * u, py = 230 * u, ph = H - py - 120 * u;
  fill_rounded(r_, {px, py, pw, ph}, 16 * u, rgb(kDeepNavy, 0.86f * e));
  text_.draw(tr(S::kAboutLicences), px + 40 * u, py + 56 * u, Weight::kBold, 28 * u, rgb(kGold, e));
  const float tx = px + 40 * u, tw = pw - 100 * u, top = py + 84 * u, bottom = py + ph - 26 * u;
  const float body = 21 * u, line_h = 31 * u;
  if (legal_wrap_w_ != tw || legal_lang_ != language()) {
    legal_wrap_w_ = tw;
    legal_lang_ = language();
    legal_lines_.clear();
    std::string text = legal_.empty() ? std::string(tr(S::kAboutMissing)) : legal_;
    // Light Markdown: the files are wrapped by hand, so a line that does not start a heading, a bullet or a
    // numbered clause continues the one before it. Headings (style 1), bullets (2), text (0); blank lines kept.
    std::vector<std::pair<int, std::string>> blocks;
    size_t at = 0;
    while (at <= text.size()) {
      size_t nl = text.find('\n', at);
      if (nl == std::string::npos) nl = text.size();
      std::string line = text.substr(at, nl - at);
      at = nl + 1;
      if (!line.empty() && line.back() == '\r') line.pop_back();
      size_t lead = 0;
      while (lead < line.size() && line[lead] == ' ') ++lead;
      line.erase(0, lead);
      if (line.empty()) {
        blocks.push_back({0, ""});
        continue;
      }
      int style = 0;
      if (line[0] == '#') {
        style = 1;
        while (!line.empty() && (line[0] == '#' || line[0] == ' ')) line.erase(0, 1);
      } else if (line.rfind("- ", 0) == 0) {
        style = 2;
        line.erase(0, 2);
      }
      const bool numbered = line.size() > 2 && line[0] >= '0' && line[0] <= '9' && line[1] == '.';
      if (style == 0 && !numbered && !blocks.empty() && !blocks.back().second.empty() && blocks.back().first != 1) {
        blocks.back().second += " " + line;
        continue;
      }
      blocks.push_back({style, line});
    }
    for (const auto &[style, line] : blocks) {
      std::string clean;
      for (size_t i = 0; i < line.size(); ++i) {
        if (line[i] == '*' || line[i] == '`') continue;
        clean += line[i];
      }
      if (clean.empty()) {
        if (legal_lines_.empty() || !legal_lines_.back().second.empty()) legal_lines_.push_back({0, ""});
        continue;
      }
      const Weight w = style == 1 ? Weight::kBold : Weight::kRegular;
      const auto wrapped = text_.wrap(clean, w, style == 1 ? 24 * u : body, style == 2 ? tw - 30 * u : tw);
      for (size_t k = 0; k < wrapped.size(); ++k) legal_lines_.push_back({k == 0 ? style : (style == 2 ? 3 : style), wrapped[k]});
    }
  }
  const float content = static_cast<float>(legal_lines_.size()) * line_h;
  scroll_max_ = std::max(0.0f, content - (bottom - top) + 20 * u);
  scroll_ = std::clamp(scroll_, 0.0f, scroll_max_);
  const float dt = std::clamp(now_ - last_now_, 0.0f, 0.1f);
  scroll_anim_ += (scroll_ - scroll_anim_) * (1 - std::exp(-dt * 14));
  const SDL_Rect clip{static_cast<int>(px), static_cast<int>(top), static_cast<int>(pw), static_cast<int>(bottom - top)};
  SDL_SetRenderClipRect(r_, &clip);
  float ly = top + line_h - scroll_anim_;
  for (const auto &[style, l] : legal_lines_) {
    if (ly > top - line_h && ly < bottom + line_h) {
      if (style == 1)
        text_.draw(l, tx, ly + 4 * u, Weight::kBold, 24 * u, rgb(kCream, e));
      else if (style == 2 || style == 3) {
        if (style == 2) fill_circle(r_, tx + 8 * u, ly - 7 * u, 3.5f * u, rgb(kGold, e));
        text_.draw(l, tx + 30 * u, ly, Weight::kRegular, body, rgb(kCream, 0.8f * e));
      } else {
        text_.draw(l, tx, ly, Weight::kRegular, body, rgb(kCream, 0.8f * e));
      }
    }
    ly += line_h;
  }
  SDL_SetRenderClipRect(r_, nullptr);
  // Fades at the panel's top and foot, and the scroll bar.
  if (scroll_max_ > 0) {
    const float track = bottom - top, thumb = std::max(40 * u, track * (bottom - top) / content);
    const float at = top + (track - thumb) * (scroll_anim_ / scroll_max_);
    fill_rounded(r_, {px + pw - 26 * u, top, 6 * u, track}, 3 * u, rgb(kCream, 0.10f * e));
    fill_rounded(r_, {px + pw - 26 * u, at, 6 * u, thumb}, 3 * u, rgb(kGold, 0.85f * e));
  }
  draw_keys({{"↑↓", tr(S::kScroll)}, {cap(Nav::kBack), tr(S::kBack)}});
}

void Ui::draw_game_select(const UiState &st) {
  const float u = s_, W = static_cast<float>(W_);
  draw_backdrop(0.30f);
  draw_header(tr(S::kChooseGame), 170 * u);
  const auto list = games();
  const int sel = selection(Page::kGameSelect);
  float &anim = sel_anim_.try_emplace(Page::kGameSelect, static_cast<float>(sel)).first->second;
  const float dt = std::clamp(now_ - last_now_, 0.0f, 0.1f);
  anim += (static_cast<float>(sel) - anim) * (1 - std::exp(-dt * 14));
  // The card's picture area holds the 205 x 224 card art at twice its size.
  const float cw = 470 * u, ch = 680 * u, gap = 48 * u;
  const float total = cw * static_cast<float>(list.size()) + gap * static_cast<float>(list.size() - 1);
  const float x0 = (W - total) / 2, y0 = 240 * u;
  const float art_a = art_.ok() ? ease((now_ - art_.appeared_at) / 0.9f) : 0.0f;
  for (size_t i = 0; i < list.size(); ++i) {
    const GameDesc &g = list[i];
    const float e = ease((t() - 0.07f * static_cast<float>(i)) / 0.5f);
    const float near = clamp01(1 - std::abs(anim - static_cast<float>(i)));
    const bool on = static_cast<int>(i) == sel;
    const bool ready = g.playable && st.game == &g;
    const float x = x0 + static_cast<float>(i) * (cw + gap);
    const float y = y0 - near * 18 * u + (1 - e) * 60 * u;
    const float shake = on && now_ - shake_t0_ < 0.3f ? std::sin((now_ - shake_t0_) * 60) * 6 * u * (1 - (now_ - shake_t0_) / 0.3f) : 0;
    const SDL_FRect card{x + shake, y, cw, ch};
    // Shadow, body, and the game's accent around the selected card.
    fill_rounded(r_, {card.x + 8 * u, card.y + 22 * u, cw, ch}, 22 * u, rgb(0x000000, 0.35f * e));
    fill_rounded(r_, card, 20 * u, rgb(kDeepNavy, 0.92f * e));
    if (near > 0.01f) stroke_rounded(r_, card, 20 * u, 3 * u, rgb(g.accent, near * e));
    hits_.push_back({card, 6, static_cast<int>(i)});
    // The art: the game's own when it is there, else its ground colour and its mark in type.
    const SDL_FRect art{card.x + 30 * u, card.y + 30 * u, cw - 60 * u, 448 * u};
    int w = 0, h = 0;
    if (ready && art_.get("card", &w, &h)) {
      const float k = std::max(1.0f, std::floor(std::min(art.w / static_cast<float>(w), art.h / static_cast<float>(h))));
      fill_rect(r_, art, rgb(g.ground, e));
      draw_piece("card", art.x + art.w / 2, art.y + (art.h - static_cast<float>(h) * k) / 2, static_cast<int>(k),
                 art_a * e, false);
    } else {
      fill_gradient_v(r_, art, rgb(g.ground, e), rgb(kDeepNavy, e));
      const char *mark = g.id == std::string("ibarablk") ? "黒" : g.id == std::string("pinkswts") ? "桃" : "薔";
      const float px = 250 * u, mw = text_.width(mark, Weight::kDisplay, px);
      text_mid(text_, mark, art.x + (art.w - mw) / 2, art.y + art.h / 2, Weight::kDisplay, px,
               rgb(g.accent, 0.35f * e));
    }
    // Words.
    const bool ja = language() == Lang::kJa;
    float ty = art.y + art.h + 52 * u;
    const std::string title = ja ? g.title_ja : g.title_en;
    const float tpx = text_.width(title, Weight::kDisplay, 36 * u) > cw - 60 * u ? 28 * u : 36 * u;
    text_.draw(elide_end(text_, title, Weight::kDisplay, tpx, cw - 60 * u), card.x + 30 * u, ty, Weight::kDisplay, tpx,
               rgb(kCream, (g.playable ? 1.0f : 0.6f) * e));
    // Under it, the title in the other language, then the maker and year, each on its own line.
    ty += 34 * u;
    text_.draw(elide_end(text_, ja ? g.title_en : g.title_ja, Weight::kRegular, 20 * u, cw - 60 * u), card.x + 30 * u,
               ty, Weight::kRegular, 20 * u, rgb(kCream, 0.62f * e));
    ty += 28 * u;
    text_.draw(ja ? g.subtitle_ja : g.subtitle_en, card.x + 30 * u, ty, Weight::kRegular, 20 * u,
               rgb(kCream, 0.48f * e));
    ty += 42 * u;
    const std::string chip = tr(ready ? S::kCardReady : g.playable ? S::kCardNoSet : S::kCardLater);
    const float cpx = 19 * u, chw = text_.width(chip, Weight::kBold, cpx) + (ready ? 52 : 56) * u;
    fill_rounded(r_, {card.x + 30 * u, ty - 22 * u, chw, 38 * u}, 19 * u,
                 ready ? rgb(kTeal, e) : rgb(kCream, 0.1f * e));
    if (ready)
      check_mark(r_, card.x + 44 * u, ty - 4 * u, 0.85f * u, rgb(kCream, e));
    else
      padlock(r_, card.x + 44 * u, ty - 9 * u, u, rgb(kCream, 0.55f * e));
    text_mid(text_, chip, card.x + 30 * u + (ready ? 40 : 44) * u, ty - 3 * u, Weight::kBold, cpx,
             rgb(kCream, (ready ? 1.0f : 0.6f) * e));
  }
  const GameDesc &g = list[static_cast<size_t>(sel)];
  const std::string note = tr(g.playable && st.game == &g ? S::kCardNote : g.playable ? S::kCardNoSet : S::kCardLaterNote);
  const float nw = text_.width(note, Weight::kRegular, 26 * u);
  text_.draw(note, (W - nw) / 2, y0 + ch + 46 * u, Weight::kRegular, 26 * u, rgb(kCream, 0.74f));
  draw_keys({{cap(Nav::kConfirm), tr(S::kSelect)}, {cap(Nav::kBack), tr(S::kBack)}});
}

void Ui::draw_first_run(const UiState &st) {
  const float u = s_, W = static_cast<float>(W_), H = static_cast<float>(H_);
  const Page p = page();
  draw_backdrop(p == Page::kWelcome ? 0.0f : 0.15f);
  const float left = std::round(140 * u), e = ease(t() / 0.5f);
  const float art_a = art_.ok() ? ease((now_ - art_.appeared_at) / 0.9f) : 0.0f;
  // The steps, along the top.
  {
    const S names[4] = {S::kStepWelcome, S::kStepRomSet, S::kStepScreen, S::kStepControls};
    const int at = p == Page::kWelcome ? 0 : p == Page::kRomCheck ? 1 : p == Page::kOrientation ? 2 : 3;
    float x = left;
    const float cy = 84 * u;
    for (int i = 0; i < 4; ++i) {
      if (i == 1 && !st.game) continue;
      const bool done = i < at, now = i == at;
      const float r = 17 * u;
      if (done) {
        fill_circle(r_, x + r, cy, r, rgb(kGold, 0.95f));
        check_mark(r_, x + r - 8 * u, cy, 0.75f * u, rgb(kDeepNavy));
      } else {
        fill_circle(r_, x + r, cy, r, now ? rgb(kCrimson) : rgb(kCream, 0.14f));
        const std::string n = std::to_string(i + 1 - (!st.game && i > 1 ? 1 : 0));
        text_mid(text_, n, x + r - text_.width(n, Weight::kBold, 18 * u) / 2, cy, Weight::kBold, 18 * u,
                 rgb(kCream, now ? 1.0f : 0.6f));
      }
      const float end = text_mid(text_, tr(names[i]), x + 2 * r + 12 * u, cy, now ? Weight::kBold : Weight::kRegular,
                                 23 * u, rgb(kCream, now ? 1.0f : done ? 0.78f : 0.5f));
      x = end + 22 * u;
      if (i < 3) {
        fill_rect(r_, {x, cy, 50 * u, std::max(1.0f, 1.5f * u)}, rgb(kCream, 0.25f));
        x += 72 * u;
      }
    }
  }
  const float cw = std::min(820 * u, W * 0.46f);
  auto title_block = [&](const std::string &title, const std::string &lead, float y) {
    text_.draw(title, left - (1 - e) * 40 * u, y, Weight::kDisplay, 68 * u, rgb(kCream, e));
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
    const float k = piece_scale("sky", W * 0.40f, H * 0.66f);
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
    y = title_block(tr(S::kWelcomeTitle), tr(S::kWelcomeLead), y);
    y += 20 * u;
    for (const std::string &l : text_.wrap(tr(S::kWelcomeBody), Weight::kRegular, 26 * u, cw)) {
      text_.draw(l, left, y, Weight::kRegular, 26 * u, rgb(kCream, 0.7f * e));
      y += 40 * u;
    }
    if (st.art_progress >= 0) {
      y += 30 * u;
      text_.draw(tr(S::kWelcomeNoArt), left, y, Weight::kRegular, 22 * u, rgb(kGold, 0.85f));
      fill_rounded(r_, {left, y + 22 * u, 360 * u, 6 * u}, 3 * u, rgb(kCream, 0.15f));
      fill_rounded(r_, {left, y + 22 * u, 360 * u * st.art_progress, 6 * u}, 3 * u, rgb(kGold));
    }
  } else if (p == Page::kRomCheck && st.game) {
    float y = title_block(tr(S::kRomCheckTitle), tr(S::kRomCheckLead), 260 * u);
    y += 30 * u;
    const GameDesc &g = *st.game;
    const float rh = 64 * u, pad = 22 * u;
    fill_rounded(r_, {left, y, cw, rh * 4 + 2 * pad}, 16 * u, rgb(kDeepNavy, 0.80f * e));
    fill_rounded(r_, {left, y, 6 * u, rh * 4 + 2 * pad}, 3 * u, rgb(kTeal, e));
    for (int i = 0; i < 4; ++i) {
      const float cy = y + pad + rh * (static_cast<float>(i) + 0.5f);
      const float ei = ease((t() - 0.15f - 0.12f * static_cast<float>(i)) / 0.35f);
      if (i) fill_rect(r_, {left + 30 * u, cy - rh / 2, cw - 60 * u, 1}, rgb(kCream, 0.08f));
      fill_circle(r_, left + 52 * u, cy, 17 * u, rgb(kTeal, ei));
      check_mark(r_, left + 44 * u, cy, 0.75f * u, rgb(kCream, ei));
      text_mid(text_, g.files[i].name, left + 88 * u, cy, Weight::kBold, 28 * u, rgb(kGold, e));
      char info[64];
      const double mb = static_cast<double>(g.files[i].size) / (1024.0 * 1024.0);
      std::snprintf(info, sizeof info, "%.0f MB   CRC-32 %08x", mb, g.files[i].crc);
      text_mid(text_, info, left + 300 * u, cy, Weight::kRegular, 24 * u, rgb(kCream, 0.8f * e));
      const std::string ok = tr(S::kRomCheckOk);
      text_mid(text_, ok, left + cw - 36 * u - text_.width(ok, Weight::kBold, 22 * u), cy, Weight::kBold, 22 * u,
               rgb(0x9fe0c8, ei));
    }
    y += rh * 4 + 2 * pad + 50 * u;
    char set[96];
    std::snprintf(set, sizeof set, "%s", fmt(tr(S::kRomCheckRevision), g.mame_set).c_str());
    text_.draw(set, left, y, Weight::kBold, 24 * u, rgb(kCream, 0.85f * e));
    text_.draw(elide_mid(text_, st.set_path, Weight::kRegular, 22 * u, cw), left, y + 38 * u, Weight::kRegular, 22 * u,
               rgb(kCream, 0.55f * e));
    const float k = piece_scale("card", W - left - cw - 260 * u, H * 0.66f);
    if (k > 0) draw_piece("card", W - 150 * u - static_cast<float>(205) * k / 2 + (1 - e) * 50 * u, 200 * u,
                          static_cast<int>(k), art_a * e, true, true);
  } else if (p == Page::kOrientation) {
    float y = title_block(tr(S::kScreenTitle), tr(S::kScreenLead), 260 * u);
    y += 30 * u;
    const int sel = selection(Page::kOrientation);
    float &anim = sel_anim_.try_emplace(p, static_cast<float>(sel)).first->second;
    const float dt = std::clamp(now_ - last_now_, 0.0f, 0.1f);
    anim += (static_cast<float>(sel) - anim) * (1 - std::exp(-dt * 16));
    const float rh = 70 * u;
    fill_gradient_v(r_, {0, y + anim * rh + 5 * u, left + cw, rh - 10 * u}, rgb(0x7d999b, 0.95f), rgb(kTealDark, 0.95f));
    fill_rect(r_, {left + cw - 4 * u, y + anim * rh + 5 * u, 4 * u, rh - 10 * u}, rgb(kCrimson));
    for (int i = 0; i < 4; ++i) {
      const float cy = y + rh * (static_cast<float>(i) + 0.5f);
      const bool on = i == sel;
      // A small monitor in the way it stands.
      const bool side = i == 1 || i == 3;
      const float mw = (side ? 24 : 38) * u, mh = (side ? 38 : 24) * u;
      stroke_rounded(r_, {left + 40 * u - mw / 2, cy - mh / 2, mw, mh}, 4 * u, 2.5f * u, rgb(kCream, on ? 1.0f : 0.6f));
      const float dot = 4 * u;
      const float ox = i == 1 ? -mw / 2 + 7 * u : i == 3 ? mw / 2 - 7 * u : 0;
      const float oy = i == 0 ? -mh / 2 + 7 * u : i == 2 ? mh / 2 - 7 * u : 0;
      fill_circle(r_, left + 40 * u + ox, cy + oy, dot / 2 + 1, rgb(kGold, on ? 1.0f : 0.6f));
      text_mid(text_, tr(kRotNames[i]), left + 90 * u + (on ? 8 * u : 0), cy, on ? Weight::kBold : Weight::kRegular,
               32 * u, rgb(kCream, on ? 1.0f : 0.74f));
      const std::string deg = std::to_string(i * 90) + "°";
      text_mid(text_, deg, left + cw - 40 * u - text_.width(deg, Weight::kRegular, 24 * u), cy, Weight::kRegular, 24 * u,
               rgb(kCream, 0.6f));
      hits_.push_back({{0, cy - rh / 2, left + cw, rh}, 0, i});
    }
    draw_note(tr(kRotNotes[sel]), left, y + rh * 4 + 50 * u, cw);
    // The live preview: a monitor with the picture as it will stand on it.
    const float mx = left + cw + 120 * u, mwid = W - mx - 140 * u;
    const float sw = mwid, sh = sw * 9 / 16, top = 250 * u;
    fill_rounded(r_, {mx - 18 * u, top - 18 * u, sw + 36 * u, sh + 36 * u}, 18 * u, rgb(0x090b16, 0.96f));
    stroke_rounded(r_, {mx - 18 * u, top - 18 * u, sw + 36 * u, sh + 36 * u}, 18 * u, 2 * u, rgb(kCream, 0.2f));
    fill_rect(r_, {mx + sw / 2 - 40 * u, top + sh + 18 * u, 80 * u, 50 * u}, rgb(0x090b16, 0.96f));
    fill_rounded(r_, {mx + sw / 2 - 150 * u, top + sh + 64 * u, 300 * u, 16 * u}, 8 * u, rgb(0x090b16, 0.96f));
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
    const std::string cap_text = tr(S::kPreview);
    text_.draw(cap_text, mx + sw / 2 - text_.width(cap_text, Weight::kBold, 20 * u) / 2, top + sh + 120 * u,
               Weight::kBold, 20 * u, rgb(kCream, 0.6f), 0.2f);
    keys.insert(keys.begin() + 1, {cap(Nav::kUp), tr(S::kChange)});
  } else if (p == Page::kControlsIntro) {
    float y = title_block(tr(S::kControlsTitle), tr(S::kControlsLead), 260 * u);
    y += 30 * u;
    const bool pad = !st.pad_name.empty();
    const std::string status = pad ? fmt(tr(S::kPadConnected), st.pad_name) : tr(S::kNoPad);
    float sy = y + 10 * u;
    fill_circle(r_, left + 10 * u, sy + 16 * u, 7 * u, pad ? rgb(0x7fd1b9) : rgb(kGold));
    for (const std::string &l : text_.wrap(status, Weight::kRegular, 26 * u, cw - 40 * u)) {
      text_.draw(l, left + 34 * u, sy + 26 * u, Weight::kRegular, 26 * u, rgb(kCream, 0.85f * e));
      sy += 40 * u;
    }
    // The pad under the words, the table of buttons beside them.
    draw_pad(left + std::min(cw, 760 * u) / 2, std::max(sy + 170 * u, 640 * u), ease((t() - 0.1f) / 0.5f));
    const float tx = left + cw + 110 * u, tw = std::min(W - tx - 140 * u, 720 * u);
    draw_controls_table(tx, 200 * u, tw, false);
    keys[0].second = tr(S::kFinish);
  }
  draw_keys(keys);
}

void Ui::draw(const UiState &st, int width, int height, float now) {
  last_state_ = st;
  st_ = &last_state_;
  W_ = width;
  H_ = height;
  s_ = std::min(static_cast<float>(width) / 1920.0f, static_cast<float>(height) / 1080.0f);
  now_ = now;
  hits_.clear();
  SDL_SetRenderDrawBlendMode(r_, SDL_BLENDMODE_BLEND);
  if (text_.ok()) {
    switch (page()) {
      case Page::kTitle: draw_title(st); break;
      case Page::kPause: draw_pause(st); break;
      case Page::kSettings: draw_settings(st); break;
      case Page::kAbout: draw_about(st); break;
      case Page::kGameSelect: draw_game_select(st); break;
      case Page::kRestarting: draw_restarting(st); break;
      default: draw_first_run(st); break;
    }
  } else {
    backdrop_.draw(r_, width, height);
  }
  last_now_ = now;
}

}  // namespace rg
