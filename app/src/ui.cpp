#include "ui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>

#include "input.h"
#include "utf8.h"

namespace rg {

using namespace palette;

namespace {

enum Id {
  kIdPlay, kIdPractice, kIdReplays, kIdSettings, kIdControls, kIdRecords, kIdQuit,
  kIdResume, kIdSave, kIdLoad, kIdRestart, kIdQuitToMenu,
  kIdRotation, kIdWindow, kIdScaling, kIdSmoothing, kIdFilter, kIdStrength, kIdBrightness, kIdVsync, kIdSide,
  kIdShotKey,
  kIdVolume, kIdLatency, kIdUiSounds,
  kIdRebind, kIdRapid, kIdFreePlay,
  kIdOperator, kIdResetScores,
  kIdLanguage, kIdDataFolder, kIdGuide, kIdAbout,
};

enum class K { kAction, kLink, kChoice, kSlider, kToggle, kLocked, kKey };

const S kTabs[5] = {S::kTabDisplay, S::kTabSound, S::kTabControls, S::kTabGame, S::kTabSystem};
const S kRotNames[4] = {S::kRot0, S::kRot90, S::kRot180, S::kRot270};
const S kScalingNames[3] = {S::kScaleFit, S::kScaleInteger, S::kScaleStretch};
const S kFilterNames[3] = {S::kFilterOff, S::kFilterScanlines, S::kFilterCrt};
const S kWindowNames[3] = {S::kWindowed, S::kBorderless, S::kExclusive};
const S kPanelNames[3] = {S::kPanelsOff, S::kPanelsPlain, S::kPanelsArt};

// One of three, a step on and round.
template <typename E>
E step3(E e, int dir) {
  return static_cast<E>(((static_cast<int>(e) + dir) % 3 + 3) % 3);
}

// A pad button as its label reads on the common pads (SDL's name otherwise).
std::string pad_label(const std::string &name) {
  if (name == "misc1") return "Share";
  if (name == "leftshoulder") return "LB";
  if (name == "rightshoulder") return "RB";
  if (name == "touchpad") return "Touchpad";
  if (name.rfind("paddle", 0) == 0) return "P" + name.substr(6);
  std::string s = name;
  if (!s.empty() && s[0] >= 'a' && s[0] <= 'z') s[0] = static_cast<char>(s[0] - 'a' + 'A');
  return s;
}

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
                  {kIdScaling, S::kScaling, S::kScalingNote, K::kChoice},
                  {kIdSmoothing, S::kSmoothing, S::kSmoothingNote, K::kToggle},
                  {kIdFilter, S::kScanlines, S::kScanlinesNote, K::kChoice},
                  {kIdStrength, S::kFilterStrength, S::kFilterStrengthNote, K::kSlider},
                  {kIdBrightness, S::kBrightness, S::kBrightnessNote, K::kSlider},
                  {kIdSide, S::kSidePanels, S::kSidePanelsNote, K::kChoice},
                  {kIdWindow, S::kWindowMode, S::kWindowModeNote, K::kChoice},
                  {kIdVsync, S::kVsync, S::kVsyncNote, K::kToggle},
                  {kIdShotKey, S::kScreenshotKey, S::kScreenshotKeyNote, K::kKey}};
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
    if (it.kind == K::kSlider) return std::to_string(slider(it.id).value) + "%";
    if (it.kind == K::kToggle) return tr(toggle_on(it.id) ? S::kOn : S::kOff);
    switch (it.id) {
      case kIdRotation: return tr(kRotNames[set_.rotation / 90]);
      case kIdScaling: return tr(kScalingNames[static_cast<int>(set_.scaling)]);
      case kIdFilter: return tr(kFilterNames[static_cast<int>(set_.filter)]);
      case kIdWindow: return tr(kWindowNames[static_cast<int>(set_.window)]);
      case kIdSide: return tr(kPanelNames[static_cast<int>(set_.side_panels)]);
      case kIdShotKey: {
        std::string v = set_.screenshot_key;
        if (!set_.screenshot_pad.empty()) v += (v.empty() ? "" : " / ") + pad_label(set_.screenshot_pad);
        return v.empty() ? tr(S::kKeyNone) : v;
      }
      case kIdLatency: return std::to_string(set_.latency_ms) + " " + tr(S::kMs);
      case kIdLanguage: return set_.language == Lang::kJa ? "日本語" : "English";
      default: return {};
    }
  }
  return {};
}

Ui::Slider Ui::slider(int id) const {
  switch (id) {
    case kIdStrength: return {set_.filter_strength, 10, 100, 10};
    case kIdBrightness: return {set_.brightness, 50, 150, 5};
    default: return {set_.master_volume, 0, 100, 5};
  }
}

void Ui::set_slider(int id, int value) {
  const Slider sl = slider(id);
  const int v = std::clamp(value, sl.lo, sl.hi);
  if (v == sl.value) return;
  switch (id) {
    case kIdStrength: set_.filter_strength = v; break;
    case kIdBrightness: set_.brightness = v; break;
    default:
      set_.master_volume = v;
      audio_.set_master(static_cast<float>(v) / 100.0f);
      break;
  }
  play(UiSound::kAdjust, 0.7f + static_cast<float>(v - sl.lo) / static_cast<float>(sl.hi - sl.lo) * 0.625f);
  settings_changed = true;
}

bool Ui::toggle_on(int id) const {
  switch (id) {
    case kIdSmoothing: return set_.smoothing;
    case kIdVsync: return set_.vsync;
    default: return set_.interface_sounds;
  }
}

void Ui::capture_key(SDL_Scancode sc) {
  const char *name = SDL_GetScancodeName(sc);
  if (Input::key_in_use(sc) || !name || !*name) {
    play(UiSound::kLocked);
    shake_t0_ = now_;
    toast(fmt(tr(S::kKeyTaken), name && *name ? name : "?"));
    return;
  }
  set_.screenshot_key = name;
  capture_ = false;
  play(UiSound::kAdjust);
  settings_changed = true;
}

void Ui::capture_pad(SDL_GamepadButton b) {
  const char *name = SDL_GetGamepadStringForButton(b);
  if (Input::pad_in_use(b) || !name) {
    play(UiSound::kLocked);
    shake_t0_ = now_;
    toast(fmt(tr(S::kKeyTaken), name ? pad_label(name) : "?"));
    return;
  }
  set_.screenshot_pad = name;
  capture_ = false;
  play(UiSound::kAdjust);
  settings_changed = true;
}

void Ui::cancel_capture() {
  if (!capture_) return;
  capture_ = false;
  play(UiSound::kBack);
}

void Ui::adjust(const Item &it, int dir) {
  if (it.kind == K::kSlider) {
    set_slider(it.id, slider(it.id).value + slider(it.id).step * dir);
    return;
  }
  switch (it.id) {
    case kIdRotation: set_.rotation = ((set_.rotation / 90 + dir + 4) % 4) * 90; break;
    case kIdScaling: set_.scaling = step3(set_.scaling, dir); break;
    case kIdSmoothing: set_.smoothing = !set_.smoothing; break;
    case kIdFilter: set_.filter = step3(set_.filter, dir); break;
    case kIdSide: set_.side_panels = step3(set_.side_panels, dir); break;
    case kIdWindow: set_.window = step3(set_.window, dir); break;
    case kIdVsync: set_.vsync = !set_.vsync; break;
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
    case kIdShotKey:
      play(UiSound::kConfirm);
      capture_ = true;
      capture_fits_ = false;  // until the prompt is drawn
      capture_t0_ = now_;
      return;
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
  if (capture_) return;  // waiting for the screenshot's button (capture_key)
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
  if (capture_) return;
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
  // A control inside a row (a chevron, a slider's track, a key) before the row itself.
  std::vector<Hit> order;
  for (const Hit &h : hits_)
    if (h.kind != 0 && h.kind != 6) order.push_back(h);
  for (const Hit &h : hits_)
    if (h.kind == 0 || h.kind == 6) order.push_back(h);
  for (const Hit &h : order) {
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
      case 5: {  // a slider's track
        sel_[p] = h.index;
        const auto list = items(p);
        if (h.index >= static_cast<int>(list.size())) break;
        const int id = list[static_cast<size_t>(h.index)].id;
        const Slider sl = slider(id);
        const float steps = static_cast<float>(sl.hi - sl.lo) / static_cast<float>(sl.step);
        set_slider(id, sl.lo + static_cast<int>(std::lround(std::clamp((x - h.r.x) / h.r.w, 0.0f, 1.0f) * steps)) * sl.step);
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

// The night left of the backdrop's sky: the deep wine of its dark cloud.
constexpr uint32_t kBackNight = 0x260a18;

// Text with its middle (between ascent and descent) at `cy`.
float text_mid(Text &t, const std::string &s, float x, float cy, Weight w, float px, SDL_FColor c, float tr = 0) {
  const float base = cy + (t.ascent(w, px) - t.descent(w, px)) / 2;
  return t.draw(s, x, base, w, px, c, tr);
}

void padlock(SDL_Renderer *r, float x, float cy, float u, SDL_FColor c) {
  const float bw = 13 * u, bh = 10 * u;
  stroke_arc(r, x + bw / 2, cy - 1 * u, 4 * u, 2 * u, 3.14159f, 6.28318f, c);
  thick_line(r, x + bw / 2 - 4 * u, cy - 1 * u, x + bw / 2 - 4 * u, cy + 1 * u, 2 * u, c);
  thick_line(r, x + bw / 2 + 4 * u, cy - 1 * u, x + bw / 2 + 4 * u, cy + 1 * u, 2 * u, c);
  fill_rect(r, {std::round(x), std::round(cy), std::round(bw), std::round(bh)}, c);
}

void check_mark(SDL_Renderer *r, float x, float cy, float u, SDL_FColor c) {
  thick_line(r, x, cy, x + 6 * u, cy + 6 * u, 3.2f * u, c);
  thick_line(r, x + 6 * u, cy + 6 * u, x + 17 * u, cy - 7 * u, 3.2f * u, c);
}

// A chevron pointing left (dir -1) or right (+1), its tip at (x, cy).
void chevron(SDL_Renderer *r, float x, float cy, float size, float width, int dir, SDL_FColor c) {
  const float d = static_cast<float>(dir);
  thick_line(r, x - d * size * 0.6f, cy - size, x, cy, width, c);
  thick_line(r, x, cy, x - d * size * 0.6f, cy + size, width, c);
}

// A thin square frame inside `rect`.
void stroke_rect(SDL_Renderer *r, const SDL_FRect &rect, float w, SDL_FColor c) {
  fill_rect(r, {rect.x, rect.y, rect.w, w}, c);
  fill_rect(r, {rect.x, rect.y + rect.h - w, rect.w, w}, c);
  fill_rect(r, {rect.x, rect.y + w, w, rect.h - 2 * w}, c);
  fill_rect(r, {rect.x + rect.w - w, rect.y + w, w, rect.h - 2 * w}, c);
}

// `s` in capitals (ASCII letters only).
std::string upper(std::string s) {
  for (char &c : s)
    if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
  return s;
}

// `s` as written, except that a word written all in capitals (two letters or more) keeps only its first one.
std::string initial_caps(std::string s) {
  size_t at = 0;
  while (at < s.size()) {
    size_t end = s.find(' ', at);
    if (end == std::string::npos) end = s.size();
    int letters = 0;
    bool all_caps = true;
    for (size_t i = at; i < end; ++i) {
      const char c = s[i];
      if (c >= 'a' && c <= 'z') all_caps = false;
      letters += (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    }
    if (all_caps && letters >= 2) {
      bool first = true;
      for (size_t i = at; i < end; ++i) {
        char &c = s[i];
        if (c < 'A' || c > 'Z') continue;
        if (!first) c = static_cast<char>(c - 'A' + 'a');
        first = false;
      }
    }
    at = end + 1;
  }
  return s;
}

// How each of the game's faces sets words. The small face (the play screen's) in capitals, as the game sets it: its
// small letters read wrongly out of context (its g is drawn like an 8). The large face (the score table's) in mixed
// case, as the game sets "Today's Heroes": its capitals are swash initials, made to start a word, never to fill one.
std::string cased(const std::string &s, Face f) { return f == Face::kLarge ? initial_caps(s) : upper(s); }

}  // namespace

bool Ui::game_face(const std::string &s, Face f) const { return art_.type().covers(f, cased(s, f)); }

int Ui::scale_of(int k) const { return std::max(1, static_cast<int>(std::lround(static_cast<float>(k) * s_))); }

float Ui::type_width(const std::string &s, Face f, int k, Weight w, float px) const {
  if (game_face(s, f)) return art_.type().width(cased(s, f), f, scale_of(k));
  return text_.width(s, w, px);
}

float Ui::type_mid(const std::string &s, float x, float cy, Face f, int k, Weight w, float px, SDL_FColor c) {
  if (game_face(s, f)) {
    const GameType &gt = art_.type();
    const int kk = scale_of(k);
    const float mid = (static_cast<float>(gt.cap_top(f)) + static_cast<float>(gt.baseline(f))) / 2;
    return art_.type().draw(cased(s, f), x, cy - mid * static_cast<float>(kk), f, kk, c);
  }
  return text_mid(text_, s, x, cy, w, px, c);
}

float Ui::type_base(const std::string &s, float x, float base, Face f, int k, Weight w, float px, SDL_FColor c) {
  if (game_face(s, f)) {
    const int kk = scale_of(k);
    return art_.type().draw(cased(s, f), x, base - static_cast<float>(art_.type().baseline(f) * kk), f, kk, c);
  }
  return text_.draw(s, x, base, w, px, c);
}

int Ui::fit_scale(const std::vector<std::string> &all, Face f, int k, float max_w) const {
  while (k > 1) {
    bool fits = true;
    for (const std::string &s : all) fits = fits && type_width(s, f, k, Weight::kBold, 1) <= max_w;
    if (fits) break;
    --k;
  }
  return k;
}

std::vector<std::string> Ui::wrap_type(const std::string &s, Face f, int k, float max_w) const {
  if (!game_face(s, f)) return {s};
  std::vector<std::string> lines;
  std::string line;
  size_t at = 0;
  while (at <= s.size()) {
    size_t end = s.find(' ', at);
    if (end == std::string::npos) end = s.size();
    const std::string word = s.substr(at, end - at);
    at = end + 1;
    if (word.empty()) continue;
    const std::string longer = line.empty() ? word : line + " " + word;
    if (line.empty() || type_width(longer, f, k, Weight::kBold, 1) <= max_w) {
      line = longer;
    } else {
      lines.push_back(line);
      line = word;
    }
  }
  if (!line.empty()) lines.push_back(line);
  if (lines.empty()) lines.push_back(s);
  return lines;
}

float Ui::draw_arrows(float x, float cy, bool vertical, SDL_FColor c) {
  const float u = s_, sz = 7 * u, lw = std::max(2.0f, 3 * u);
  if (vertical) {
    // Up, then down.
    thick_line(r_, x, cy - 2 * u, x + sz, cy - 2 * u - sz * 0.8f, lw, c);
    thick_line(r_, x + sz, cy - 2 * u - sz * 0.8f, x + 2 * sz, cy - 2 * u, lw, c);
    thick_line(r_, x + 2 * sz + 8 * u, cy - sz * 0.4f, x + 3 * sz + 8 * u, cy + sz * 0.4f, lw, c);
    thick_line(r_, x + 3 * sz + 8 * u, cy + sz * 0.4f, x + 4 * sz + 8 * u, cy - sz * 0.4f, lw, c);
    return x + 4 * sz + 8 * u;
  }
  chevron(r_, x, cy, sz, lw, -1, c);
  chevron(r_, x + 2 * sz + 4 * u, cy, sz, lw, +1, c);
  return x + 2 * sz + 4 * u;
}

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
    // A deep mat and a thin cream rule around a rectangular picture.
    const float m = std::round(10 * s_);
    fill_rect(r_, {dst.x - m, dst.y - m, dw + 2 * m, dh + 2 * m}, rgb(kDeepNavy, 0.85f * alpha));
    stroke_rect(r_, {dst.x - m, dst.y - m, dw + 2 * m, dh + 2 * m}, std::max(1.0f, std::round(1.5f * s_)),
                rgb(kCream, 0.35f * alpha));
  }
  SDL_SetTextureAlphaModFloat(tex, alpha);
  SDL_RenderTexture(r_, tex, nullptr, &dst);
  SDL_SetTextureAlphaModFloat(tex, 1);
}

void Ui::draw_backdrop(float dim) {
  const float W = static_cast<float>(W_), H = static_cast<float>(H_), u = s_;
  const float art_a = art_.ok() ? ease((now_ - art_.appeared_at) / 0.9f) : 0.0f;
  if (art_a < 1) backdrop_.draw(r_, W_, H_);
  if (SDL_Texture *sky = art_.sky_soft(); sky && art_a > 0) {
    // The title screen's sky, as the poster has it: the huge pale rose in the crimson sky with its dark cloud, at a
    // whole-number scale that fills the height, standing at the right; smoothed, not blurred, so it stays a picture.
    // To its left plain night, the picture's left edge fading into it (nothing of the picture is stretched). A slow
    // drift gives it depth.
    const int k = std::max(1, static_cast<int>(std::ceil(H * 1.3f / 240.0f)));
    const float side = 240.0f * static_cast<float>(k);
    const float drift = std::round(std::sin(now_ * 0.06f) * 10 * u);
    const float x0 = W - side + 120 * u + drift, y0 = -std::round(side * 0.04f);
    if (x0 > 0) fill_rect(r_, {0, 0, x0 + 1, H}, rgb(kBackNight, art_a));
    SDL_SetTextureAlphaModFloat(sky, art_a);
    const SDL_FRect dst{x0, y0, side, side};
    SDL_RenderTexture(r_, sky, nullptr, &dst);
    SDL_SetTextureAlphaModFloat(sky, 1);
    if (x0 > 0) fill_gradient_h(r_, {x0, 0, 300 * u, H}, rgb(kBackNight, art_a), rgb(kBackNight, 0));
  }
  // Night toward the left, where the words are, and at the foot; the sky stays crimson where it shows.
  fill_rect(r_, {0, 0, std::round(W * 0.30f), H}, rgb(0x12040c, 0.80f));
  fill_gradient_h(r_, {std::round(W * 0.30f), 0, W * 0.42f, H}, rgb(0x12040c, 0.80f), rgb(0x12040c, 0));
  fill_gradient_v(r_, {0, H * 0.62f, W, H * 0.38f}, rgb(0x0a0612, 0), rgb(0x0a0612, 0.70f));
  fill_gradient_v(r_, {0, 0, W, H * 0.14f}, rgb(0x08060e, 0.40f), rgb(0x08060e, 0));
  if (dim > 0) fill_rect(r_, {0, 0, W, H}, rgb(kDeepNavy, dim));
}

void Ui::draw_header(const std::string &title, float y) {
  const float u = s_, left = std::round(140 * u);
  const float e = ease(t() / 0.5f);
  // The program's name small, with a gold rule; the page's title large, in the game's chrome letters.
  fill_rect(r_, {left, y - 86 * u, 44 * u, std::max(1.0f, std::round(2 * u))}, rgb(kGold, 0.95f * e));
  type_mid("ROSE GARDEN", left + 60 * u, y - 85 * u, Face::kSmall, 2, Weight::kBold, 19 * u, rgb(kCream, 0.8f * e));
  const int k = fit_scale({title}, Face::kLarge, 4, static_cast<float>(W_) - 2 * left);
  type_base(title, left - (1 - e) * 40 * u, y, Face::kLarge, k, Weight::kDisplay, 74 * u, rgb(kCream, e));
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

void Ui::draw_keys(const std::vector<std::pair<std::string, std::string>> &keys, float left_px, float gap_px,
                   float max_w) {
  const float u = s_, left = std::round(left_px * u), ky = std::round(static_cast<float>(H_) - 64 * u);
  const float e = ease((t() - 0.15f) / 0.5f);
  // The key's name in gold and what it does in cream, both in the play screen's own small letters: at three times
  // their size, or two where the line would not fit its room.
  auto line = [&](int k, bool draw) {
    float kx = left;
    for (const auto &[key, what] : keys) {
      const bool arrows = key == "↑↓" || key == "←→";
      float end;
      if (arrows)
        end = draw ? draw_arrows(kx, ky, key == "↑↓", rgb(kGold, e)) : kx + (key == "↑↓" ? 36 : 22) * u;
      else
        end = draw ? type_mid(key, kx, ky, Face::kSmall, k, Weight::kBold, 22 * u, rgb(kGold, e))
                   : kx + type_width(key, Face::kSmall, k, Weight::kBold, 22 * u);
      end = draw ? type_mid(what, end + 14 * u, ky, Face::kSmall, k, Weight::kRegular, 24 * u, rgb(kCream, 0.9f * e))
                 : end + 14 * u + type_width(what, Face::kSmall, k, Weight::kRegular, 24 * u);
      if (draw) {
        // The key and its words are a button for the mouse.
        Nav which = Nav::kConfirm;
        for (const Nav n : {Nav::kConfirm, Nav::kBack, Nav::kPrevTab, Nav::kNextTab, Nav::kAlt})
          if (cap(n) == key) which = n;
        if (!arrows) hits_.push_back({{kx, ky - 22 * u, end - kx, 44 * u}, 4, static_cast<int>(which)});
      }
      kx = end + gap_px * u;
    }
    return kx - gap_px * u - left;
  };
  const float room = max_w > 0 ? max_w : static_cast<float>(W_) - left - 120 * u;
  line(line(3, false) <= room ? 3 : 2, true);
  // A short note (a locked entry chosen), fading after a few seconds, at the right of the same line.
  const float age = now_ - toast_t0_;
  if (!toast_.empty() && age < 3.2f) {
    const float a = clamp01(age / 0.15f) * clamp01((3.2f - age) / 0.5f);
    const float px = 24 * u, tw = text_.width(toast_, Weight::kRegular, px);
    const float x = static_cast<float>(W_) - 140 * u - tw;
    fill_gradient_h(r_, {x - 160 * u, ky - 30 * u, static_cast<float>(W_) - x + 160 * u, 60 * u},
                    rgb(kDeepNavy, 0), rgb(kDeepNavy, 0.9f * a));
    padlock(r_, x - 30 * u, ky - 5 * u, u, rgb(kGold, a));
    text_mid(text_, toast_, x, ky, Weight::kRegular, px, rgb(kCream, 0.92f * a));
  }
}

// A vertical list with the grey-teal band carrying the selected entry, the band sliding to it. The entries are set in
// the game's chrome letters at scale `k` (or the shipped face at `px` where those cannot set them).
void Ui::draw_list(const std::vector<Item> &list, Page p, float x, float y, float row_h, float band_w, int k, float px,
                   bool emblem, float label_w) {
  const float u = s_;
  const int sel = selection(p);
  float &anim = sel_anim_.try_emplace(p, static_cast<float>(sel)).first->second;
  const float dt = std::clamp(now_ - last_now_, 0.0f, 0.1f);
  anim += (static_cast<float>(sel) - anim) * (1 - std::exp(-dt * 16));
  const float shake = now_ - shake_t0_ < 0.3f ? std::sin((now_ - shake_t0_) * 60) * 7 * u * (1 - (now_ - shake_t0_) / 0.3f) : 0;
  // The band.
  {
    const float by = std::round(y + anim * row_h), e = ease(t() / 0.45f);
    const float bw = band_w * e;
    fill_gradient_v(r_, {0, by + 6 * u, bw, row_h - 12 * u}, rgb(0x7d999b, 0.95f), rgb(kTealDark, 0.95f));
    fill_rect(r_, {0, by + 6 * u, bw, std::max(1.0f, 1.5f * u)}, rgb(0xb9cfcf, 0.6f));
    fill_rect(r_, {bw - 4 * u, by + 6 * u, 4 * u, row_h - 12 * u}, rgb(kCrimson, e));
    int ew = 0, eh = 0;
    if (emblem && art_.get("emblem", &ew, &eh)) {
      const int ke = std::max(1, static_cast<int>(std::floor((row_h - 6 * u) / static_cast<float>(eh))));
      draw_piece("emblem", x - 26 * u - static_cast<float>(ew * ke) / 2, by + (row_h - static_cast<float>(eh * ke)) / 2,
                 ke, e, false);
    } else if (emblem) {
      fill_circle(r_, x - 26 * u - 18 * u, by + row_h / 2, 15 * u, rgb(kPaleRose, 0.9f * e));
      fill_circle(r_, x - 26 * u - 18 * u, by + row_h / 2, 7 * u, rgb(kCrimson, 0.9f * e));
    }
  }
  {
    // One scale for the whole list, the largest up to `k` at which every entry fits on the band.
    std::vector<std::string> labels;
    for (const Item &it : list) labels.push_back(tr(it.label));
    k = fit_scale(labels, Face::kLarge, k, label_w);
  }
  for (size_t i = 0; i < list.size(); ++i) {
    const Item &it = list[i];
    const float e = ease((t() - 0.04f * static_cast<float>(i)) / 0.45f);
    const bool on = static_cast<int>(i) == sel;
    const float ry = y + static_cast<float>(i) * row_h, cy = std::round(ry + row_h / 2);
    const float xx = x + (1 - e) * -50 * u + (on ? 10 * u + shake : 0);
    const bool locked = it.kind == K::kLocked;
    // Locked entries are simply dim, with a small lock.
    const float a = (locked ? 0.36f : on ? 1.0f : 0.72f) * e;
    const SDL_FColor ink = on ? SDL_FColor{1, 1, 1, a} : rgb(kCream, a);
    const float end = type_mid(tr(it.label), xx, cy, Face::kLarge, k, on ? Weight::kBold : Weight::kRegular, px, ink);
    if (locked) padlock(r_, end + 16 * u, cy - 5 * u, u, rgb(kCream, 0.42f * e));
    hits_.push_back({{0, ry, std::max(band_w, end - 0 + 160 * u), row_h}, 0, static_cast<int>(i)});
  }
}

void Ui::draw_title(const UiState &st) {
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
      const float cx = W - 130 * u - dw / 2 + (1 - e) * 70 * u + std::sin(now_ * 0.11f) * 4 * u;
      const float top = H - dh;  // standing on the screen's lower edge, where the game's picture is cut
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
  // A small line under it: the program, then the maker and the year, in the play screen's letters.
  {
    const float ly = std::round(y + 20 * u);
    fill_rect(r_, {left, ly - 1 * u, 44 * u, std::max(1.0f, std::round(2 * u))}, rgb(kGold, 0.95f * e));
    float x = type_mid("ROSE GARDEN", left + 60 * u, ly, Face::kSmall, 2, Weight::kBold, 19 * u, rgb(kCream, 0.85f * e));
    if (st.game) {
      const std::string sub = language() == Lang::kJa ? st.game->subtitle_ja : st.game->subtitle_en;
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
  const float row_h = 72 * u, list_y = std::max(y + 80 * u, 400 * u);
  draw_list(list, Page::kTitle, left + 44 * u, list_y, row_h, left + 560 * u, 3, 42 * u, true, 460 * u);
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
    fill_gradient_v(r_, {0, by, (pw - 3 * u) * e, bh}, rgb(0x7d999b, 0.95f), rgb(kTealDark, 0.95f));
    fill_rect(r_, {0, by, (pw - 3 * u) * e, std::max(1.0f, 1.5f * u)}, rgb(0xb9cfcf, 0.55f));
    type_mid(tr(S::kPaused), left - (1 - e) * 40 * u, std::round(by + bh / 2), Face::kLarge, 4, Weight::kDisplay,
             60 * u, rgb(kCream, e));
    fill_rect(r_, {left, by - 35 * u, 44 * u, std::max(1.0f, std::round(2 * u))}, rgb(kGold, 0.95f * e));
    type_mid("ROSE GARDEN", left + 60 * u, by - 34 * u, Face::kSmall, 2, Weight::kBold, 19 * u, rgb(kCream, 0.8f * e));
  }
  const float row_h = 72 * u, ly = 290 * u;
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
        centred("STAGE", y, Face::kSmall, 3, rgb(kGold, e));
        // The stage's name in the letters and the capitals the game shows it in.
        centred(st.stage, y + 52 * u, Face::kSmall, 5, rgb(kCream, e));
        y += 150 * u;
      }
      if (st.score >= 0) {
        centred("SCORE", y, Face::kSmall, 3, rgb(kGold, e));
        centred(std::to_string(st.score), y + 52 * u, Face::kNumerals, 3, SDL_FColor{1, 1, 1, e});
        y += 150 * u;
      }
      if (st.top >= 0) {
        centred("TOP", y, Face::kSmall, 3, rgb(kGold, e));
        centred(std::to_string(st.top), y + 46 * u, Face::kNumerals, 2, SDL_FColor{1, 1, 1, 0.85f * e});
      }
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
  fill_rect(r_, {x, y, 6 * u, ch}, rgb(kCrimson, e));
  type_base(tr(S::kRestarting), x + 60 * u, y + 100 * u, Face::kLarge, 3, Weight::kDisplay, 50 * u, rgb(kCream, e));
  float yy = y + 160 * u;
  for (const std::string &l : text_.wrap(tr(S::kRestartingNote), Weight::kRegular, 25 * u, cw - 120 * u)) {
    text_.draw(l, x + 60 * u, yy, Weight::kRegular, 25 * u, rgb(kCream, 0.78f * e));
    yy += 38 * u;
  }
  const float bw = cw - 120 * u, by = y + ch - 50 * u;
  fill_rect(r_, {x + 60 * u, by, bw, std::round(6 * u)}, rgb(kCream, 0.15f * e));
  fill_rect(r_, {x + 60 * u, by, std::round(bw * clamp01(st.restart_progress)), std::round(6 * u)}, rgb(kGold, e));
}

void Ui::draw_rows(const std::vector<Item> &list, float x, float y, float w, float row_h) {
  const float u = s_;
  const int sel = selection(Page::kSettings);
  float &anim = sel_anim_.try_emplace(Page::kSettings, static_cast<float>(sel)).first->second;
  const float dt = std::clamp(now_ - last_now_, 0.0f, 0.1f);
  anim += (static_cast<float>(sel) - anim) * (1 - std::exp(-dt * 16));
  const float shake = now_ - shake_t0_ < 0.3f ? std::sin((now_ - shake_t0_) * 60) * 6 * u * (1 - (now_ - shake_t0_) / 0.3f) : 0;
  const float pad = 20 * u;
  // The panel, and the band on the selected row.
  fill_rect(r_, {x, y, w, row_h * static_cast<float>(list.size()) + 2 * pad}, rgb(kDeepNavy, 0.80f));
  {
    const float by = std::round(y + pad + anim * row_h);
    fill_gradient_v(r_, {x, by, w, row_h}, rgb(0x7d999b, 0.92f), rgb(kTealDark, 0.92f));
    fill_rect(r_, {x, by, 5 * u, row_h}, rgb(kCrimson, 1));
  }
  for (size_t i = 0; i < list.size(); ++i) {
    const Item &it = list[i];
    const bool on = static_cast<int>(i) == sel;
    const float ry = y + pad + static_cast<float>(i) * row_h, cy = std::round(ry + row_h / 2);
    const float e = ease((t() - 0.03f * static_cast<float>(i)) / 0.4f);
    const bool locked = it.kind == K::kLocked;
    // A row that does nothing as things are (the filter's strength with no filter) is dim, but can still be set.
    const bool idle = it.id == kIdStrength && set_.filter == Filter::kOff;
    const float a = (locked ? 0.38f : idle ? (on ? 0.62f : 0.42f) : on ? 1.0f : 0.80f) * e;
    const SDL_FColor ink = on ? SDL_FColor{1, 1, 1, a} : rgb(kCream, a);
    const float lx = x + 40 * u + (on ? shake : 0);
    if (i) fill_rect(r_, {x + 30 * u, ry, w - 60 * u, 1}, rgb(kCream, 0.07f));
    const float label_end =
        type_mid(tr(it.label), lx, cy, Face::kLarge, 2, on ? Weight::kBold : Weight::kRegular, 31 * u, ink);
    hits_.push_back({{x, ry, w, row_h}, 0, static_cast<int>(i)});
    const float rx = x + w - 40 * u;  // values end here
    const float vpx = 28 * u;
    switch (it.kind) {
      case K::kKey: {
        // The key and the pad button in gold, as the key hints are set; while it waits for a new one, says so.
        if (capture_) {
          // In the room right of the row's name: the play screen's letters at three times their size, or two, or
          // (where those cannot set it) the shipped face as large as fits.
          const float pulse = 0.65f + 0.35f * std::cos((now_ - capture_t0_) * 5.0f);
          const std::string v = tr(S::kPressKey);
          // Set on a dark plate, so it reads on the selected row's pale ground; the plate's frame pulses.
          const float pad = 16 * u;
          const float room = rx + 6 * u - pad - (label_end + 28 * u);
          int k = 3;
          float px = 24 * u;
          while (k > 2 && type_width(v, Face::kSmall, k, Weight::kBold, px) > room) --k;
          while (px > 12 * u && type_width(v, Face::kSmall, k, Weight::kBold, px) > room) px -= 1 * u;
          const float vw = type_width(v, Face::kSmall, k, Weight::kBold, px);
          const SDL_FRect plate{std::round(rx + 6 * u - vw - pad), cy - std::round(22 * u), std::round(vw + 2 * pad),
                                std::round(44 * u)};
          fill_rect(r_, plate, rgb(kDeepNavy, 0.94f * e));
          stroke_rect(r_, plate, std::max(1.0f, std::round(1.5f * u)), rgb(kGold, pulse * e));
          type_mid(v, rx + 6 * u - vw, cy, Face::kSmall, k, Weight::kBold, px, rgb(kGold, e));
          capture_fits_ = vw <= room;
        } else {
          const std::string key = set_.screenshot_key, pad = set_.screenshot_pad.empty() ? "" : pad_label(set_.screenshot_pad);
          float vx = rx + 6 * u;
          for (const std::string &v : {pad, key}) {
            if (v.empty()) continue;
            const float vw = type_width(v, Face::kSmall, 3, Weight::kBold, 24 * u);
            vx -= vw;
            // A keycap: a thin cream frame around the name.
            stroke_rect(r_, {std::round(vx - 12 * u), cy - std::round(20 * u), std::round(vw + 24 * u), std::round(40 * u)},
                        std::max(1.0f, std::round(1.5f * u)), rgb(kCream, (on ? 0.55f : 0.3f) * e));
            type_mid(v, vx, cy, Face::kSmall, 3, Weight::kBold, 24 * u, rgb(kGold, (on ? 1.0f : 0.8f) * e));
            vx -= 44 * u;
          }
          if (key.empty() && pad.empty()) {
            const std::string v = tr(S::kKeyNone);
            type_mid(v, rx - type_width(v, Face::kLarge, 2, Weight::kBold, vpx), cy, Face::kLarge, 2, Weight::kBold, vpx, ink);
          }
        }
        break;
      }
      case K::kChoice:
      case K::kToggle: {
        // The value between two chevrons, bright on the selected row.
        const std::string v = row_value(it.label);
        const float vw = type_width(v, Face::kLarge, 2, Weight::kBold, vpx);
        const float arrows = on ? 1.0f : 0.35f;
        chevron(r_, rx - vw - 34 * u, cy, 9 * u, std::max(2.0f, 3 * u), -1, rgb(kGold, arrows * e));
        type_mid(v, rx - vw - 16 * u, cy, Face::kLarge, 2, Weight::kBold, vpx, ink);
        chevron(r_, rx + 6 * u, cy, 9 * u, std::max(2.0f, 3 * u), +1, rgb(kGold, arrows * e));
        hits_.push_back({{rx - vw - 60 * u, ry, 40 * u, row_h}, 2, static_cast<int>(i)});
        hits_.push_back({{rx - 10 * u, ry, 40 * u, row_h}, 3, static_cast<int>(i)});
        break;
      }
      case K::kSlider: {
        const Slider sl = slider(it.id);
        const std::string v = std::to_string(sl.value) + "%";
        const float vw = 150 * u, tw = 280 * u, tx = std::round(rx - vw - tw);
        const float f = static_cast<float>(sl.value - sl.lo) / static_cast<float>(sl.hi - sl.lo);
        const float th = std::max(2.0f, std::round(4 * u));
        const float sa = idle ? 0.5f : 1.0f;
        fill_rect(r_, {tx, cy - th / 2, tw, th}, rgb(kCream, 0.18f * e));
        fill_rect(r_, {tx, cy - th / 2, std::round(tw * f), th}, rgb(kPaleRose, sa * e));
        if (it.id == kIdBrightness) {
          // Where the picture is as the board made it.
          const float mx = std::round(tx + tw * (100.0f - static_cast<float>(sl.lo)) / static_cast<float>(sl.hi - sl.lo));
          fill_rect(r_, {mx - std::round(u), cy - std::round(9 * u), std::max(1.0f, std::round(2 * u)), std::round(18 * u)},
                    rgb(kCream, 0.45f * e));
        }
        const float kw = std::round((on ? 8 : 6) * u), kh = std::round((on ? 30 : 24) * u);
        fill_rect(r_, {std::round(tx + tw * f - kw / 2), cy - kh / 2, kw, kh}, rgb(kGold, sa * e));
        type_mid(v, rx - type_width(v, Face::kLarge, 2, Weight::kBold, vpx), cy, Face::kLarge, 2, Weight::kBold, vpx,
                 ink);
        hits_.push_back({{tx - 10 * u, ry, tw + 20 * u, row_h}, 5, static_cast<int>(i)});
        break;
      }
      case K::kLink: chevron(r_, rx + 6 * u, cy, 11 * u, std::max(2.0f, 3 * u), +1, rgb(kGold, (on ? 1.0f : 0.5f) * e)); break;
      case K::kAction:
        if (it.id == kIdDataFolder && st_) {
          const std::string path = elide_mid(text_, st_->data_dir, Weight::kRegular, 22 * u, w * 0.45f);
          text_mid(text_, path, rx - text_.width(path, Weight::kRegular, 22 * u), cy, Weight::kRegular, 22 * u,
                   rgb(kCream, 0.62f * e));
        } else {
          chevron(r_, rx + 6 * u, cy, 11 * u, std::max(2.0f, 3 * u), +1, rgb(kGold, (on ? 1.0f : 0.5f) * e));
        }
        break;
      case K::kLocked: padlock(r_, rx - 13 * u, cy - 5 * u, u, rgb(kCream, 0.42f * e)); break;
    }
  }
}

void Ui::draw_display_preview(const UiState &st, float x, float y, float w) {
  const float u = s_, e = ease((t() - 0.1f) / 0.5f);
  const float sw = static_cast<float>(std::max(1, st.screen_w)), sh = static_cast<float>(std::max(1, st.screen_h));
  // The whole screen as the game will show it, in a thin dark bezel: every setting shows here as it changes.
  const float mw = std::round(w), mh = std::round(w * sh / sw), bz = std::round(12 * u);
  const SDL_FRect mon{std::round(x), std::round(y), mw, mh};
  const SDL_FRect bezel{mon.x - bz, mon.y - bz, mw + 2 * bz, mh + 2 * bz};
  fill_rect(r_, {bezel.x + 8 * u, bezel.y + 18 * u, bezel.w, bezel.h}, rgb(0x000000, 0.35f * e));
  fill_rect(r_, bezel, rgb(0x090b16, 0.97f * e));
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
  const float fcx = std::clamp(fp.x + fp.w * 0.5f, crop / 2, sw - crop / 2);
  const float fcy = std::clamp(fp.y + fp.h * 0.42f, crop / 2, sh - crop / 2);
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
    fill_rect(r_, {loupe.x, loupe.y, std::round(cw + 28 * u), std::round(34 * u)}, rgb(0x090b16, 0.9f * e));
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
    const std::string l = f.l;
    type_mid(l, fx + f.ox - type_width(l, rg::Face::kSmall, 2, Weight::kBold, 18 * u) / 2, fy + f.oy, rg::Face::kSmall, 2,
             Weight::kBold, 18 * u, rgb(kCream, e));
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
    std::vector<std::string> keys;
    std::vector<std::string> pad;
  };
  std::vector<std::string> shot_key, shot_pad;
  if (!set_.screenshot_key.empty()) shot_key.push_back(set_.screenshot_key);
  if (!set_.screenshot_pad.empty()) shot_pad.push_back(pad_label(set_.screenshot_pad));
  const Row rows[] = {
      {S::kActMove, {"↑↓←→"}, {L("D-pad", "十字キー"), L("L stick", "左スティック")}},
      {S::kActShot, {"Z"}, {"A"}},
      {S::kActBomb, {"X"}, {"B"}},
      {S::kActC, {"C"}, {"X"}},
      {S::kActD, {"V"}, {"Y"}},
      {S::kActStart, {"1"}, {"Start"}},
      {S::kActCoin, {"5"}, {"Back"}},
      {S::kActMenu, {"Esc"}, {L("Guide", "ガイド"), "R3"}},
      {S::kActScreenshot, shot_key, shot_pad},
  };
  // The columns: the actions' names, then the keys from where the longest name ends, then the pad's buttons.
  const float row_h = 50 * u, c1 = x + 30 * u;
  float longest = 0;
  for (const Row &row : rows) longest = std::max(longest, type_width(tr(row.action), Face::kSmall, 3, Weight::kRegular, 25 * u));
  const float c2 = std::round(std::max(x + w * 0.38f, c1 + 10 * u + longest + 34 * u));
  const float c3 = std::round(std::max(x + w * 0.60f, c2 + 150 * u));
  // Player 2's keys as a note at the foot of the same panel, so it reads over the art behind.
  const std::string p2 = L("Player 2: R F D G to move, A S Q W, 2 start, 6 coin, or the second pad. F11 full screen.",
                           "2P：R F D G で移動、A S Q W、2 でスタート、6 でコイン、または 2 台目のパッド。F11 でフルスクリーン。");
  const std::vector<std::string> note = text_.wrap(p2, Weight::kRegular, 21 * u, w - 60 * u);
  const float note_h = 20 * u + 32 * u * static_cast<float>(note.size());
  fill_rect(r_, {x, yy, w, row_h * (std::size(rows) + 1) + 30 * u + note_h}, rgb(kDeepNavy, 0.84f * e));
  type_mid(tr(S::kKeyboard), c2, yy + 38 * u, Face::kSmall, 2, Weight::kBold, 20 * u, rgb(kCream, 0.7f * e));
  type_mid(tr(S::kGamepad), c3, yy + 38 * u, Face::kSmall, 2, Weight::kBold, 20 * u, rgb(kCream, 0.7f * e));
  yy += row_h + 14 * u;
  // The keys by name in gold, in the play screen's letters; the arrow keys drawn.
  auto keys = [&](const std::vector<std::string> &list, float cx, float cy, float room) {
    // Three times the letters' size, or two where the cell's keys would not fit it.
    float need = 0;
    for (const std::string &k : list) need += type_width(k, Face::kSmall, 3, Weight::kBold, 20 * u) + 26 * u;
    const int kk = need - 26 * u <= room ? 3 : 2;
    for (const std::string &s : list) {
      if (s == "↑↓←→") {
        cx = draw_arrows(cx, cy, true, rgb(kGold, e));
        cx = draw_arrows(cx + 18 * u, cy, false, rgb(kGold, e)) + 26 * u;
        continue;
      }
      cx = type_mid(s, cx, cy, Face::kSmall, kk, Weight::kBold, 20 * u, rgb(kGold, e)) + 26 * u;
    }
  };
  for (const Row &row : rows) {
    const float cy = std::round(yy + row_h / 2);
    // The action's name at three times the letters' size, or two where it would run into the keys.
    const std::string action = tr(row.action);
    const int ka = type_width(action, Face::kSmall, 3, Weight::kRegular, 25 * u) <= c2 - c1 - 30 * u ? 3 : 2;
    type_mid(action, c1 + 10 * u, cy, Face::kSmall, ka, Weight::kRegular, 25 * u, rgb(kCream, 0.92f * e));
    keys(row.keys, c2, cy, c3 - c2 - 20 * u);
    keys(row.pad, c3, cy, x + w - c3 - 20 * u);
    yy += row_h;
  }
  fill_rect(r_, {c1, yy + 14 * u, w - 60 * u, 1}, rgb(kCream, 0.12f * e));
  float ny = yy + 50 * u;
  for (const std::string &l : note) {
    text_.draw(l, c1, ny, Weight::kRegular, 21 * u, rgb(kCream, 0.74f * e));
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
  // The tabs, on a rule; the current one on the grey-teal band with a crimson foot.
  float tx = left;
  const float ty = std::round(250 * u);
  {
    const std::string lb = cap(Nav::kPrevTab), rb = cap(Nav::kNextTab);
    fill_rect(r_, {left - 18 * u, ty + 30 * u, W - 2 * left + 18 * u, 1}, rgb(kCream, 0.18f));
    // Which keys change the page: one before the tabs, one after, in gold.
    {
      const float kw = type_width(lb, Face::kSmall, 3, Weight::kBold, 20 * u);
      type_mid(lb, tx - 36 * u - kw, ty, Face::kSmall, 3, Weight::kBold, 20 * u, rgb(kGold, 0.9f));
      hits_.push_back({{tx - 44 * u - kw, ty - 20 * u, kw + 16 * u, 40 * u}, 4, static_cast<int>(Nav::kPrevTab)});
    }
    for (int i = 0; i < 5; ++i) {
      const std::string name = tr(kTabs[i]);
      const bool on = i == tab_;
      const float px = 30 * u, tw = type_width(name, Face::kLarge, 2, on ? Weight::kBold : Weight::kRegular, px);
      if (on) {
        fill_gradient_v(r_, {tx - 18 * u, ty - 28 * u, tw + 36 * u, 58 * u}, rgb(0x7d999b, 0.95f), rgb(kTealDark, 0.95f));
        fill_rect(r_, {tx - 18 * u, ty + 27 * u, tw + 36 * u, 3 * u}, rgb(kCrimson));
      }
      type_mid(name, tx, ty, Face::kLarge, 2, on ? Weight::kBold : Weight::kRegular, px,
               on ? SDL_FColor{1, 1, 1, 1} : rgb(kCream, 0.62f));
      hits_.push_back({{tx - 18 * u, ty - 28 * u, tw + 36 * u, 58 * u}, 1, i});
      tx += tw + 62 * u;
    }
    const float kw = type_width(rb, Face::kSmall, 3, Weight::kBold, 20 * u);
    type_mid(rb, tx - 26 * u, ty, Face::kSmall, 3, Weight::kBold, 20 * u, rgb(kGold, 0.9f));
    hits_.push_back({{tx - 34 * u, ty - 20 * u, kw + 16 * u, 40 * u}, 4, static_cast<int>(Nav::kNextTab)});
  }
  const std::vector<Item> list = items(Page::kSettings);
  // The Display page has ten rows: set closer, so they stand clear of the keys at the foot.
  const float pw = std::min(940 * u, W * 0.52f), py = 330 * u, row_h = (tab_ == 0 ? 60 : 70) * u;
  draw_rows(list, left, py, pw, row_h);
  // Right of the rows: the tab's picture, or the controls, or the screen as it will look.
  const float rx = left + pw + 80 * u, rw = W - rx - 120 * u, ry = 330 * u, rh = H - ry - 130 * u;
  const float e = ease((t() - 0.1f) / 0.6f);
  const float art_a = art_.ok() ? ease((now_ - art_.appeared_at) / 0.9f) : 0.0f;
  if (tab_ == 0) {
    draw_display_preview(st, rx, ry, rw);
  } else if (tab_ == 2) {
    draw_controls_table(rx, ry - 20 * u, std::min(rw, 640 * u), false);
  } else {
    const char *piece = tab_ == 1 ? "metal_rose" : tab_ == 3 ? "card" : "silhouettes";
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
  const float px = std::round(left + lw + 90 * u), pw = std::round(W - px - 120 * u), py = std::round(230 * u),
              ph = std::round(H - py - 120 * u);
  fill_rect(r_, {px, py, pw, ph}, rgb(kDeepNavy, 0.86f * e));
  fill_rect(r_, {px, py, pw, std::max(1.0f, std::round(2 * u))}, rgb(kGold, 0.6f * e));
  type_base(tr(S::kAboutLicences), px + 40 * u, py + 58 * u, Face::kLarge, 2, Weight::kBold, 28 * u, rgb(kCream, e));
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
        if (style == 2) fill_rect(r_, {std::round(tx + 5 * u), std::round(ly - 10 * u), std::round(6 * u), std::round(6 * u)}, rgb(kGold, e));
        text_.draw(l, tx + 30 * u, ly, Weight::kRegular, body, rgb(kCream, 0.8f * e));
      } else {
        text_.draw(l, tx, ly, Weight::kRegular, body, rgb(kCream, 0.8f * e));
      }
    }
    ly += line_h;
  }
  SDL_SetRenderClipRect(r_, nullptr);
  // The scroll bar.
  if (scroll_max_ > 0) {
    const float track = bottom - top, thumb = std::max(40 * u, track * (bottom - top) / content);
    const float at = top + (track - thumb) * (scroll_anim_ / scroll_max_);
    fill_rect(r_, {px + pw - 26 * u, top, std::round(4 * u), track}, rgb(kCream, 0.10f * e));
    fill_rect(r_, {px + pw - 26 * u, std::round(at), std::round(4 * u), thumb}, rgb(kGold, 0.85f * e));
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
  const float x0 = std::round((W - total) / 2), y0 = 250 * u;
  const float art_a = art_.ok() ? ease((now_ - art_.appeared_at) / 0.9f) : 0.0f;
  for (size_t i = 0; i < list.size(); ++i) {
    const GameDesc &g = list[i];
    const float e = ease((t() - 0.07f * static_cast<float>(i)) / 0.5f);
    const float near = clamp01(1 - std::abs(anim - static_cast<float>(i)));
    const bool on = static_cast<int>(i) == sel;
    const bool ready = g.playable && st.game == &g;
    const float x = x0 + static_cast<float>(i) * (cw + gap);
    const float y = std::round(y0 - near * 18 * u + (1 - e) * 60 * u);
    const float shake = on && now_ - shake_t0_ < 0.3f ? std::sin((now_ - shake_t0_) * 60) * 6 * u * (1 - (now_ - shake_t0_) / 0.3f) : 0;
    const SDL_FRect card{std::round(x + shake), y, cw, ch};
    // Shadow, body, and the game's accent along the selected card's foot and sides.
    fill_rect(r_, {card.x + 8 * u, card.y + 22 * u, cw, ch}, rgb(0x000000, 0.35f * e));
    fill_rect(r_, card, rgb(kDeepNavy, 0.94f * e));
    if (near > 0.01f) stroke_rect(r_, card, std::round(3 * u), rgb(g.accent, near * e));
    hits_.push_back({card, 6, static_cast<int>(i)});
    // The art: the game's own when it is there, else its ground colour and its mark in type.
    // The title in the chrome letters, broken at spaces onto up to three lines; a third line takes its height from the
    // art. Where the game's letters cannot set it, one line in the shipped face.
    const bool ja = language() == Lang::kJa;
    const std::string title = ja ? g.title_ja : g.title_en;
    const float room = cw - 60 * u;
    std::vector<std::string> lines;
    if (game_face(title, Face::kLarge)) {
      lines = wrap_type(title, Face::kLarge, 2, room);
      bool fits = lines.size() <= 3;
      for (const std::string &l : lines) fits = fits && type_width(l, Face::kLarge, 2, Weight::kDisplay, 36 * u) <= room;
      if (!fits) lines.clear();
    }
    const float extra = 40 * u * static_cast<float>(std::max<int>(0, static_cast<int>(lines.size()) - 2));
    const SDL_FRect art{card.x + 30 * u, card.y + 30 * u, cw - 60 * u, 448 * u - extra};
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
    // Words: the title, then the other language's, the maker and the year.
    float ty = art.y + art.h + extra + 58 * u;
    const SDL_FColor tc = rgb(kCream, (g.playable ? 1.0f : 0.6f) * e);
    if (!lines.empty()) {
      ty -= 40 * u * static_cast<float>(lines.size() - 1);
      for (size_t l = 0; l < lines.size(); ++l)
        type_base(lines[l], card.x + 30 * u, ty + 40 * u * static_cast<float>(l), Face::kLarge, 2, Weight::kDisplay,
                  36 * u, tc);
      ty += 40 * u * static_cast<float>(lines.size() - 1);
    } else {
      const float tpx = text_.width(title, Weight::kDisplay, 36 * u) > cw - 60 * u ? 28 * u : 36 * u;
      text_.draw(elide_end(text_, title, Weight::kDisplay, tpx, cw - 60 * u), card.x + 30 * u, ty, Weight::kDisplay,
                 tpx, tc);
    }
    ty += 34 * u;
    text_.draw(elide_end(text_, ja ? g.title_en : g.title_ja, Weight::kRegular, 20 * u, cw - 60 * u), card.x + 30 * u,
               ty, Weight::kRegular, 20 * u, rgb(kCream, 0.62f * e));
    ty += 28 * u;
    text_.draw(ja ? g.subtitle_ja : g.subtitle_en, card.x + 30 * u, ty, Weight::kRegular, 20 * u,
               rgb(kCream, 0.48f * e));
    ty += 44 * u;
    // Its state: a check or a lock, and a word.
    const std::string chip = tr(ready ? S::kCardReady : g.playable ? S::kCardNoSet : S::kCardLater);
    if (ready)
      check_mark(r_, card.x + 32 * u, ty - 2 * u, 0.85f * u, rgb(kGold, e));
    else
      padlock(r_, card.x + 32 * u, ty - 7 * u, u, rgb(kCream, 0.5f * e));
    type_mid(chip, card.x + 62 * u, ty, Face::kSmall, 3, Weight::kBold, 20 * u,
             ready ? rgb(kGold, e) : rgb(kCream, 0.6f * e));
  }
  draw_keys({{cap(Nav::kConfirm), tr(S::kSelect)}, {cap(Nav::kBack), tr(S::kBack)}});
}

void Ui::draw_first_run(const UiState &st) {
  const float u = s_, W = static_cast<float>(W_), H = static_cast<float>(H_);
  const Page p = page();
  draw_backdrop(p == Page::kWelcome ? 0.12f : 0.22f);
  const float left = std::round(140 * u), e = ease(t() / 0.5f);
  const float art_a = art_.ok() ? ease((now_ - art_.appeared_at) / 0.9f) : 0.0f;
  // The steps, along the top: a gold numeral and the step's name, the one now bright; night across the top of the
  // sky behind them so the dim ones read over the rose.
  fill_gradient_v(r_, {0, 0, W, std::round(124 * u)}, rgb(0x0e0410, 0.90f), rgb(0x0e0410, 0.80f));
  fill_gradient_v(r_, {0, std::round(124 * u), W, std::round(96 * u)}, rgb(0x0e0410, 0.80f), rgb(0x0e0410, 0));
  {
    const S names[4] = {S::kStepWelcome, S::kStepRomSet, S::kStepScreen, S::kStepControls};
    const int at = p == Page::kWelcome ? 0 : p == Page::kRomCheck ? 1 : p == Page::kOrientation ? 2 : 3;
    float x = left;
    const float cy = std::round(84 * u);
    for (int i = 0; i < 4; ++i) {
      if (i == 1 && !st.game) continue;
      const bool done = i < at, now = i == at;
      const float a = now ? 1.0f : done ? 0.78f : 0.66f;
      const std::string n = std::to_string(i + 1 - (!st.game && i > 1 ? 1 : 0));
      float end = type_mid(n, x, cy, Face::kNumerals, 2, Weight::kBold, 26 * u, SDL_FColor{1, 1, 1, a});
      end = type_mid(tr(names[i]), end + 14 * u, cy, Face::kSmall, 3, now ? Weight::kBold : Weight::kRegular, 23 * u,
                     rgb(kCream, a));
      if (done) check_mark(r_, end + 12 * u, cy, 0.7f * u, rgb(kGold, 0.9f));
      x = end + (done ? 44 : 22) * u;
      if (i < 3) {
        fill_rect(r_, {x, cy, 50 * u, std::max(1.0f, std::round(1.5f * u))}, rgb(kCream, 0.25f));
        x += 72 * u;
      }
    }
  }
  const float cw = std::min(820 * u, W * 0.46f);
  auto title_block = [&](const std::string &title, const std::string &lead, float y) {
    // Every page's title at the same scale, three times the chrome letters, broken onto a second line rather than
    // shrunk where it is longer than the column.
    const std::vector<std::string> lines = wrap_type(title, Face::kLarge, 3, cw);
    for (size_t l = 0; l < lines.size(); ++l) {
      if (l) y += 58 * u;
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
      fill_rect(r_, {left, y + 22 * u, 360 * u, std::round(4 * u)}, rgb(kCream, 0.15f));
      fill_rect(r_, {left, y + 22 * u, std::round(360 * u * st.art_progress), std::round(4 * u)}, rgb(kGold));
    }
  } else if (p == Page::kRomCheck && st.game) {
    float y = title_block(tr(S::kRomCheckTitle), tr(S::kRomCheckLead), 260 * u);
    y += 30 * u;
    const GameDesc &g = *st.game;
    const float rh = 64 * u, pad = 22 * u;
    fill_rect(r_, {left, y, cw, rh * 4 + 2 * pad}, rgb(kDeepNavy, 0.82f * e));
    fill_rect(r_, {left, y, std::round(5 * u), rh * 4 + 2 * pad}, rgb(kTeal, e));
    for (int i = 0; i < 4; ++i) {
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
    fill_gradient_v(r_, {0, std::round(y + anim * rh + 5 * u), left + cw, rh - 10 * u}, rgb(0x7d999b, 0.95f),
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
    const float mx = std::round(left + cw + 120 * u), mwid = std::round(W - mx - 140 * u);
    const float sw = mwid, sh = std::round(sw * 9 / 16), top = std::round(250 * u);
    fill_rect(r_, {mx - 18 * u, top - 18 * u, sw + 36 * u, sh + 36 * u}, rgb(0x090b16, 0.96f));
    stroke_rect(r_, {mx - 18 * u, top - 18 * u, sw + 36 * u, sh + 36 * u}, std::round(2 * u), rgb(kCream, 0.2f));
    fill_rect(r_, {mx + sw / 2 - 40 * u, top + sh + 18 * u, 80 * u, 50 * u}, rgb(0x090b16, 0.96f));
    fill_rect(r_, {mx + sw / 2 - 150 * u, top + sh + 64 * u, 300 * u, 16 * u}, rgb(0x090b16, 0.96f));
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
              rgb(0x090b16, 0.9f));
    type_mid(cap_text, mx + sw / 2 - capw / 2, capy, Face::kSmall, 3, Weight::kBold, 20 * u, rgb(kCream, 0.88f));
    keys.insert(keys.begin() + 1, {cap(Nav::kUp), tr(S::kChange)});
  } else if (p == Page::kControlsIntro) {
    float y = title_block(tr(S::kControlsTitle), tr(S::kControlsLead), 260 * u);
    y += 30 * u;
    const bool pad = !st.pad_name.empty();
    const std::string status = pad ? fmt(tr(S::kPadConnected), st.pad_name) : tr(S::kNoPad);
    float sy = y + 10 * u;
    for (const std::string &l : text_.wrap(status, Weight::kRegular, 26 * u, cw)) {
      text_.draw(l, left, sy + 26 * u, Weight::kRegular, 26 * u, rgb(pad ? kCream : kGold, 0.85f * e));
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
