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
#include "update.h"
#include "utf8.h"

namespace rg {

using namespace palette;

namespace {

enum Id {
  kIdPlay, kIdPractice, kIdReplays, kIdSettings, kIdControls, kIdRecords, kIdGames, kIdQuit,
  kIdResume, kIdSave, kIdLoad, kIdRestart, kIdQuitToMenu, kIdRestartReplay, kIdStopReplay, kIdWatchAgain,
  kIdBackToReplays,
  kIdRotation, kIdWindow, kIdScaling, kIdSmoothing, kIdFilter, kIdStrength, kIdBrightness, kIdVsync, kIdSide,
  kIdShotKey, kIdScreen,
  kIdVolume, kIdGameVolume, kIdLatency, kIdUiSounds,
  kIdRebind, kIdFreePlay, kIdHoldStart, kIdSwapPads, kIdResetAll, kIdResetPage,
  kIdOperator, kIdResetScores,
  kIdLanguage, kIdDataFolder, kIdGuide, kIdAbout, kIdCheckUpdates, kIdCheckNow,
  kIdGdCheck, kIdGdChange, kIdGdChoose, kIdGdFolder, kIdGdImport, kIdGdExport, kIdGdForget, kIdAskYes, kIdAskNo,
  kIdUpdOpen, kIdUpdLater, kIdUpdSkip,
  kIdGadgetLayout, kIdGadgetSpeed, kIdGadgetSpeedSide, kIdGadgetInputs, kIdGadgetInputsSide, kIdGadgetRank,
  kIdGadgetPower, kIdGadgetMedal, kIdGadgetLives, kIdGadgetItems, kIdGadgetBombs, kIdGadgetShield, kIdGadgetBoss,
  kIdGadgetPace, kIdCpuTiming,
};

enum class K { kAction, kLink, kChoice, kSlider, kToggle, kLocked, kKey };

const S kTabs[6] = {S::kTabDisplay, S::kTabSound, S::kTabControls, S::kTabGame, S::kTabSystem, S::kTabGadgets};
const S kGadgetLayoutNames[3] = {S::kOff, S::kGadgetCompact, S::kGadgetFull};
const S kGadgetPlaceNames[3] = {S::kOff, S::kSideLeft, S::kSideRight};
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

// Seconds after which every page's entrance has settled: a page shown again under a closed dialog starts there.
constexpr float kSettled = 5.0f;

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

// A row of the Controls page: a binding, or an entry as on the settings pages.
struct Ui::CtlRow {
  int bind;  // a binding, or -1
  int id;    // else the entry
  S label, note;
  K kind;
};

Ui::Ui(SDL_Renderer *r, Text &text, ArtTextures &art, Audio &audio, Settings &settings)
    : r_(r), text_(text), art_(art), audio_(audio), set_(settings) {
  tab_ = std::clamp(settings.settings_tab, 0, 5);
  sel_[Page::kTitle] = remembered_title(settings.title_index);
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
              {kIdReplays, S::kReplays, S::kReplaysNote, K::kLink},
              {kIdSettings, S::kSettings, S::kSettingsNote, K::kLink},
              {kIdControls, S::kControls, S::kControlsNote, K::kLink},
              {kIdRecords, S::kRecords, S::kRecordsNote, K::kLink},
              {kIdGames, S::kGamesKey, S::kGamesNote, K::kLink},
              {kIdQuit, S::kQuit, S::kQuitNote, K::kAction}};
    case Page::kPause:
      if (st_ && st_->replay)  // a replay playing: watched, not played
        return {{kIdResume, S::kResume, S::kResumeNote, K::kAction},
                {kIdRestartReplay, S::kRestartReplay, S::kRestartReplayNote, K::kAction},
                {kIdSettings, S::kSettings, S::kSettingsNote, K::kLink},
                {kIdControls, S::kControls, S::kControlsNote, K::kLink},
                {kIdStopReplay, S::kStopReplay, S::kStopReplayNote, K::kAction}};
      return {{kIdResume, S::kResume, S::kResumeNote, K::kAction},
              {kIdSave, S::kSaveState, S::kSaveStateNote, K::kLink},
              {kIdLoad, S::kLoadState, S::kLoadStateNote, K::kLink},
              {kIdRestart, S::kRestartCredit, S::kRestartCreditNote, K::kAction},
              {kIdSettings, S::kSettings, S::kSettingsNote, K::kLink},
              {kIdControls, S::kControls, S::kControlsNote, K::kLink},
              {kIdQuitToMenu, S::kQuitToMenu, S::kQuitToMenuNote, K::kAction}};
    case Page::kReplayEnd:
      return {{kIdWatchAgain, S::kWatchAgain, S::kWatchAgainNote, K::kAction},
              {kIdBackToReplays, S::kBackToReplays, S::kBackToReplaysNote, K::kAction}};
    case Page::kSettings:
      switch (tab_) {
        case 0: {
          std::vector<Item> rows = {{kIdRotation, S::kOrientation, S::kOrientationNote, K::kChoice},
                                    {kIdScaling, S::kScaling, S::kScalingNote, K::kChoice},
                                    {kIdSmoothing, S::kSmoothing, S::kSmoothingNote, K::kToggle},
                                    {kIdFilter, S::kScanlines, S::kScanlinesNote, K::kChoice},
                                    {kIdStrength, S::kFilterStrength, S::kFilterStrengthNote, K::kSlider},
                                    {kIdBrightness, S::kBrightness, S::kBrightnessNote, K::kSlider},
                                    {kIdSide, S::kSidePanels,
                                     gadget_bands() ? S::kSidePanelsNoteTall : S::kSidePanelsNote, K::kChoice}};
          // The screen the game is on, above the window mode: absent with one screen and none remembered.
          if (screen_row()) rows.push_back({kIdScreen, S::kScreenPick, S::kScreenPickNote, K::kChoice});
          rows.push_back({kIdWindow, S::kWindowMode, on_this_system(S::kWindowModeNote, S::kWindowModeNoteMac), K::kChoice});
          rows.push_back({kIdVsync, S::kVsync, S::kVsyncNote, K::kToggle});
          rows.push_back({kIdShotKey, S::kScreenshotKey, S::kScreenshotKeyNote, K::kKey});
          return rows;
        }
        case 1:
          return {{kIdVolume, S::kMasterVolume, S::kMasterVolumeNote, K::kSlider},
                  {kIdGameVolume, S::kGameVolume, S::kGameVolumeNote, K::kSlider},
                  {kIdLatency, S::kLatency, S::kLatencyNote, K::kChoice},
                  {kIdUiSounds, S::kUiSounds, S::kUiSoundsNote, K::kToggle}};
        case 2:
          return {{kIdRebind, S::kRebind, S::kRebindNote, K::kLink},
                  {kIdFreePlay, S::kFreePlay, S::kFreePlayNote, K::kToggle},
                  {kIdSwapPads, S::kSwapPads, S::kSwapPadsNote, K::kAction},
                  {kIdResetAll, S::kResetAll, S::kResetAllNote, K::kAction}};
        case 3:
          return {{kIdOperator, S::kOperatorMenu, S::kOperatorMenuNote, K::kAction},
                  {kIdCpuTiming, S::kCpuTiming, S::kCpuTimingNote, K::kToggle},
                  {kIdResetScores, S::kResetScores, S::kResetScoresNote, K::kLocked}};
        case 5: {
          // Then a row for each play gadget this game has, in the order they stack; one it has not is not here.
          // On a screen standing upright they sit above and below the game, and the rows say so.
          const bool bands = gadget_bands();
          std::vector<Item> rows = {
              {kIdGadgetLayout, S::kGadgetLayout, bands ? S::kGadgetLayoutNoteTall : S::kGadgetLayoutNote, K::kChoice},
              {kIdGadgetSpeed, S::kGadgetSpeed, S::kGadgetSpeedNote, K::kToggle},
              {kIdGadgetSpeedSide, bands ? S::kGadgetSpeedPlace : S::kGadgetSpeedSide,
               bands ? S::kGadgetPlaceNote : S::kGadgetSideNote, K::kChoice},
              {kIdGadgetInputs, S::kGadgetInputs, S::kGadgetInputsNote, K::kToggle},
              {kIdGadgetInputsSide, bands ? S::kGadgetInputsPlace : S::kGadgetInputsSide,
               bands ? S::kGadgetPlaceNote : S::kGadgetSideNote, K::kChoice}};
          const uint32_t has = st_ && st_->game ? gadget_set(st_->game->id) : 0;
          struct Row {
            uint32_t gadget;
            Item item;
          };
          const Row plays[] = {{kRankGadget, {kIdGadgetRank, S::kGadgetRank, S::kGadgetRankNote, K::kChoice}},
                               {kPowerGadget, {kIdGadgetPower, S::kGadgetPower, S::kGadgetPowerNote, K::kChoice}},
                               {kMedalGadget, {kIdGadgetMedal, S::kGadgetMedal, S::kGadgetMedalNote, K::kChoice}},
                               {kLivesGadget, {kIdGadgetLives, S::kGadgetLives, S::kGadgetLivesNote, K::kChoice}},
                               {kItemsGadget, {kIdGadgetItems, S::kGadgetItems, S::kGadgetItemsNote, K::kChoice}},
                               {kBombsGadget, {kIdGadgetBombs, S::kGadgetBombs, S::kGadgetBombsNote, K::kChoice}},
                               {kShieldGadget, {kIdGadgetShield, S::kGadgetShield, S::kGadgetShieldNote, K::kChoice}},
                               {kBossGadget, {kIdGadgetBoss, S::kGadgetBoss, S::kGadgetBossNote, K::kChoice}},
                               {kPaceGadget, {kIdGadgetPace, S::kGadgetPace, S::kGadgetPaceNote, K::kChoice}}};
          for (const Row &r : plays)
            if (has & r.gadget) rows.push_back(r.item);
          return rows;
        }
        default: {
          // Updates are the launcher's when it started the program: the rows say so and do nothing.
          const bool launcher = st_ && st_->updates_by_launcher;
          return {{kIdLanguage, S::kLanguage, S::kLanguageNote, K::kChoice},
                  {kIdCheckUpdates, S::kCheckUpdates, launcher ? S::kUpdatesByLauncher : S::kCheckUpdatesNote,
                   launcher ? K::kLocked : K::kToggle},
                  {kIdCheckNow, S::kCheckNow, launcher ? S::kUpdatesByLauncher : S::kCheckNowNote,
                   launcher ? K::kLocked : K::kAction},
                  {kIdDataFolder, S::kDataFolder, S::kDataFolderNote, K::kAction},
                  {kIdGuide, S::kGuideAgain, S::kGuideAgainNote, K::kAction},
                  {kIdAbout, S::kAbout, S::kAboutNote, K::kLink}};
        }
      }
    case Page::kGameData: {
      if (ask_ == 1)
        return {{kIdAskNo, S::kCancel, S::kGdForgetAskBody, K::kAction},
                {kIdAskYes, S::kGdForgetYes, S::kGdForgetAskBody, K::kAction}};
      if (ask_ == 2)
        return {{kIdAskNo, S::kCancel, S::kGdImportAskBody, K::kAction},
                {kIdAskYes, S::kGdImportYes, S::kGdImportAskBody, K::kAction}};
      return gd_rows();
    }
    case Page::kUpdate:
      return {{kIdUpdOpen, S::kUpdateOpen, S::kUpdateOpenNote, K::kAction},
              {kIdUpdLater, S::kUpdateLater, S::kUpdateLaterNote, K::kAction},
              {kIdUpdSkip, S::kUpdateSkip, S::kUpdateSkipNote, K::kAction}};
    default: return {};
  }
}

int Ui::count(Page p) const {
  switch (p) {
    case Page::kGameSelect: return static_cast<int>(games().size());
    case Page::kOrientation: return 4;
    case Page::kControls: return static_cast<int>(ctl_rows().size());
    case Page::kStates: return kStateSlots;
    case Page::kReplays: return st_ ? static_cast<int>(st_->replays.size()) : 0;
    case Page::kRecords: return st_ ? static_cast<int>(st_->records.achievements.size()) : 0;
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
  t = ((t % 6) + 6) % 6;
  if (t == tab_) return;
  tab_ = t;
  sel_[Page::kSettings] = 0;
  sel_anim_.erase(Page::kSettings);
  set_.settings_tab = t;
  settings_changed = true;
}

bool Ui::covers_game() const {
  return !stack_.empty() && (stack_.front() == Page::kPause || stack_.front() == Page::kRestarting ||
                             stack_.front() == Page::kReplayEnd);
}

void Ui::set_states_saving(bool save) {
  if (save == states_save_) return;
  states_save_ = save;
  armed_ = Armed::kNone;
  page_t0_ = now_ - 0.3f;  // the cards stay; only the words change
}

void Ui::open(Page p) {
  stack_.clear();
  if (p == Page::kTitle) stack_.push_back(Page::kGameSelect);  // the level above every game's own menu
  stack_.push_back(p);
  page_t0_ = now_;
  scroll_ = scroll_anim_ = 0;
  armed_ = Armed::kNone;
  if (const auto it = sel_.find(p); it != sel_.end()) it->second = std::clamp(it->second, 0, std::max(0, count(p) - 1));
  if (p == Page::kGameSelect && set_.last_game.size()) {
    const auto g = games();
    for (size_t i = 0; i < g.size(); ++i)
      if (set_.last_game == g[i].id) sel_[p] = static_cast<int>(i);
  }
}

int Ui::remembered_title(int i) const {
  const std::vector<Item> list = items(Page::kTitle);
  if (i < 0 || i >= static_cast<int>(list.size())) return 0;
  const int id = list[static_cast<size_t>(i)].id;
  return id == kIdQuit || id == kIdGames ? 0 : i;
}

void Ui::enter_game() {
  if (!set_.first_run_done) {
    open(Page::kWelcome);
    return;
  }
  // On Play when the menu was left by its Games entry (chosen again at once, it would only lead back here).
  const std::vector<Item> list = items(Page::kTitle);
  if (list[static_cast<size_t>(std::clamp(selection(Page::kTitle), 0, static_cast<int>(list.size()) - 1))].id == kIdGames)
    sel_[Page::kTitle] = 0;
  sel_anim_.erase(Page::kTitle);
  const int card = selection(Page::kGameSelect);
  open(Page::kTitle);
  sel_[Page::kGameSelect] = card;
}

void Ui::push(Page p) {
  stack_.push_back(p);
  page_t0_ = now_;
  if (p == Page::kAbout) scroll_ = scroll_anim_ = 0;
  if (p == Page::kSettings) sel_[Page::kSettings] = 0;
  if (p == Page::kControls) ctl_col_ = 1;
  armed_ = Armed::kNone;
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
    case Page::kReplayEnd:
      play(UiSound::kBack);
      actions.push_back(Action::kStopReplay);
      return;
    case Page::kGameSelect:
      // Back from the top level returns to the game's menu it came from; with no game running (its set forgotten)
      // there is none, and Back closes the program as the screens before the menus do.
      play(UiSound::kBack);
      if (st_ && !st_->machine_running) {
        actions.push_back(Action::kQuit);
        return;
      }
      if (!set_.first_run_done) {  // a first start that opened here: the game's menu is behind its guide
        enter_game();
        return;
      }
      stack_.push_back(Page::kTitle);
      page_t0_ = now_;
      return;
    case Page::kGameData:
      play(UiSound::kBack);
      if (ask_) {  // the question is let be
        ask_ = 0;
        sel_[Page::kGameData] = ask_sel_;
        return;
      }
      stack_.pop_back();
      page_t0_ = now_ - kSettled;
      return;
    case Page::kUpdate:  // as Later
      play(UiSound::kBack);
      stack_.pop_back();
      page_t0_ = now_ - kSettled;
      return;
    default: break;
  }
  if (stack_.size() <= 1) return;
  play(UiSound::kBack);
  stack_.pop_back();
  page_t0_ = now_;
  armed_ = Armed::kNone;
}

void Ui::play(UiSound s, float pitch) { audio_.ui(s, pitch); }

void Ui::toast(const std::string &s) {
  toast_ = s;
  toast_t0_ = now_;
}

void Ui::ask_import(const std::string &body) {
  if (page() != Page::kGameData) return;
  ask_ = 2;
  ask_t0_ = now_;
  ask_body_ = body;
  ask_sel_ = selection(Page::kGameData);
  sel_[Page::kGameData] = 0;  // Cancel first
}

bool Ui::animating(float now) const {
  // Everything else that moves eases out within a second of what started it (an input, a page opened): the program
  // keeps drawing for that long after each (App::poke), so it is not listed here.
  if (capture_ || screen_ask_) return true;  // the wait for a key, and the question about the screen, count down
  if (now - toast_t0_ < 3.3f || now - shake_t0_ < 0.35f) return true;
  if (note_session_ && note_seen_ < kSessionNoteFor && page() == Page::kTitle) return true;  // the session note's time
  if (now - page_t0_ < 1.4f || (ask_ && now - ask_t0_ < 0.8f)) return true;
  if (art_.ok() && now - art_.appeared_at < 2.6f) return true;  // the art fading in, the sky settling
  if (page() == Page::kRestarting) return true;
  if (st_ && (st_->saving || (st_->art_progress >= 0 && page() == Page::kWelcome) || !st_->data.busy.empty() ||
              st_->update_checking))
    return true;
  return false;
}

void Ui::move(int delta) {
  const Page p = page();
  const int n = count(p);
  if (n <= 0) return;
  int i = selection(p) + delta;
  if (p == Page::kSettings || p == Page::kGameSelect || p == Page::kOrientation || p == Page::kControls)
    i = std::clamp(i, 0, n - 1);
  else
    i = ((i % n) + n) % n;
  if (i == selection(p)) return;
  sel_[p] = i;
  if (p == Page::kTitle) {
    // The next start opens on the entry chosen last, but never on Games or Quit, which leave the menu.
    set_.title_index = remembered_title(i);
    settings_changed = true;
  }
  if (p == Page::kOrientation) {
    set_.rotation = i * 90;
    settings_changed = true;
  }
  play(UiSound::kMove, 1.0f + 0.03f * static_cast<float>(i));
}

bool Ui::gadget_bands() const {
  return st_ && st_->screen_w > 0 && st_->screen_h > 0 && layout_screen(set_, st_->screen_w, st_->screen_h).bands;
}

S Ui::place_name(int place) const {
  static const S kTall[3] = {S::kOff, S::kSideAbove, S::kSideBelow};
  const int i = std::clamp(place, 0, 2);
  return gadget_bands() ? kTall[i] : kGadgetPlaceNames[i];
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
      case kIdScreen: return screen_value(0);
      case kIdSide: return tr(kPanelNames[static_cast<int>(set_.side_panels)]);
      case kIdGadgetLayout: return tr(kGadgetLayoutNames[static_cast<int>(set_.gadget_layout)]);
      case kIdGadgetSpeedSide: return tr(place_name(set_.gadget_speed_side ? 2 : 1));
      case kIdGadgetInputsSide: return tr(place_name(set_.gadget_inputs_side ? 2 : 1));
      case kIdGadgetRank: return tr(place_name(static_cast<int>(set_.gadget_rank)));
      case kIdGadgetPower: return tr(place_name(static_cast<int>(set_.gadget_power)));
      case kIdGadgetShield: return tr(place_name(static_cast<int>(set_.gadget_shield)));
      case kIdGadgetLives: return tr(place_name(static_cast<int>(set_.gadget_lives)));
      case kIdGadgetMedal: return tr(place_name(static_cast<int>(set_.gadget_medal)));
      case kIdGadgetItems: return tr(place_name(static_cast<int>(set_.gadget_items)));
      case kIdGadgetBombs: return tr(place_name(static_cast<int>(set_.gadget_bombs)));
      case kIdGadgetBoss: return tr(place_name(static_cast<int>(set_.gadget_boss)));
      case kIdGadgetPace: return tr(place_name(static_cast<int>(set_.gadget_pace)));
      case kIdShotKey: {
        const Binding &b = set_.controls.bind[bind_index(Sys::kScreenshot)];
        std::string v;
        for (const std::string &k : b.keys) v += (v.empty() ? "" : " / ") + key_label(k);
        for (const std::string &k : b.pad) v += (v.empty() ? "" : " / ") + pad_label(k);
        return v.empty() ? tr(S::kKeyNone) : v;
      }
      case kIdLatency: return std::to_string(set_.latency_ms) + " " + tr(S::kMs);
      case kIdLanguage:
        return set_.language == "auto" ? format(tr(S::kLanguageAuto), {language_name(system_language())})
                                       : language_name(set_.language);
      default: return {};
    }
  }
  return {};
}

Ui::Slider Ui::slider(int id) const {
  switch (id) {
    case kIdStrength: return {set_.filter_strength, 10, 100, 10};
    case kIdBrightness: return {set_.brightness, 50, 150, 5};
    case kIdGameVolume: return {set_.volume_of(st_ && st_->game ? st_->game->id : set_.last_game), 50, 150, 5};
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
    case kIdGameVolume: set_.game_volume[st_ && st_->game ? st_->game->id : set_.last_game] = v; break;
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
    case kIdFreePlay: return set_.controls.free_play;
    case kIdHoldStart: return set_.controls.hold_start_pause;
    case kIdCheckUpdates: return set_.check_updates;
    case kIdGadgetSpeed: return set_.gadget_speed;
    case kIdGadgetInputs: return set_.gadget_inputs;
    case kIdCpuTiming: return set_.cpu_cache_timing;
    default: return set_.interface_sounds;
  }
}

void Ui::capture_input(const std::string &name, bool pad) {
  if (!capture_ || capture_bind_ < 0 || name.empty()) return;
  const std::string label = pad ? pad_label(name) : key_label(name);
  auto refuse = [&](S why) {
    play(UiSound::kLocked);
    shake_t0_ = now_;
    toast(fmt(tr(why), label));
  };
  if (pad ? reserved_pad(name) : reserved_key(name)) return refuse(S::kKeyReserved);
  // The Display page's row takes only an input no other action has; the Controls page takes any and shows the
  // actions that share it.
  if (capture_strict_ &&
      (pad ? pad_owner(set_.controls, name, capture_bind_) : key_owner(set_.controls, name, capture_bind_)) >= 0)
    return refuse(S::kKeyTaken);
  Binding &b = set_.controls.bind[static_cast<size_t>(capture_bind_)];
  std::vector<std::string> &cell = pad ? b.pad : b.keys;
  if (!capture_add_ || cell.empty()) {
    cell = {name};
  } else if (std::find(cell.begin(), cell.end(), name) == cell.end()) {
    // Joins the cell's first input; a cell holds kMaxInputs, so a further one takes the last place.
    if (static_cast<int>(cell.size()) >= kMaxInputs) cell.resize(static_cast<size_t>(kMaxInputs - 1));
    cell.push_back(name);
  }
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
    case kIdScreen: {
      // Automatic, then each screen connected from left to right, round; and the one remembered that is not
      // connected, while it is the choice.
      const std::vector<ScreenInfo> none;
      const std::vector<ScreenInfo> &list = st_ ? st_->screens : none;
      std::vector<ScreenChoice> choices = {ScreenChoice{}};
      for (const ScreenInfo &s : list) choices.push_back(choice_of(s, list));
      size_t at = 0;
      if (!set_.screen.automatic) {
        const int i = find_screen(set_.screen, list);
        if (i >= 0) {
          at = static_cast<size_t>(i) + 1;
        } else {
          choices.push_back(set_.screen);
          at = choices.size() - 1;
        }
      }
      const int n = static_cast<int>(choices.size());
      const size_t next = static_cast<size_t>(((static_cast<int>(at) + dir) % n + n) % n);
      if (next == at) return;
      set_.screen = choices[next];
      break;
    }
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
    case kIdFreePlay: set_.controls.free_play = !set_.controls.free_play; break;
    case kIdCheckUpdates: set_.check_updates = !set_.check_updates; break;
    case kIdGadgetLayout: set_.gadget_layout = step3(set_.gadget_layout, dir); break;
    case kIdGadgetSpeed: set_.gadget_speed = !set_.gadget_speed; break;
    case kIdGadgetInputs: set_.gadget_inputs = !set_.gadget_inputs; break;
    case kIdGadgetSpeedSide: set_.gadget_speed_side = set_.gadget_speed_side ? 0 : 1; break;
    case kIdGadgetInputsSide: set_.gadget_inputs_side = set_.gadget_inputs_side ? 0 : 1; break;
    case kIdGadgetRank: set_.gadget_rank = step3(set_.gadget_rank, dir); break;
    case kIdGadgetPower: set_.gadget_power = step3(set_.gadget_power, dir); break;
    case kIdGadgetShield: set_.gadget_shield = step3(set_.gadget_shield, dir); break;
    case kIdGadgetLives: set_.gadget_lives = step3(set_.gadget_lives, dir); break;
    case kIdGadgetMedal: set_.gadget_medal = step3(set_.gadget_medal, dir); break;
    case kIdGadgetItems: set_.gadget_items = step3(set_.gadget_items, dir); break;
    case kIdGadgetBombs: set_.gadget_bombs = step3(set_.gadget_bombs, dir); break;
    case kIdGadgetBoss: set_.gadget_boss = step3(set_.gadget_boss, dir); break;
    case kIdGadgetPace: set_.gadget_pace = step3(set_.gadget_pace, dir); break;
    case kIdCpuTiming:
      set_.cpu_cache_timing = !set_.cpu_cache_timing;
      // The board running now keeps its timing; a credit started from here takes the new one (App::start_machine).
      if (st_ && st_->machine_running) toast(tr(S::kCpuTimingNext));
      break;
    case kIdUiSounds:
      set_.interface_sounds = !set_.interface_sounds;
      audio_.set_ui_enabled(set_.interface_sounds);
      break;
    case kIdLanguage: {
      // Auto, then every language file found, round.
      std::vector<std::string> choices = {"auto"};
      for (const LanguageInfo &l : languages()) choices.push_back(l.code);
      size_t at = 0;
      for (size_t i = 0; i < choices.size(); ++i)
        if (choices[i] == set_.language) at = i;
      const int n = static_cast<int>(choices.size());
      set_.language = choices[static_cast<size_t>(((static_cast<int>(at) + dir) % n + n) % n)];
      set_language(set_.language);
      break;
    }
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
    case kIdGames:  // the level above, as Back goes to it
      play(UiSound::kConfirm);
      if (stack_.size() > 1)
        stack_.pop_back();
      else
        open(Page::kGameSelect);
      page_t0_ = now_;
      return;
    case kIdQuit: play(UiSound::kConfirm); actions.push_back(Action::kQuit); return;
    case kIdResume: play(UiSound::kConfirm); actions.push_back(Action::kResume); return;
    case kIdRestart: play(UiSound::kConfirm); actions.push_back(Action::kRestartCredit); return;
    case kIdQuitToMenu: play(UiSound::kConfirm); actions.push_back(Action::kQuitToMenu); return;
    case kIdSave:
    case kIdLoad:
      play(UiSound::kConfirm);
      states_save_ = it.id == kIdSave;
      push(Page::kStates);
      return;
    case kIdReplays:
      play(UiSound::kConfirm);
      actions.push_back(Action::kListReplays);
      push(Page::kReplays);
      return;
    case kIdRecords:
      play(UiSound::kConfirm);
      push(Page::kRecords);
      return;
    case kIdRestartReplay:
    case kIdWatchAgain: play(UiSound::kConfirm); actions.push_back(Action::kRestartReplay); return;
    case kIdStopReplay:
    case kIdBackToReplays: play(UiSound::kConfirm); actions.push_back(Action::kStopReplay); return;
    case kIdSettings:
      play(UiSound::kConfirm);
      tab_ = std::clamp(set_.settings_tab, 0, 5);
      if (tab_ == 2) tab_ = 1;
      push(Page::kSettings);
      return;
    case kIdControls:
    case kIdRebind:
      play(UiSound::kConfirm);
      push(Page::kControls);
      return;
    case kIdAbout: play(UiSound::kConfirm); push(Page::kAbout); return;
    case kIdShotKey:
      play(UiSound::kConfirm);
      capture_ = true;
      capture_strict_ = true;
      capture_add_ = false;
      capture_bind_ = bind_index(Sys::kScreenshot);
      capture_fits_ = false;  // until the prompt is drawn
      capture_t0_ = now_;
      return;
    case kIdSwapPads:
      if (st_ && st_->pads[0].empty() && st_->pads[1].empty()) {
        play(UiSound::kLocked);
        shake_t0_ = now_;
        toast(tr(S::kSwapPadsNone));
        return;
      }
      play(UiSound::kConfirm);
      actions.push_back(Action::kSwapPads);
      return;
    case kIdResetAll: {
      // Every binding and rate; free play is a setting and the pads stay where they are.
      Controls fresh = default_controls();
      fresh.free_play = set_.controls.free_play;
      fresh.pad_guid = set_.controls.pad_guid;
      set_.controls = fresh;
      play(UiSound::kConfirm);
      toast(tr(S::kControlsReset));
      settings_changed = true;
      return;
    }
    case kIdDataFolder: play(UiSound::kConfirm); actions.push_back(Action::kOpenDataFolder); return;
    case kIdCheckNow: play(UiSound::kConfirm); actions.push_back(Action::kCheckUpdatesNow); return;
    // The game data panel, for the game whose card is selected.
    case kIdGdCheck:
    case kIdGdChange:
    case kIdGdChoose:
    case kIdGdFolder:
    case kIdGdImport:
    case kIdGdExport:
      if (st_ && !st_->data.busy.empty()) {  // one thing at a time
        play(UiSound::kLocked);
        shake_t0_ = now_;
        return;
      }
      play(UiSound::kConfirm);
      action_index = selection(Page::kGameSelect);
      actions.push_back(it.id == kIdGdCheck    ? Action::kCheckRomSet
                        : it.id == kIdGdFolder ? Action::kOpenGameFolder
                        : it.id == kIdGdImport ? Action::kImportScores
                        : it.id == kIdGdExport ? Action::kExportScores
                                               : Action::kChooseRomSet);
      return;
    case kIdGdForget:
      play(UiSound::kConfirm);
      ask_ = 1;
      ask_t0_ = now_;
      ask_sel_ = selection(Page::kGameData);
      sel_[Page::kGameData] = 0;  // Cancel first: forgetting takes a second, deliberate press
      return;
    case kIdAskNo:
      play(UiSound::kBack);
      ask_ = 0;
      sel_[Page::kGameData] = ask_sel_;
      return;
    case kIdAskYes:
      play(UiSound::kConfirm);
      action_index = selection(Page::kGameSelect);
      actions.push_back(ask_ == 1 ? Action::kForgetRomSet : Action::kImportConfirm);
      ask_ = 0;
      sel_[Page::kGameData] = 0;
      return;
    case kIdUpdOpen:
    case kIdUpdLater:
    case kIdUpdSkip:
      play(it.id == kIdUpdLater ? UiSound::kBack : UiSound::kConfirm);
      if (it.id == kIdUpdOpen) actions.push_back(Action::kOpenRelease);
      if (it.id == kIdUpdSkip) actions.push_back(Action::kSkipVersion);
      if (stack_.size() > 1) stack_.pop_back();
      page_t0_ = now_ - kSettled;  // the page under the dialog does not come in again
      return;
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
  if (capture_) return;  // waiting for a key or a pad input (capture_input)
  if (d != Device::kMouse) device_ = d;
  if (screen_ask_) {  // the question over the page takes every press until it is answered
    screen_ask_nav(n);
    return;
  }
  const Page p = page();
  if (n == Nav::kBack) {
    back();
    return;
  }
  if (p == Page::kControls) {
    ctl_nav(n);
    return;
  }
  if (p == Page::kStates) {
    states_nav(n);
    return;
  }
  if (p == Page::kReplays) {
    replays_nav(n);
    return;
  }
  if (p == Page::kRecords) {
    records_nav(n);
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
        if (p == Page::kWelcome) push(guide_shows_set() ? Page::kRomCheck : Page::kOrientation);
        if (p == Page::kRomCheck) push(Page::kOrientation);
        if (p == Page::kOrientation) push(Page::kControlsIntro);
        if (p == Page::kControlsIntro) actions.push_back(Action::kFirstRunDone);
      }
      return;
    }
    case Page::kGameSelect: {
      if (n == Nav::kLeft || n == Nav::kUp) move(-1);
      if (n == Nav::kRight || n == Nav::kDown) move(+1);
      const GameDesc &g = games()[static_cast<size_t>(selection(p))];
      // The card's Game data button; a game that can be played but has no set opens it too, to choose one.
      if (n == Nav::kAlt || (n == Nav::kConfirm && g.playable && st_ && !(st_->game == &g && st_->machine_running))) {
        if (!g.playable) {
          play(UiSound::kLocked);
          shake_t0_ = now_;
          toast(tr(S::kGdLaterGame));
          return;
        }
        play(UiSound::kConfirm);
        action_index = selection(p);
        const auto kept = set_.rom_set.find(g.id);
        const bool has_set = kept != set_.rom_set.end() && !kept->second.empty();
        actions.push_back(n == Nav::kConfirm && has_set ? Action::kSwitchGame : Action::kOpenGameData);
        ask_ = 0;
        sel_[Page::kGameData] = 0;
        sel_anim_.erase(Page::kGameData);
        push(Page::kGameData);
        return;
      }
      if (n == Nav::kConfirm) {
        if (!g.playable || !st_ || st_->game != &g) {
          play(UiSound::kLocked);
          shake_t0_ = now_;
          const auto kept = set_.rom_set.find(g.id);
          if (!g.playable && kept != set_.rom_set.end() && !kept->second.empty())
            toast(format(tr(S::kCardSetKeptNote), {path_to_utf8(path_from_utf8(kept->second).filename())}));
          else
            toast(tr(g.playable ? S::kCardNoSet : S::kCardLaterNote));
          return;
        }
        play(UiSound::kConfirm);
        set_.last_game = g.id;
        settings_changed = true;
        enter_game();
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
  // The list pages: title, pause, settings, the game data panel and the dialogs.
  const std::vector<Item> list = items(p);
  if (p == Page::kGameData && n == Nav::kAlt && !ask_) {
    // The second way to pick: a folder rather than a file.
    const int i = selection(p);
    const int id = i < static_cast<int>(list.size()) ? list[static_cast<size_t>(i)].id : -1;
    if (id == kIdGdChange || id == kIdGdChoose || id == kIdGdImport) {
      if (st_ && !st_->data.busy.empty()) {
        play(UiSound::kLocked);
        shake_t0_ = now_;
        return;
      }
      play(UiSound::kConfirm);
      action_index = selection(Page::kGameSelect);
      actions.push_back(id == kIdGdImport ? Action::kImportScoresFolder : Action::kChooseRomFolder);
    }
    return;
  }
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
  if (screen_ask_) {  // only the question's two buttons
    for (const Hit &h : hits_)
      if (h.kind == 9 && inside(h.r, x, y)) {
        device_ = Device::kMouse;
        if (h.index != screen_ask_sel_) play(UiSound::kMove);
        screen_ask_sel_ = h.index;
      }
    return;
  }
  for (const Hit &h : hits_) {
    if (!inside(h.r, x, y)) continue;
    device_ = Device::kMouse;
    if (h.kind == 7) {  // a cell of the Controls page
      if (h.index / 3 != selection(Page::kControls) || h.index % 3 != ctl_col_) play(UiSound::kMove);
      sel_[Page::kControls] = h.index / 3;
      ctl_col_ = h.index % 3;
      return;
    }
    if ((h.kind == 2 || h.kind == 3) && page() == Page::kControls) {  // a rate's chevron: its row's rate cell
      const auto rows = ctl_rows();
      if (h.index < static_cast<int>(rows.size()) && rows[static_cast<size_t>(h.index)].bind >= 0) {
        if (h.index != selection(Page::kControls) || ctl_col_ != 0) play(UiSound::kMove);
        sel_[Page::kControls] = h.index;
        ctl_col_ = 0;
      }
      return;
    }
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

bool Ui::target(int kind, int index, float &x, float &y) const {
  for (const Hit &h : hits_)
    if (h.kind == kind && h.index == index) {
      x = h.r.x + h.r.w / 2;
      y = h.r.y + h.r.h / 2;
      return true;
    }
  return false;
}

void Ui::mouse_down(float x, float y, int button) {
  device_ = Device::kMouse;
  if (screen_ask_) {  // a button of the question, or a right click for Go back; nothing under it
    if (button == SDL_BUTTON_RIGHT) {
      screen_ask_nav(Nav::kBack);
      return;
    }
    for (const Hit &h : hits_)
      if (button == SDL_BUTTON_LEFT && h.kind == 9 && inside(h.r, x, y)) {
        screen_ask_sel_ = h.index;
        screen_ask_nav(Nav::kConfirm);
      }
    return;
  }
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
        if (p == Page::kControls)
          set_controls_tab(h.index);
        else if (p == Page::kStates)
          set_states_saving(h.index == 0);
        else
          set_tab(h.index);
        play(UiSound::kPage);
        break;
      case 7: {  // a cell of the Controls page
        const auto rows = ctl_rows();
        sel_[p] = h.index / 3;
        ctl_col_ = h.index % 3;
        if (h.index / 3 < static_cast<int>(rows.size())) ctl_activate(rows[static_cast<size_t>(h.index / 3)], ctl_col_, false);
        break;
      }
      case 2:
      case 3: {
        if (p == Page::kControls) {
          const auto rows = ctl_rows();
          sel_[p] = h.index;
          if (h.index < static_cast<int>(rows.size()) && rows[static_cast<size_t>(h.index)].bind >= 0) ctl_col_ = 0;
          if (h.index < static_cast<int>(rows.size()))
            ctl_activate(rows[static_cast<size_t>(h.index)], 0, h.kind == 2);  // a rate's chevrons, or a toggle's
          break;
        }
        const auto list = items(p);
        sel_[p] = h.index;
        if (h.index < static_cast<int>(list.size())) adjust(list[static_cast<size_t>(h.index)], h.kind == 2 ? -1 : 1);
        break;
      }
      case 4: nav(static_cast<Nav>(h.index), Device::kMouse); break;
      case 8:  // a card's Game data button
        sel_[Page::kGameSelect] = h.index;
        nav(Nav::kAlt, Device::kMouse);
        break;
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
  if (screen_ask_) return;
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

// A small cross, the check mark's opposite: a file that is not right.
void cross_mark(SDL_Renderer *r, float x, float cy, float u, SDL_FColor c) {
  const float s = 7 * u;
  thick_line(r, x, cy - s, x + 2 * s, cy + s, 3 * u, c);
  thick_line(r, x, cy + s, x + 2 * s, cy - s, 3 * u, c);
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

// How each of the game's faces sets words. The small face (the play screen's) in capitals, as the game sets it: its
// small letters read wrongly out of context (its g is drawn like an 8). The large face (the score table's) as the
// text is written, in mixed case as the game sets "Today's Heroes", and an abbreviation (ROM, MAME, OK) in the
// capitals it is written in: shown as "Rom" or "Mame" it reads as a word.
std::string cased(const std::string &s, Face f) { return f == Face::kLarge ? s : upper(s); }

}  // namespace

// A game without the gold numerals (Pink Sweets) sets numbers in its large face, whose 16 x 16 cells hold the same
// digits in chrome.
Face Ui::face_for(Face f) const {
  return f == Face::kNumerals && !art_.type().ok(Face::kNumerals) ? Face::kLarge : f;
}

bool Ui::game_face(const std::string &s, Face f) const {
  f = face_for(f);
  return art_.type().covers(f, cased(s, f));
}

float Ui::row_for(Face f, int k, float row_h) const {
  return std::max(row_h, std::ceil(type_depth(f, k) + 6 * s_));
}

int Ui::scale_of(int k) const { return std::max(1, static_cast<int>(std::lround(static_cast<float>(k) * s_))); }

float Ui::type_depth(Face f, int k) const {
  f = face_for(f);
  const GameType &gt = art_.type();
  if (!gt.ok(f)) return 0;
  return static_cast<float>((gt.baseline(f) + gt.descent(f) - gt.cap_top(f)) * scale_of(k));
}

float Ui::type_descent(Face f, int k) const {
  f = face_for(f);
  return art_.type().ok(f) ? static_cast<float>(art_.type().descent(f) * scale_of(k)) : 0.0f;
}

float Ui::type_width(const std::string &s, Face f, int k, Weight w, float px) const {
  f = face_for(f);
  if (game_face(s, f)) return art_.type().width(cased(s, f), f, scale_of(k));
  return text_.width(s, w, px);
}

float Ui::type_mid(const std::string &s, float x, float cy, Face f, int k, Weight w, float px, SDL_FColor c) {
  f = face_for(f);
  if (game_face(s, f)) {
    const GameType &gt = art_.type();
    const int kk = scale_of(k);
    // The middle of the line's whole depth, from the capitals' top to the foot of the tails below the line, so a
    // line keeps its place whatever letters it holds and its tails stay as clear of a band's edge as its capitals.
    const float mid =
        (static_cast<float>(gt.cap_top(f)) + static_cast<float>(gt.baseline(f) + gt.descent(f))) / 2;
    return art_.type().draw(cased(s, f), x, cy - mid * static_cast<float>(kk), f, kk, c);
  }
  return text_mid(text_, s, x, cy, w, px, c);
}

float Ui::type_base(const std::string &s, float x, float base, Face f, int k, Weight w, float px, SDL_FColor c) {
  f = face_for(f);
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
  // Until the game's art is there, plain night, flat: nothing the program draws stands in for the art.
  if (art_a < 1) fill_rect(r_, {0, 0, W, H}, rgb(kBackNight));
  if (!st_ || !st_->game) return;
  if (tall_) {
    // Upright: the sky across the top at a whole-number scale wider than the screen, the rose high and in the middle,
    // its foot fading into night, where the words are; it settles into place from above as it appears.
    if (SDL_Texture *sky = art_.sky_soft(); sky && art_a > 0) {
      const int k = std::max(1, static_cast<int>(std::ceil(W * 1.25f / 240.0f)));
      const float side = 240.0f * static_cast<float>(k);
      const float drift = std::round((1 - ease((now_ - art_.appeared_at) / 2.4f)) * 28 * u);
      const float x0 = std::round((W - side) / 2), y0 = -std::round(side * 0.10f) - drift;
      const float foot = y0 + side;
      if (foot < H) fill_rect(r_, {0, foot - 1, W, H - foot + 1}, rgb(kBackNight, art_a));
      SDL_SetTextureAlphaModFloat(sky, art_a);
      const SDL_FRect dst{x0, y0, side, side};
      SDL_RenderTexture(r_, sky, nullptr, &dst);
      SDL_SetTextureAlphaModFloat(sky, 1);
      fill_gradient_v(r_, {0, foot - 360 * u, W, 360 * u}, rgb(kBackNight, 0), rgb(kBackNight, art_a));
    }
    // Night over all of it, as over the words' side of a wide screen: upright the words go across the whole width
    // from the top, so the rose shows through a veil there (the heading and first lines read against it) and the
    // night closes in below it.
    fill_gradient_v(r_, {0, 0, W, std::round(H * 0.48f)}, rgb(kNight, 0.70f), rgb(kNight, 0.80f));
    fill_rect(r_, {0, std::round(H * 0.48f), W, H - std::round(H * 0.48f)}, rgb(kNight, 0.80f));
    fill_gradient_v(r_, {0, H * 0.78f, W, H * 0.22f}, rgb(kDusk, 0), rgb(kDusk, 0.70f));
    fill_gradient_v(r_, {0, 0, W, H * 0.08f}, rgb(kShade, 0.40f), rgb(kShade, 0));
    if (dim > 0) fill_rect(r_, {0, 0, W, H}, rgb(kDeepNavy, dim));
    return;
  }
  if (SDL_Texture *sky = art_.sky_soft(); sky && art_a > 0) {
    // The title screen's sky, as the poster has it: the huge pale rose in the crimson sky with its dark cloud, at a
    // whole-number scale that fills the height, standing at the right; smoothed, not blurred, so it stays a picture.
    // To its left plain night, the picture's left edge fading into it (nothing of the picture is stretched). It
    // settles into place as it appears, slower than what stands before it, for depth; then it rests, so a menu left
    // alone is still and the program draws nothing.
    const int k = std::max(1, static_cast<int>(std::ceil(H * 1.3f / 240.0f)));
    const float side = 240.0f * static_cast<float>(k);
    const float drift = std::round((1 - ease((now_ - art_.appeared_at) / 2.4f)) * 28 * u);
    const float x0 = W - side + 120 * u + drift, y0 = -std::round(side * 0.04f);
    if (x0 > 0) fill_rect(r_, {0, 0, x0 + 1, H}, rgb(kBackNight, art_a));
    SDL_SetTextureAlphaModFloat(sky, art_a);
    const SDL_FRect dst{x0, y0, side, side};
    SDL_RenderTexture(r_, sky, nullptr, &dst);
    SDL_SetTextureAlphaModFloat(sky, 1);
    if (x0 > 0) fill_gradient_h(r_, {x0, 0, 300 * u, H}, rgb(kBackNight, art_a), rgb(kBackNight, 0));
  }
  // Night toward the left, where the words are, and at the foot; the sky stays crimson where it shows.
  fill_rect(r_, {0, 0, std::round(W * 0.30f), H}, rgb(kNight, 0.80f));
  fill_gradient_h(r_, {std::round(W * 0.30f), 0, W * 0.42f, H}, rgb(kNight, 0.80f), rgb(kNight, 0));
  fill_gradient_v(r_, {0, H * 0.62f, W, H * 0.38f}, rgb(kDusk, 0), rgb(kDusk, 0.70f));
  fill_gradient_v(r_, {0, 0, W, H * 0.14f}, rgb(kShade, 0.40f), rgb(kShade, 0));
  if (dim > 0) fill_rect(r_, {0, 0, W, H}, rgb(kDeepNavy, dim));
}

void Ui::draw_header(const std::string &title, float y) {
  const float u = s_, left = edge();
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
    case Nav::kAdd: return pad ? "X" : "Shift+Enter";
    case Nav::kUp:
    case Nav::kDown: return "↑↓";
    case Nav::kLeft:
    case Nav::kRight: return "←→";
  }
  return {};
}

void Ui::draw_keys(const std::vector<std::pair<std::string, std::string>> &keys, float left_px, float gap_px,
                   float max_w) {
  if (under_) return;  // a page under a dialog: the dialog's keys are the ones
  if (tall_) {
    draw_keys_tall(keys, left_px == 140 ? edge() / s_ : left_px, gap_px, max_w);
    return;
  }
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
        for (const Nav n : {Nav::kConfirm, Nav::kBack, Nav::kPrevTab, Nav::kNextTab, Nav::kAlt, Nav::kAdd})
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

void Ui::draw_keys_tall(const std::vector<std::pair<std::string, std::string>> &keys, float left_px, float gap_px,
                        float max_w) {
  // As along a wide screen's foot, but where the line is longer than the room it goes on in a second row above it,
  // rather than off the screen.
  const float u = s_, left = std::round(left_px * u), foot = std::round(static_cast<float>(H_) - 64 * u);
  const float e = ease((t() - 0.15f) / 0.5f);
  const float room = max_w > 0 ? max_w : static_cast<float>(W_) - left - edge();
  auto width_of = [&](const std::pair<std::string, std::string> &kw, int k) {
    const auto &[key, what] = kw;
    const float kwid = key == "↑↓" ? 36 * u : key == "←→" ? 22 * u : type_width(key, Face::kSmall, k, Weight::kBold, 22 * u);
    return kwid + 14 * u + type_width(what, Face::kSmall, k, Weight::kRegular, 24 * u);
  };
  int k = 3;
  float all = 0;
  for (const auto &kw : keys) all += width_of(kw, 3) + gap_px * u;
  if (all - gap_px * u > room) k = 2;
  // The rows, filled in order.
  std::vector<std::vector<size_t>> rows(1);
  float x = 0;
  for (size_t i = 0; i < keys.size(); ++i) {
    const float wk = width_of(keys[i], k);
    if (!rows.back().empty() && x + wk > room) {
      rows.emplace_back();
      x = 0;
    }
    rows.back().push_back(i);
    x += wk + gap_px * u;
  }
  const float pitch = std::round(48 * u);
  for (size_t r = 0; r < rows.size(); ++r) {
    const float ky = foot - pitch * static_cast<float>(rows.size() - 1 - r);
    float kx = left;
    for (const size_t i : rows[r]) {
      const auto &[key, what] = keys[i];
      const bool arrows = key == "↑↓" || key == "←→";
      float end = arrows ? draw_arrows(kx, ky, key == "↑↓", rgb(kGold, e))
                         : type_mid(key, kx, ky, Face::kSmall, k, Weight::kBold, 22 * u, rgb(kGold, e));
      end = type_mid(what, end + 14 * u, ky, Face::kSmall, k, Weight::kRegular, 24 * u, rgb(kCream, 0.9f * e));
      Nav which = Nav::kConfirm;
      for (const Nav n : {Nav::kConfirm, Nav::kBack, Nav::kPrevTab, Nav::kNextTab, Nav::kAlt, Nav::kAdd})
        if (cap(n) == key) which = n;
      if (!arrows) hits_.push_back({{kx, ky - 22 * u, end - kx, 44 * u}, 4, static_cast<int>(which)});
      kx = end + gap_px * u;
    }
  }
  // A short note (a locked entry chosen), fading after a few seconds, over the keys at the right.
  const float age = now_ - toast_t0_;
  if (!toast_.empty() && age < 3.2f) {
    const float a = clamp01(age / 0.15f) * clamp01((3.2f - age) / 0.5f);
    const float px = 24 * u, ky = foot - pitch * static_cast<float>(rows.size());
    const float tw = std::min(text_.width(toast_, Weight::kRegular, px), static_cast<float>(W_) - 2 * edge() - 40 * u);
    const float tx = static_cast<float>(W_) - edge() - tw;
    fill_gradient_h(r_, {tx - 160 * u, ky - 30 * u, static_cast<float>(W_) - tx + 160 * u, 60 * u}, rgb(kDeepNavy, 0),
                    rgb(kDeepNavy, 0.9f * a));
    padlock(r_, tx - 30 * u, ky - 5 * u, u, rgb(kGold, a));
    text_mid(text_, elide_end(text_, toast_, Weight::kRegular, px, tw + 1), tx, ky, Weight::kRegular, px,
             rgb(kCream, 0.92f * a));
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
    fill_gradient_v(r_, {0, by + 6 * u, bw, row_h - 12 * u}, rgb(kTealLight, 0.95f), rgb(kTealDark, 0.95f));
    fill_rect(r_, {0, by + 6 * u, bw, std::max(1.0f, 1.5f * u)}, rgb(kTealRule, 0.6f));
    fill_rect(r_, {bw - 4 * u, by + 6 * u, 4 * u, row_h - 12 * u}, rgb(kCrimson, e));
    int ew = 0, eh = 0;
    if (emblem && art_.get("emblem", &ew, &eh)) {
      const int ke = std::max(1, static_cast<int>(std::floor((row_h - 6 * u) / static_cast<float>(eh))));
      draw_piece("emblem", x - 26 * u - static_cast<float>(ew * ke) / 2, by + (row_h - static_cast<float>(eh * ke)) / 2,
                 ke, e, false);
    }
    // Without the game's emblem (before the art is there) the band alone marks the entry: nothing drawn stands in
    // for it.
  }
  {
    // One scale for the whole list, the largest up to `k` at which every entry fits on the band: as wide as its room,
    // and as deep as the band with a margin above the capitals and below the tails.
    std::vector<std::string> labels;
    for (const Item &it : list) labels.push_back(tr(it.label));
    k = fit_scale(labels, Face::kLarge, k, label_w);
    while (k > 1 && type_depth(Face::kLarge, k) > row_h - 12 * u - 8 * u + 0.5f) --k;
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
  // Rows deep enough for the chrome letters' tails below the line (p, y, g) to stay on the band, and eight of them
  // above the keys.
  const float row_h = kTitleRow * u, list_y = std::max(y + 54 * u, 342 * u);
  draw_list(list, Page::kTitle, left + 44 * u, list_y, row_h, left + 560 * u, 3, 42 * u, true, 460 * u);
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
  draw_list(list, Page::kTitle, left + 44 * u, list_y, row_h, left + 560 * u, 3, 42 * u, true, 460 * u);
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
      text_mid(text_, st.replay_when, x + 16 * u, my, Weight::kRegular, 20 * u, rgb(kCream, 0.75f * e));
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
  const float row_h = 84 * u, ly = 280 * u;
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
    const float my = std::round(H - 148 * u);
    fill_rect(r_, {left, my - 40 * u, 44 * u, std::max(1.0f, std::round(2 * u))}, rgb(kCream, 0.22f * e));
    if (st.replay) {
      const float x = type_mid(tr(S::kBadgeReplay), left, my, Face::kSmall, 2, Weight::kBold, 18 * u, rgb(kGold, e));
      text_mid(text_, st.replay_when, x + 16 * u, my, Weight::kRegular, 20 * u, rgb(kCream, 0.75f * e));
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
  const InkLog::Region in_panel(ink_log(), "the settings rows", {x, y, w, row_h * static_cast<float>(list.size()) + 2 * pad});
  {
    const float by = std::round(y + pad + anim * row_h);
    fill_gradient_v(r_, {x, by, w, row_h}, rgb(kTealLight, 0.92f), rgb(kTealDark, 0.92f));
    fill_rect(r_, {x, by, 5 * u, row_h}, rgb(kCrimson, 1));
  }
  for (size_t i = 0; i < list.size(); ++i) {
    const Item &it = list[i];
    const bool on = static_cast<int>(i) == sel;
    const float ry = y + pad + static_cast<float>(i) * row_h, cy = std::round(ry + row_h / 2);
    const float e = ease((t() - 0.03f * static_cast<float>(i)) / 0.4f);
    const bool locked = it.kind == K::kLocked;
    // A row that does nothing as things are (the filter's strength with no filter) is dim, but can still be set.
    const bool idle = (it.id == kIdStrength && set_.filter == Filter::kOff) || gadget_row_idle(it.id);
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
          const Binding &b = set_.controls.bind[bind_index(Sys::kScreenshot)];
          std::vector<std::string> shown;
          for (const std::string &k : b.keys) shown.push_back(key_label(k));
          for (const std::string &k : b.pad) shown.push_back(pad_label(k));
          float vx = rx + 6 * u;
          for (auto v = shown.rbegin(); v != shown.rend(); ++v) {
            const float vw = type_width(*v, Face::kSmall, 3, Weight::kBold, 24 * u);
            vx -= vw;
            // A keycap: a thin cream frame around the name.
            stroke_rect(r_, {std::round(vx - 12 * u), cy - std::round(20 * u), std::round(vw + 24 * u), std::round(40 * u)},
                        std::max(1.0f, std::round(1.5f * u)), rgb(kCream, (on ? 0.55f : 0.3f) * e));
            type_mid(*v, vx, cy, Face::kSmall, 3, Weight::kBold, 24 * u, rgb(kGold, (on ? 1.0f : 0.8f) * e));
            vx -= 44 * u;
          }
          if (shown.empty()) {
            const std::string v = tr(S::kKeyNone);
            type_mid(v, rx - type_width(v, Face::kLarge, 2, Weight::kBold, vpx), cy, Face::kLarge, 2, Weight::kBold, vpx, ink);
          }
        }
        break;
      }
      case K::kChoice:
      case K::kToggle: {
        // The value between two chevrons, bright on the selected row. A screen's long name is shortened to the room
        // right of the row's name.
        // (In the program's own face where the game's is too wide for it, and shortened only if that is too.)
        std::string v = row_value(it.label);
        bool plain = false;
        if (it.id == kIdScreen) {
          const float room = rx - 50 * u - (label_end + 48 * u);
          if (type_width(v, Face::kLarge, 2, Weight::kBold, vpx) > room) {
            v = screen_value(room);
            plain = true;
          }
        }
        const float vw = plain ? text_.width(v, Weight::kBold, vpx) : type_width(v, Face::kLarge, 2, Weight::kBold, vpx);
        const float arrows = on ? 1.0f : 0.35f;
        chevron(r_, rx - vw - 34 * u, cy, 9 * u, std::max(2.0f, 3 * u), -1, rgb(kGold, arrows * e));
        if (plain)
          text_mid(text_, v, rx - vw - 16 * u, cy, Weight::kBold, vpx, ink);
        else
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
        if (it.id == kIdBrightness || it.id == kIdGameVolume) {
          // Where the picture is as the board made it, or the game as loud as the others.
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

bool Ui::gadget_row_idle(int id) const {
  if (id < kIdGadgetSpeed || id > kIdGadgetPace) return false;
  const GadgetPlan plan = plan_gadgets(set_, W_, H_, 1, st_ && st_->game ? gadget_set(st_->game->id) : 0);
  using Off = GadgetPlan::Off;
  if (plan.off == Off::kLayout || plan.off == Off::kRotated || plan.off == Off::kNoRoom) return true;
  if (id == kIdGadgetSpeedSide) return !set_.gadget_speed;
  if (id == kIdGadgetInputsSide) return !set_.gadget_inputs;
  return false;
}

int Ui::rows_in_use() const {
  int n = 0;
  for (const Item &it : items(Page::kSettings)) n += gadget_row_idle(it.id) ? 0 : 1;
  return n;
}

void Ui::draw_gadgets_preview(const UiState &st, float x, float y, float w, float h) {
  const std::vector<Item> list = items(Page::kSettings);
  const int sel = std::clamp(selection(Page::kSettings), 0, static_cast<int>(list.size()) - 1);
  draw_gadgets_side(st, x, y, w, list[static_cast<size_t>(sel)].label, list[static_cast<size_t>(sel)].note, h);
}

float Ui::draw_row_note(float x, float y, float w) {
  const std::vector<Item> list = items(Page::kSettings);
  const int sel = selection(Page::kSettings);
  if (sel < 0 || sel >= static_cast<int>(list.size())) return y;
  const float u = s_, e = ease((t() - 0.1f) / 0.5f);
  fill_rect(r_, {x, y, 44 * u, std::max(1.0f, std::round(2 * u))}, rgb(kGold, 0.95f * e));
  float ty = y + 44 * u;
  std::string note = tr(list[static_cast<size_t>(sel)].note);
  if (list[static_cast<size_t>(sel)].id == kIdGameVolume && st_ && st_->game)
    note = format(note.c_str(), {japanese() ? st_->game->title_ja : st_->game->title_en});
  for (const std::string &l : text_.wrap(note, Weight::kRegular, 22 * u, w)) {
    text_.draw(l, x, ty, Weight::kRegular, 22 * u, rgb(kCream, 0.8f * e));
    ty += 33 * u;
  }
  return ty;
}

void Ui::draw_display_preview(const UiState &st, float x, float y, float w, float h) {
  const float u = s_, e = ease((t() - 0.1f) / 0.5f);
  const float sw = static_cast<float>(std::max(1, st.screen_w)), sh = static_cast<float>(std::max(1, st.screen_h));
  if (h > 0) {
    draw_display_preview_tall(st, x, y, w, h);
    return;
  }
  // The whole screen as the game will show it, in a thin dark bezel: every setting shows here as it changes.
  const float mw = std::round(w), mh = std::round(w * sh / sw), bz = std::round(12 * u);
  const SDL_FRect mon{std::round(x), std::round(y), mw, mh};
  const SDL_FRect bezel{mon.x - bz, mon.y - bz, mw + 2 * bz, mh + 2 * bz};
  fill_rect(r_, {bezel.x + 8 * u, bezel.y + 18 * u, bezel.w, bezel.h}, rgb(0x000000, 0.35f * e));
  fill_rect(r_, bezel, rgb(kPlate, 0.97f * e));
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
    fill_rect(r_, {loupe.x, loupe.y, std::round(cw + 28 * u), std::round(34 * u)}, rgb(kPlate, 0.9f * e));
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

void Ui::draw_display_preview_tall(const UiState &st, float x, float y, float w, float h) {
  // The whole screen as the game will show it, as high as the room, in its bezel at the left; at its right the part
  // up close, then what the selected row does.
  const float u = s_, e = ease((t() - 0.1f) / 0.5f);
  const float sw = static_cast<float>(std::max(1, st.screen_w)), sh = static_cast<float>(std::max(1, st.screen_h));
  const float bz = std::round(12 * u);
  float mh = std::round(h - 2 * bz), mw = std::round(mh * sw / sh);
  if (mw > w * 0.5f) {
    mw = std::round(w * 0.5f);
    mh = std::round(mw * sh / sw);
  }
  const SDL_FRect mon{std::round(x + bz), std::round(y + bz), mw, mh};
  const SDL_FRect bezel{mon.x - bz, mon.y - bz, mw + 2 * bz, mh + 2 * bz};
  fill_rect(r_, {bezel.x + 8 * u, bezel.y + 18 * u, bezel.w, bezel.h}, rgb(0x000000, 0.35f * e));
  fill_rect(r_, bezel, rgb(kPlate, 0.97f * e));
  stroke_rect(r_, bezel, std::max(1.0f, std::round(1.5f * u)), rgb(kCream, 0.22f * e));
  if (st.screen_preview) {
    SDL_SetTextureAlphaModFloat(st.screen_preview, e);
    SDL_RenderTexture(r_, st.screen_preview, nullptr, &mon);
    SDL_SetTextureAlphaModFloat(st.screen_preview, 1);
  }
  const float tx = bezel.x + bezel.w + 44 * u, tw = x + w - tx;
  const float box = std::round(std::min(236 * u, tw)), crop = std::round(box / 2);
  const SDL_FRect &fp = st.footprint;
  const float fcx = std::clamp(fp.x + fp.w * 0.5f, crop / 2, sw - crop / 2);
  const float fcy = std::clamp(fp.y + fp.h * 0.42f, crop / 2, sh - crop / 2);
  const SDL_FRect src{std::round(fcx - crop / 2), std::round(fcy - crop / 2), crop, crop};
  const SDL_FRect loupe{std::round(tx), std::round(y), box, box};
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
    fill_rect(r_, {loupe.x, loupe.y, std::round(cw + 28 * u), std::round(34 * u)}, rgb(kPlate, 0.9f * e));
    type_mid(cap_text, loupe.x + 14 * u, loupe.y + 17 * u, Face::kSmall, 2, Weight::kBold, 18 * u, rgb(kGold, e));
  }
  const std::vector<Item> list = items(Page::kSettings);
  const int sel = selection(Page::kSettings);
  if (sel < 0 || sel >= static_cast<int>(list.size())) return;
  const Item &it = list[static_cast<size_t>(sel)];
  float ty = loupe.y + box + 56 * u;
  const int k = fit_scale({tr(it.label)}, Face::kLarge, 2, tw);
  type_mid(tr(it.label), tx, ty, Face::kLarge, k, Weight::kBold, 30 * u, rgb(kCream, e));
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
  // The bindings as they are now: player 1's, the menu and the screenshot; player 2's in a note below.
  const Controls &c = set_.controls;
  auto keys_of = [&](int i) {  // the first key: a summary (the Controls page has them all)
    std::vector<std::string> v;
    for (const std::string &k : c.bind[static_cast<size_t>(i)].keys) v.push_back(key_label(k));
    if (v.size() > 1) v.resize(1);
    return v;
  };
  auto pad_of = [&](int i) {
    std::vector<std::string> v;
    for (const std::string &k : c.bind[static_cast<size_t>(i)].pad) v.push_back(pad_label(k));
    return v;
  };
  std::vector<std::string> move_keys, move_pad;
  {
    // The arrow keys drawn, the d-pad and the left stick named, as they come; else each direction's first input.
    const Act dirs[4] = {Act::kUp, Act::kDown, Act::kLeft, Act::kRight};
    const char *arrows[4] = {"Up", "Down", "Left", "Right"};
    const char *dpad[4] = {"dpup", "dpdown", "dpleft", "dpright"};
    const char *stick[4] = {"lefty-", "lefty+", "leftx-", "leftx+"};
    bool are_arrows = true, has_dpad = true, has_stick = true;
    for (int d = 0; d < 4; ++d) {
      const Binding &b = c.bind[static_cast<size_t>(bind_index(0, dirs[d]))];
      are_arrows = are_arrows && !b.keys.empty() && b.keys[0] == arrows[d];
      has_dpad = has_dpad && std::find(b.pad.begin(), b.pad.end(), dpad[d]) != b.pad.end();
      has_stick = has_stick && std::find(b.pad.begin(), b.pad.end(), stick[d]) != b.pad.end();
    }
    for (int d = 0; d < 4 && !are_arrows; ++d) {
      const auto k = keys_of(bind_index(0, dirs[d]));
      if (!k.empty()) move_keys.push_back(k[0]);
    }
    if (are_arrows) move_keys = {"↑↓←→"};
    if (has_dpad) move_pad.push_back(tr(S::kPadDpad));
    if (has_stick) move_pad.push_back(tr(S::kPadLStick));
    for (int d = 0; d < 4 && !has_dpad && !has_stick; ++d) {
      const auto k = pad_of(bind_index(0, dirs[d]));
      if (!k.empty()) move_pad.push_back(k[0]);
    }
  }
  const Row rows[] = {
      {S::kActMove, move_keys, move_pad},
      {S::kActShot, keys_of(bind_index(0, Act::kA)), pad_of(bind_index(0, Act::kA))},
      {S::kActBomb, keys_of(bind_index(0, Act::kB)), pad_of(bind_index(0, Act::kB))},
      {S::kActC, keys_of(bind_index(0, Act::kC)), pad_of(bind_index(0, Act::kC))},
      {S::kActD, keys_of(bind_index(0, Act::kD)), pad_of(bind_index(0, Act::kD))},
      {S::kActStart, keys_of(bind_index(0, Act::kStart)), pad_of(bind_index(0, Act::kStart))},
      {S::kActCoin, keys_of(bind_index(0, Act::kCoin)), pad_of(bind_index(0, Act::kCoin))},
      {S::kActRapidShot, keys_of(bind_index(0, Act::kRapidA)), pad_of(bind_index(0, Act::kRapidA))},
      {S::kActMenu, keys_of(bind_index(Sys::kPause)), pad_of(bind_index(Sys::kPause))},
      {S::kActScreenshot, keys_of(bind_index(Sys::kScreenshot)), pad_of(bind_index(Sys::kScreenshot))},
  };
  // The columns: the actions' names, then the keys from where the longest name ends, then the pad's buttons, each
  // column as wide as what it holds. At three times the letters' size where the panel holds it all, else at two
  // (the shipped face, where the game's letters cannot set a word, smaller with them).
  const float row_h = 50 * u, c1 = x + 30 * u, right = x + w - 20 * u;
  const float arrows_w = 72 * u;  // the arrow keys drawn: up and down, a gap, left and right (draw_arrows)
  int ks = 3;
  auto key_px = [&](int k) { return (k >= 3 ? 20.0f : 17.0f) * u; };
  auto name_px = [&](int k) { return (k >= 3 ? 25.0f : 21.0f) * u; };
  auto cell_w = [&](const std::vector<std::string> &list, int k) {
    float need = 0;
    for (const std::string &s : list)
      need += (s == "↑↓←→" ? arrows_w : type_width(s, Face::kSmall, k, Weight::kBold, key_px(k))) + 26 * u;
    return list.empty() ? 0.0f : need - 26 * u;
  };
  float c2 = 0, c3 = 0;
  for (ks = 3; ks >= 2; --ks) {
    float longest = 0, keys_w = 0, pad_w = 0;
    for (const Row &row : rows) {
      longest = std::max(longest, type_width(tr(row.action), Face::kSmall, ks, Weight::kRegular, name_px(ks)));
      keys_w = std::max(keys_w, cell_w(row.keys, ks));
      pad_w = std::max(pad_w, cell_w(row.pad, ks));
    }
    c2 = std::round(std::max(x + w * 0.38f, c1 + 10 * u + longest + 34 * u));
    const float after_keys = c2 + std::max(keys_w, type_width(tr(S::kKeyboard), Face::kSmall, 2, Weight::kBold, 20 * u)) + 30 * u;
    c3 = std::max(x + w * 0.60f, after_keys);
    if (c3 + pad_w > right) c3 = std::max(after_keys, right - pad_w);
    c3 = std::round(c3);
    if (c3 + pad_w <= right) break;
  }
  ks = std::max(ks, 2);
  // Player 2's keys as a note at the foot of the same panel, so it reads over the art behind.
  auto first_keys = [&](std::initializer_list<Act> acts) {
    std::string out;
    for (const Act a : acts) {
      const auto k = keys_of(bind_index(1, a));
      out += (out.empty() ? "" : " ") + (k.empty() ? std::string("-") : k[0]);
    }
    return out;
  };
  const std::string p2 = format(tr(S::kPlayer2Line), {first_keys({Act::kUp, Act::kDown, Act::kLeft, Act::kRight}),
                                                       first_keys({Act::kA, Act::kB, Act::kC, Act::kD}),
                                                       first_keys({Act::kStart}), first_keys({Act::kCoin})});
  const std::vector<std::string> note = text_.wrap(p2, Weight::kRegular, 21 * u, w - 60 * u);
  const float note_h = 20 * u + 32 * u * static_cast<float>(note.size());
  const SDL_FRect panel{x, yy, w, row_h * (std::size(rows) + 1) + 30 * u + note_h};
  fill_rect(r_, panel, rgb(kDeepNavy, 0.84f * e));
  const InkLog::Region in_panel(ink_log(), "the bindings panel", panel);  // the self-test's measure
  type_mid(tr(S::kKeyboard), c2, yy + 38 * u, Face::kSmall, 2, Weight::kBold, 20 * u, rgb(kCream, 0.7f * e));
  type_mid(tr(S::kGamepad), c3, yy + 38 * u, Face::kSmall, 2, Weight::kBold, 20 * u, rgb(kCream, 0.7f * e));
  yy += row_h + 14 * u;
  // The keys by name in gold, in the play screen's letters; the arrow keys drawn.
  auto keys = [&](const std::vector<std::string> &list, float cx, float cy, float room) {
    // The table's size, or two times the letters' where the cell's keys would not fit it.
    const int kk = cell_w(list, ks) <= room ? ks : 2;
    for (const std::string &s : list) {
      if (s == "↑↓←→") {
        cx = draw_arrows(cx, cy, true, rgb(kGold, e));
        cx = draw_arrows(cx + 18 * u, cy, false, rgb(kGold, e)) + 26 * u;
        continue;
      }
      cx = type_mid(s, cx, cy, Face::kSmall, kk, Weight::kBold, key_px(kk), rgb(kGold, e)) + 26 * u;
    }
  };
  for (const Row &row : rows) {
    const float cy = std::round(yy + row_h / 2);
    // The action's name at three times the letters' size, or two where it would run into the keys.
    const std::string action = tr(row.action);
    const int ka = type_width(action, Face::kSmall, ks, Weight::kRegular, name_px(ks)) <= c2 - c1 - 30 * u ? ks : 2;
    type_mid(action, c1 + 10 * u, cy, Face::kSmall, ka, Weight::kRegular, name_px(ka), rgb(kCream, 0.92f * e));
    keys(row.keys, c2, cy, c3 - c2 - 20 * u);
    keys(row.pad, c3, cy, right - c3);
    yy += row_h;
  }
  fill_rect(r_, {c1, yy + 14 * u, w - 60 * u, 1}, rgb(kCream, 0.12f * e));
  float ny = yy + 50 * u;
  for (const std::string &l : note) {
    text_.draw(l, c1, ny, Weight::kRegular, 21 * u, rgb(kCream, 0.74f * e));
    ny += 32 * u;
  }
}

void Ui::draw_tabs(const std::vector<std::string> &names, int current, float ty, int kind) {
  // The tabs, on a rule; the current one on the grey-teal band with a crimson foot.
  const float u = s_, left = std::round(140 * u);
  float tx = left;
  const std::string lb = cap(Nav::kPrevTab), rb = cap(Nav::kNextTab);
  tabs_bottom_ = ty + 30 * u;
  if (tall_) {
    // Upright: the key before the tabs inside the margin, and the tabs in as many rows as they need, each on its rule.
    const float m = edge(), pitch = std::round(70 * u), px = 30 * u;
    const float lw = type_width(lb, Face::kSmall, 3, Weight::kBold, 20 * u), rw = type_width(rb, Face::kSmall, 3, Weight::kBold, 20 * u);
    const float x0 = m + lw + 36 * u, room = static_cast<float>(W_) - m - rw - 26 * u - x0;
    std::vector<int> row_of(names.size(), 0);
    std::vector<float> at(names.size(), 0);
    {
      float x = x0;
      int row = 0;
      for (size_t i = 0; i < names.size(); ++i) {
        const float tw = type_width(names[i], Face::kLarge, 2, static_cast<int>(i) == current ? Weight::kBold : Weight::kRegular, px);
        if (x > x0 && x + tw > x0 + room) {
          ++row;
          x = x0;
        }
        row_of[i] = row;
        at[i] = x;
        x += tw + 62 * u;
      }
    }
    const int rows = row_of.empty() ? 1 : row_of.back() + 1;
    for (int r = 0; r < rows; ++r)
      fill_rect(r_, {m, ty + 30 * u + pitch * static_cast<float>(r), static_cast<float>(W_) - 2 * m, 1}, rgb(kCream, 0.18f));
    type_mid(lb, m, ty, Face::kSmall, 3, Weight::kBold, 20 * u, rgb(kGold, 0.9f));
    hits_.push_back({{m - 8 * u, ty - 20 * u, lw + 16 * u, 40 * u}, 4, static_cast<int>(Nav::kPrevTab)});
    float end = x0;
    for (size_t i = 0; i < names.size(); ++i) {
      const bool on = static_cast<int>(i) == current;
      const float y = ty + pitch * static_cast<float>(row_of[i]);
      const float tw = type_width(names[i], Face::kLarge, 2, on ? Weight::kBold : Weight::kRegular, px);
      if (on) {
        const float half = std::max(28 * u, std::ceil(type_depth(Face::kLarge, 2) / 2 + 3 * u));
        fill_gradient_v(r_, {at[i] - 18 * u, y - half, tw + 36 * u, 2 * half + 2 * u}, rgb(kTealLight, 0.95f),
                        rgb(kTealDark, 0.95f));
        fill_rect(r_, {at[i] - 18 * u, y + half + 2 * u - 3 * u, tw + 36 * u, 3 * u}, rgb(kCrimson));
      }
      type_mid(names[i], at[i], y, Face::kLarge, 2, on ? Weight::kBold : Weight::kRegular, px,
               on ? SDL_FColor{1, 1, 1, 1} : rgb(kCream, 0.62f));
      hits_.push_back({{at[i] - 18 * u, y - 28 * u, tw + 36 * u, 58 * u}, kind, static_cast<int>(i)});
      if (row_of[i] == rows - 1) end = at[i] + tw + 62 * u;
    }
    const float ry = ty + pitch * static_cast<float>(rows - 1);
    type_mid(rb, end - 26 * u, ry, Face::kSmall, 3, Weight::kBold, 20 * u, rgb(kGold, 0.9f));
    hits_.push_back({{end - 34 * u, ry - 20 * u, rw + 16 * u, 40 * u}, 4, static_cast<int>(Nav::kNextTab)});
    tabs_bottom_ = ry + 30 * u;
    return;
  }
  fill_rect(r_, {left - 18 * u, ty + 30 * u, static_cast<float>(W_) - 2 * left + 18 * u, 1}, rgb(kCream, 0.18f));
  // Which keys change the page: one before the tabs, one after, in gold.
  {
    const float kw = type_width(lb, Face::kSmall, 3, Weight::kBold, 20 * u);
    type_mid(lb, tx - 36 * u - kw, ty, Face::kSmall, 3, Weight::kBold, 20 * u, rgb(kGold, 0.9f));
    hits_.push_back({{tx - 44 * u - kw, ty - 20 * u, kw + 16 * u, 40 * u}, 4, static_cast<int>(Nav::kPrevTab)});
  }
  for (int i = 0; i < static_cast<int>(names.size()); ++i) {
    const std::string &name = names[static_cast<size_t>(i)];
    const bool on = i == current;
    const float px = 30 * u, tw = type_width(name, Face::kLarge, 2, on ? Weight::kBold : Weight::kRegular, px);
    if (on) {
      // The band about the line's middle, deep enough for its tails (p, y, g) at any size.
      const float half = std::max(28 * u, std::ceil(type_depth(Face::kLarge, 2) / 2 + 3 * u));
      fill_gradient_v(r_, {tx - 18 * u, ty - half, tw + 36 * u, 2 * half + 2 * u}, rgb(kTealLight, 0.95f),
                      rgb(kTealDark, 0.95f));
      fill_rect(r_, {tx - 18 * u, ty + half + 2 * u - 3 * u, tw + 36 * u, 3 * u}, rgb(kCrimson));
    }
    type_mid(name, tx, ty, Face::kLarge, 2, on ? Weight::kBold : Weight::kRegular, px,
             on ? SDL_FColor{1, 1, 1, 1} : rgb(kCream, 0.62f));
    hits_.push_back({{tx - 18 * u, ty - 28 * u, tw + 36 * u, 58 * u}, kind, i});
    tx += tw + 62 * u;
  }
  const float kw = type_width(rb, Face::kSmall, 3, Weight::kBold, 20 * u);
  type_mid(rb, tx - 26 * u, ty, Face::kSmall, 3, Weight::kBold, 20 * u, rgb(kGold, 0.9f));
  hits_.push_back({{tx - 34 * u, ty - 20 * u, kw + 16 * u, 40 * u}, 4, static_cast<int>(Nav::kNextTab)});
}

void Ui::draw_settings(const UiState &st) {
  const float u = s_, W = static_cast<float>(W_), H = static_cast<float>(H_);
  if (covers_game())
    draw_frozen_game(st, 1.0f), fill_rect(r_, {0, 0, W, H}, rgb(kDeepNavy, 0.35f));
  else
    draw_backdrop(0.18f);
  const float left = std::round(140 * u);
  draw_header(tr(S::kSettings), 170 * u);
  {
    std::vector<std::string> names;
    for (const S tab : kTabs) names.push_back(tr(tab));
    draw_tabs(names, tab_, std::round(250 * u), 1);
  }
  const std::vector<Item> list = items(Page::kSettings);
  // The Display page has ten rows (eleven with its Screen row) and the Gadgets page eleven: set closer, so they stand
  // clear of the keys at the foot.
  const float pw = std::min(940 * u, W * 0.52f), py = 330 * u,
              row_h = row_for(Face::kLarge, 2,
                              (tab_ == 5 || (tab_ == 0 && list.size() > 10) ? 54 : tab_ == 0 ? 60 : 70) * u);
  if (tall_) {
    // Upright: the rows across the page under the tabs, and under them the tab's picture, the controls or the screen
    // as it will look.
    const float m = edge(), tw = W - 2 * m, ty = std::round(tabs_bottom_ + 46 * u);
    draw_rows(list, m, ty, tw, row_h);
    float below = ty + row_h * static_cast<float>(list.size()) + 40 * u + 50 * u;
    if (tab_ == 1 || tab_ == 3) below = draw_row_note(m + 40 * u, below, tw - 80 * u) + 40 * u;
    const float rh = H - below - 190 * u;
    const float e = ease((t() - 0.1f) / 0.6f);
    const float art_a = art_.ok() ? ease((now_ - art_.appeared_at) / 0.9f) : 0.0f;
    if (tab_ == 0) {
      draw_display_preview(st, m + 12 * u, below + 12 * u, tw - 24 * u, rh - 24 * u);
    } else if (tab_ == 5) {
      draw_gadgets_preview(st, m + 12 * u, below + 12 * u, tw - 24 * u, rh - 24 * u);
    } else if (tab_ == 2) {
      draw_controls_table(m, below - 20 * u, tw, false);
    } else {
      const char *piece = tab_ == 1 ? "metal_rose" : tab_ == 3 ? "card" : art_.get("silhouettes") ? "silhouettes" : "emblem";
      int w = 0, h = 0;
      float k = piece_scale(piece, tw, rh);
      if (k > 0 && art_.get(piece, &w, &h))
        k = std::min(k, std::max(1.0f, std::floor(480 * u / std::max(120.0f, static_cast<float>(std::max(w, h))))));
      if (k > 0 && art_.get(piece, &w, &h) && static_cast<float>(h) * k <= rh) {
        const float dh = static_cast<float>(h) * k;
        const float top = below + (rh - dh) / 2;
        if (tab_ == 4) fill_glow(r_, W / 2, top + dh / 2, tw * 0.6f, rgb(kPaleRose, 0.18f * art_a));
        draw_piece(piece, W / 2 + (1 - e) * 40 * u, top, static_cast<int>(k), art_a * e, true, tab_ != 4);
      }
    }
    draw_keys({{cap(Nav::kConfirm), tr(S::kSelect)}, {cap(Nav::kLeft), tr(S::kChange)}, {cap(Nav::kBack), tr(S::kBack)}});
    return;
  }
  draw_rows(list, left, py, pw, row_h);
  // The Sound and Game pages' rows say what they do under them (their pictures stand where the other pages' notes are).
  if (tab_ == 1 || tab_ == 3)
    draw_row_note(left + 40 * u, py + row_h * static_cast<float>(list.size()) + 40 * u + 46 * u, pw - 80 * u);
  // Right of the rows: the tab's picture, or the controls, or the screen as it will look.
  const float rx = left + pw + 80 * u, rw = W - rx - 120 * u, ry = 330 * u, rh = H - ry - 130 * u;
  const float e = ease((t() - 0.1f) / 0.6f);
  const float art_a = art_.ok() ? ease((now_ - art_.appeared_at) / 0.9f) : 0.0f;
  if (tab_ == 0) {
    draw_display_preview(st, rx, ry, rw);
  } else if (tab_ == 5) {
    draw_gadgets_preview(st, rx, ry, rw);
  } else if (tab_ == 2) {
    draw_controls_table(rx, ry - 20 * u, std::min(rw, 640 * u), false);
  } else {
    // A game without the sisters' silhouettes (Pink Sweets) shows its emblem there.
    const char *piece = tab_ == 1 ? "metal_rose" : tab_ == 3 ? "card" : art_.get("silhouettes") ? "silhouettes" : "emblem";
    int w = 0, h = 0;
    float k = piece_scale(piece, rw, rh);
    // A small picture (Pink Sweets' 60 x 80 banner and emblem) is not blown up to fill the room: its longer side
    // reaches at most 480 px at 1080 rows, and one shorter than 120 px is scaled as if it were that long (4x). Ibara's
    // pictures (220-240 px) stand at 2x as before.
    if (k > 0 && art_.get(piece, &w, &h))
      k = std::min(k, std::max(1.0f, std::floor(480 * u / std::max(120.0f, static_cast<float>(std::max(w, h))))));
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
  const float left = edge();
  draw_header(tr(S::kAboutTitle), 170 * u);
  const float e = ease((t() - 0.05f) / 0.5f);
  // Left: what the program is. Upright, across the page above the licences.
  const float lw = tall_ ? W - 2 * left : std::min(640 * u, W * 0.34f);
  float y = 270 * u;
  // The version, which the update check compares with the newest release's.
  text_.draw(format(tr(S::kAboutVersion), {program_version()}), left, y - 4 * u, Weight::kBold, 22 * u,
             rgb(kGold, 0.9f * e));
  y += 50 * u;
  // What runs the board's CPU, under the version (no menu entry: settings.toml's cpu_engine chooses).
  if (st.cpu_engine != CpuEngineUse::kNone) {
    const S line = st.cpu_engine == CpuEngineUse::kRecompiler          ? S::kAboutCpuRecompiler
                   : st.cpu_engine == CpuEngineUse::kInterpreterChosen ? S::kAboutCpuInterpreter
                                                                       : S::kAboutCpuNoMemory;
    for (const std::string &l : text_.wrap(tr(line), Weight::kBold, 22 * u, lw)) {
      text_.draw(l, left, y - 18 * u, Weight::kBold, 22 * u, rgb(kGold, 0.7f * e));
      y += 32 * u;
    }
    y += 24 * u;
  }
  for (const S para : {S::kAboutLead, S::kAboutBuild, S::kAboutNoData}) {
    for (const std::string &l : text_.wrap(tr(para), Weight::kRegular, 26 * u, lw)) {
      text_.draw(l, left, y, Weight::kRegular, 26 * u, rgb(kCream, (para == S::kAboutLead ? 0.95f : 0.74f) * e));
      y += 40 * u;
    }
    y += 22 * u;
  }
  {
    // The sisters' silhouettes, or the game's emblem where it has none (Pink Sweets).
    const char *piece = art_.get("silhouettes") ? "silhouettes" : "emblem";
    const float k = piece_scale(piece, lw, H - y - 140 * u);
    int w = 0, h = 0;
    const float art_a = art_.ok() ? ease((now_ - art_.appeared_at) / 0.9f) : 0.0f;
    if (tall_) {
      // Upright: at the right of the keys' row under the licences, as large as that row lets them be.
      const float kt = piece_scale(piece, W * 0.4f, 84 * u);
      if (kt > 0 && art_.get(piece, &w, &h))
        draw_piece(piece, W - left - static_cast<float>(w) * std::min(kt, 2.0f) / 2,
                   H - 30 * u - static_cast<float>(h) * std::min(kt, 2.0f), static_cast<int>(std::min(kt, 2.0f)),
                   art_a * e, true);
    } else if (k > 0 && art_.get(piece, &w, &h) && y + static_cast<float>(h) * std::min(k, 2.0f) < H - 110 * u)
      draw_piece(piece, left + static_cast<float>(w) * std::min(k, 2.0f) / 2, H - 110 * u - static_cast<float>(h) * std::min(k, 2.0f),
                 static_cast<int>(std::min(k, 2.0f)), art_a * e, true);
  }
  // Right: the licences, scrolled. Upright: under the words, across the page.
  const float px = tall_ ? left : std::round(left + lw + 90 * u),
              pw = tall_ ? W - 2 * left : std::round(W - px - 120 * u),
              py = tall_ ? std::round(y + 10 * u) : std::round(230 * u),
              ph = std::round(H - py - (tall_ ? 130 : 120) * u);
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

bool Ui::guide_shows_set() const {
  // Its ROM set page is for a set chosen in the program: one that came on the command line was chosen, and checked,
  // before the program opened.
  return st_ && st_->game && !st_->set_given;
}

void Ui::draw_first_run(const UiState &st) {
  const float u = s_, W = static_cast<float>(W_), H = static_cast<float>(H_);
  const Page p = page();
  draw_backdrop(p == Page::kWelcome ? 0.12f : 0.22f);
  const float left = edge(), e = ease(t() / 0.5f);
  const float art_a = art_.ok() ? ease((now_ - art_.appeared_at) / 0.9f) : 0.0f;
  // The steps, along the top: a gold numeral and the step's name, the one now bright; night across the top of the
  // sky behind them so the dim ones read over the rose.
  fill_gradient_v(r_, {0, 0, W, std::round(124 * u)}, rgb(kStepsNight, 0.90f), rgb(kStepsNight, 0.80f));
  fill_gradient_v(r_, {0, std::round(124 * u), W, std::round(96 * u)}, rgb(kStepsNight, 0.80f), rgb(kStepsNight, 0));
  {
    const S names[4] = {S::kStepWelcome, S::kStepRomSet, S::kStepScreen, S::kStepControls};
    const int at = p == Page::kWelcome ? 0 : p == Page::kRomCheck ? 1 : p == Page::kOrientation ? 2 : 3;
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
  const float cw = tall_ ? W - 2 * left : std::min(820 * u, W * 0.46f);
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
  } else if (p == Page::kOrientation) {
    float y = title_block(tr(S::kScreenTitle), format(tr(S::kScreenLead), {game_title}), 260 * u);
    y += 30 * u;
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

void Ui::draw(const UiState &st, int width, int height, float now) {
  last_state_ = st;
  st_ = &last_state_;
  W_ = width;
  H_ = height;
  // A screen taller than wide: the pages laid out for the upright shape, in 1080p pixels on a 1080 x 1920 page (the
  // room beyond it, across or down, shared out), so words are as large as on a wide screen as high as this is wide.
  tall_ = height > width;
  s_ = tall_ ? std::min(static_cast<float>(width) / 1080.0f, static_cast<float>(height) / 1920.0f)
             : std::min(static_cast<float>(width) / 1920.0f, static_cast<float>(height) / 1080.0f);
  now_ = now;
  hits_.clear();
  SDL_SetRenderDrawBlendMode(r_, SDL_BLENDMODE_BLEND);
  if (text_.ok() && screen_ask_) {
    {
      const InkLog::Mute under(ink_log());  // under the question: its words are not the page's to measure
      draw_page(st);
    }
    hits_.clear();  // the page under the question takes no clicks
    draw_screen_ask(st);
  } else if (text_.ok()) {
    draw_page(st);
  }
  last_now_ = now;
}

void Ui::draw_page(const UiState &st) {
  switch (page()) {
    case Page::kTitle: draw_title(st); break;
    case Page::kPause: draw_pause(st); break;
    case Page::kSettings: draw_settings(st); break;
    case Page::kAbout: draw_about(st); break;
    case Page::kGameSelect: draw_game_select(st); break;
    case Page::kRestarting: draw_restarting(st); break;
    case Page::kControls: draw_controls(st); break;
    case Page::kStates: draw_states(st); break;
    case Page::kReplays: draw_replays(st); break;
    case Page::kReplayEnd: draw_replay_end(st); break;
    case Page::kGameData: draw_game_data(st); break;
    case Page::kUpdate: draw_update(st); break;
    case Page::kRecords: draw_records(st); break;
    default: draw_first_run(st); break;
  }
}

void Ui::draw_under(const UiState &st, float dim) {
  if (stack_.size() < 2) {
    draw_backdrop(dim);
    return;
  }
  // The page below as it stands (its entrance long over), then the dim; what it would answer to is not kept.
  const Page top = stack_.back();
  const float t0 = page_t0_;
  stack_.pop_back();
  page_t0_ = now_ - kSettled;
  under_ = true;
  {
    const InkLog::Mute dimmed(ink_log());  // under the dialog: its words are not the page's to measure
    draw_page(st);
  }
  under_ = false;
  stack_.push_back(top);
  page_t0_ = t0;
  hits_.clear();
  fill_rect(r_, {0, 0, static_cast<float>(W_), static_cast<float>(H_)}, rgb(kShade, dim));
}

// ---------------------------------------------------------------------------------------------------------------
// The Controls page: every binding of player 1, player 2 and the system, a key column and a pad column, the
// rapid-fire buttons' rates; the pads connected and what the selected binding does beside it.

namespace {

constexpr float kCaptureSeconds = 5.0f;  // a wait for a key with nothing pressed ends by itself

const S kActLabels[kActs] = {S::kActUp,    S::kActDown,  S::kActLeft,      S::kActRight,      S::kActShot,
                             S::kActBomb,  S::kActC,     S::kActD,         S::kActStart,      S::kActCoin,
                             S::kActRapidShot, S::kActRapidBomb, S::kActRapidC, S::kActRapidD};
const S kActNotes[kActs] = {S::kNoteMove, S::kNoteMove, S::kNoteMove,  S::kNoteMove,     S::kNoteShot,
                            S::kNoteBomb, S::kNoteC,    S::kNoteD,     S::kNoteStart,    S::kNoteCoin,
                            S::kRapidFireNote, S::kRapidFireNote, S::kRapidFireNote, S::kRapidFireNote};
const S kSysLabels[kSystems] = {S::kActService,    S::kActTest,         S::kActPause,     S::kActFastForward,
                                S::kActSlowMotion, S::kActFrameAdvance, S::kActScreenshot};
const S kSysNotes[kSystems] = {S::kNoteService,    S::kNoteTest,         S::kNotePause,        S::kNoteFastForward,
                               S::kNoteSlowMotion, S::kNoteFrameAdvance, S::kScreenshotKeyNote};

S bind_label(int i) { return is_system(i) ? kSysLabels[i - 2 * kActs] : kActLabels[i % kActs]; }

// Who a binding belongs to and what it is, as a line: "Player 2 · Shot".
std::string bind_title(int i) {
  const std::string who = is_system(i) ? tr(S::kCtlSystem) : fmt(tr(S::kPlayerN), std::to_string(player_of(i) + 1));
  return who + " · " + tr(bind_label(i));
}

// A warm red for what clashes, light enough to read on navy.
constexpr uint32_t kClash = 0xe0566e;

}  // namespace

std::vector<Ui::CtlRow> Ui::ctl_rows() const {
  std::vector<CtlRow> rows;
  if (ctl_tab_ < 2) {
    for (int a = 0; a < kActs; ++a)
      rows.push_back({bind_index(ctl_tab_, static_cast<Act>(a)), -1, kActLabels[a], kActNotes[a], K::kKey});
  } else {
    for (int s = 0; s < kSystems; ++s) {
      rows.push_back({bind_index(static_cast<Sys>(s)), -1, kSysLabels[s], kSysNotes[s], K::kKey});
      // With the pause menu's keys and buttons, the other way a pad opens it.
      if (static_cast<Sys>(s) == Sys::kPause)
        rows.push_back({-1, kIdHoldStart, S::kHoldStart, S::kHoldStartNote, K::kToggle});
    }
    rows.push_back({-1, kIdFreePlay, S::kFreePlay, S::kFreePlayNote, K::kToggle});
    rows.push_back({-1, kIdSwapPads, S::kSwapPads, S::kSwapPadsNote, K::kAction});
  }
  rows.push_back({-1, kIdResetPage, S::kResetPage, S::kResetPageNote, K::kAction});
  return rows;
}

void Ui::set_controls_tab(int t) {
  t = ((t % 3) + 3) % 3;
  if (t == ctl_tab_) return;
  ctl_tab_ = t;
  sel_[Page::kControls] = 0;
  sel_anim_.erase(Page::kControls);
  ctl_col_ = 1;
}

int Ui::controls_binding() const {
  const auto rows = ctl_rows();
  const int sel = selection(Page::kControls);
  return sel >= 0 && sel < static_cast<int>(rows.size()) ? rows[static_cast<size_t>(sel)].bind : -1;
}

int Ui::controls_column() const {
  const int b = controls_binding();
  return b < 0 ? 1 : ctl_col_ == 0 && !is_rapid(b) ? 1 : ctl_col_;
}

void Ui::ctl_rate(int bind, int dir) {
  int &rate = set_.controls.bind[static_cast<size_t>(bind)].rate;
  int at = 0;
  for (int k = 0; k < static_cast<int>(std::size(kRates)); ++k)
    if (std::abs(kRates[k] - rate) < std::abs(kRates[at] - rate)) at = k;
  const int next = std::clamp(at + dir, 0, static_cast<int>(std::size(kRates)) - 1);
  if (kRates[next] == rate) {
    play(UiSound::kLocked);
    shake_t0_ = now_;
    return;
  }
  rate = kRates[next];
  play(UiSound::kAdjust, 0.8f + 0.07f * static_cast<float>(next));
  settings_changed = true;
}

void Ui::ctl_activate(const CtlRow &row, int col, bool alt) {
  if (row.bind >= 0) {
    if (col == 0 && is_rapid(row.bind)) return ctl_rate(row.bind, alt ? -1 : +1);
    std::vector<std::string> &inputs =
        col == 2 ? set_.controls.bind[static_cast<size_t>(row.bind)].pad : set_.controls.bind[static_cast<size_t>(row.bind)].keys;
    if (alt) {  // clear the cell
      if (inputs.empty()) {
        play(UiSound::kLocked);
        shake_t0_ = now_;
        return;
      }
      inputs.clear();
      play(UiSound::kBack);
      settings_changed = true;
      return;
    }
    play(UiSound::kConfirm);
    capture_ = true;
    capture_strict_ = false;
    capture_add_ = false;
    capture_bind_ = row.bind;
    capture_col_ = col == 2 ? 1 : 0;
    capture_t0_ = now_;
    return;
  }
  switch (row.id) {
    case kIdFreePlay:
    case kIdHoldStart: {
      bool &on = row.id == kIdFreePlay ? set_.controls.free_play : set_.controls.hold_start_pause;
      on = !on;
      play(UiSound::kAdjust);
      settings_changed = true;
      return;
    }
    case kIdResetPage:
      for (int i = 0; i < kBinds; ++i)
        if (ctl_tab_ == 2 ? is_system(i) : player_of(i) == ctl_tab_)
          set_.controls.bind[static_cast<size_t>(i)] = default_binding(i);
      if (ctl_tab_ == 2) set_.controls.hold_start_pause = Controls{}.hold_start_pause;  // a way to the pause menu, as its buttons
      play(UiSound::kConfirm);
      toast(tr(S::kControlsReset));
      settings_changed = true;
      return;
    default: activate({row.id, row.label, row.note, row.kind}); return;
  }
}

void Ui::ctl_nav(Nav n) {
  const auto rows = ctl_rows();
  const int sel = std::clamp(selection(Page::kControls), 0, static_cast<int>(rows.size()) - 1);
  const CtlRow &row = rows[static_cast<size_t>(sel)];
  const int col = controls_column();
  switch (n) {
    case Nav::kUp: move(-1); return;
    case Nav::kDown: move(+1); return;
    case Nav::kPrevTab:
    case Nav::kNextTab:
      set_controls_tab(ctl_tab_ + (n == Nav::kPrevTab ? -1 : 1));
      play(UiSound::kPage);
      return;
    case Nav::kLeft:
    case Nav::kRight: {
      const int dir = n == Nav::kLeft ? -1 : 1;
      if (row.kind == K::kToggle) return ctl_activate(row, 0, false);
      if (row.bind < 0) return;
      const int c = std::clamp(col + dir, is_rapid(row.bind) ? 0 : 1, 2);
      if (c != col) {
        ctl_col_ = c;
        play(UiSound::kMove, c == 2 ? 1.06f : 1.0f);
      }
      return;
    }
    case Nav::kConfirm: return ctl_activate(row, col, false);
    case Nav::kAlt: return ctl_activate(row, col, true);
    case Nav::kAdd:
      // Binds a further input to the cell, keeping the one it has (a key cell, or a pad cell; not a rate).
      if (row.bind < 0 || col == 0) return;
      ctl_activate(row, col, false);
      capture_add_ = capture_;
      return;
    default: return;
  }
}

float Ui::input_cap(const std::string &name, bool pad, SDL_GamepadType type, float x, float cy, float a, bool lit,
                    bool clash, bool draw) {
  const float u = s_, h = std::round(40 * u), top = std::round(cy - h / 2);
  const float line = std::max(1.0f, std::round(1.5f * u)), lw = std::max(2.0f, 3 * u);
  const SDL_FColor gold = rgb(clash ? kCream : kGold, (lit ? 1.0f : 0.85f) * a);
  // A frame around a key's name (the keyboard's keys, the pad's named buttons): red ground where it clashes.
  auto framed = [&](float w, const std::function<void(float)> &inside) {
    if (!draw) return w;
    const SDL_FRect r{std::round(x), top, std::round(w), h};
    if (clash) fill_rect(r_, r, rgb(kCrimson, 0.92f * a));
    stroke_rect(r_, r, line, rgb(clash ? kClash : kCream, (clash ? 1.0f : lit ? 0.6f : 0.32f) * a));
    inside(std::round(x));
    return w;
  };
  auto text_cap = [&](const std::string &label) {
    const float tw = type_width(label, Face::kSmall, 2, Weight::kBold, 20 * u);
    return framed(tw + 24 * u, [&](float x0) { type_mid(label, x0 + 12 * u, cy, Face::kSmall, 2, Weight::kBold, 20 * u, gold); });
  };
  if (!pad) {
    // The arrow keys drawn as arrows.
    const char *arrows[4] = {"Up", "Down", "Left", "Right"};
    for (int d = 0; d < 4; ++d) {
      if (name != arrows[d]) continue;
      return framed(44 * u, [&](float x0) {
        const float mx = x0 + 22 * u, s = 8 * u;
        const float dx = d == 2 ? -1.0f : d == 3 ? 1.0f : 0.0f, dy = d == 0 ? -1.0f : d == 1 ? 1.0f : 0.0f;
        thick_line(r_, mx - dx * s, cy - dy * s, mx + dx * s, cy + dy * s, lw, gold);
        thick_line(r_, mx + dx * s, cy + dy * s, mx + dx * s * 0.1f - dy * s * 0.8f, cy + dy * s * 0.1f - dx * s * 0.8f, lw,
                   gold);
        thick_line(r_, mx + dx * s, cy + dy * s, mx + dx * s * 0.1f + dy * s * 0.8f, cy + dy * s * 0.1f + dx * s * 0.8f, lw,
                   gold);
      });
    }
    return text_cap(key_label(name));
  }
  // The face buttons as on the pad: a round button in the colour of its place (as the pad is drawn on the first-run
  // page), with its letter or its PlayStation shape.
  const SDL_GamepadButton b = SDL_GetGamepadButtonFromString(name.c_str());
  if (b == SDL_GAMEPAD_BUTTON_SOUTH || b == SDL_GAMEPAD_BUTTON_EAST || b == SDL_GAMEPAD_BUTTON_WEST ||
      b == SDL_GAMEPAD_BUTTON_NORTH) {
    const float w = 40 * u;
    if (!draw) return w;
    const uint32_t colour = b == SDL_GAMEPAD_BUTTON_SOUTH ? kCrimson : b == SDL_GAMEPAD_BUTTON_EAST ? 0xc08a2e
                            : b == SDL_GAMEPAD_BUTTON_WEST ? kTealDark : kViolet;
    const float mx = std::round(x + w / 2), rad = 17 * u;
    if (clash) fill_circle(r_, mx, cy, rad + 4 * u, rgb(kClash, a));
    fill_circle(r_, mx, cy, rad, rgb(colour, a));
    const SDL_FColor ink = rgb(kCream, a);
    switch (SDL_GetGamepadButtonLabelForType(type, b)) {
      case SDL_GAMEPAD_BUTTON_LABEL_CROSS:
        thick_line(r_, mx - 6 * u, cy - 6 * u, mx + 6 * u, cy + 6 * u, lw * 0.8f, ink);
        thick_line(r_, mx + 6 * u, cy - 6 * u, mx - 6 * u, cy + 6 * u, lw * 0.8f, ink);
        break;
      case SDL_GAMEPAD_BUTTON_LABEL_CIRCLE: stroke_arc(r_, mx, cy, 7 * u, lw * 0.75f, 0, 6.2832f, ink); break;
      case SDL_GAMEPAD_BUTTON_LABEL_SQUARE: stroke_rect(r_, {mx - 6 * u, cy - 6 * u, 12 * u, 12 * u}, lw * 0.7f, ink); break;
      case SDL_GAMEPAD_BUTTON_LABEL_TRIANGLE:
        thick_line(r_, mx, cy - 7 * u, mx + 7 * u, cy + 5 * u, lw * 0.7f, ink);
        thick_line(r_, mx + 7 * u, cy + 5 * u, mx - 7 * u, cy + 5 * u, lw * 0.7f, ink);
        thick_line(r_, mx - 7 * u, cy + 5 * u, mx, cy - 7 * u, lw * 0.7f, ink);
        break;
      default: {
        const SDL_GamepadButtonLabel l = SDL_GetGamepadButtonLabelForType(type, b);
        const std::string letter = l == SDL_GAMEPAD_BUTTON_LABEL_B   ? "B"
                                   : l == SDL_GAMEPAD_BUTTON_LABEL_X ? "X"
                                   : l == SDL_GAMEPAD_BUTTON_LABEL_Y ? "Y"
                                   : l == SDL_GAMEPAD_BUTTON_LABEL_A ? "A"
                                                                     : pad_label(name);
        type_mid(letter, mx - type_width(letter, Face::kSmall, 2, Weight::kBold, 18 * u) / 2, cy, Face::kSmall, 2,
                 Weight::kBold, 18 * u, ink);
      }
    }
    return w;
  }
  // The d-pad: a cross with the arm pressed lit.
  const char *dpad[4] = {"dpup", "dpdown", "dpleft", "dpright"};
  for (int d = 0; d < 4; ++d) {
    if (name != dpad[d]) continue;
    return framed(44 * u, [&](float x0) {
      const float mx = x0 + 22 * u, arm = 10 * u, t = 9 * u;
      const SDL_FColor dim = rgb(kCream, 0.30f * a);
      fill_rect(r_, {mx - t / 2, cy - arm - t / 2, t, 2 * arm + t}, dim);
      fill_rect(r_, {mx - arm - t / 2, cy - t / 2, 2 * arm + t, t}, dim);
      const float ox = d == 2 ? -arm : d == 3 ? arm : 0, oy = d == 0 ? -arm : d == 1 ? arm : 0;
      fill_rect(r_, {std::round(mx + ox - t / 2), std::round(cy + oy - t / 2), t, t}, gold);
    });
  }
  // A stick leaning: its ring, the way it leans as a dot, and L or R.
  for (const char *side : {"left", "right"})
    for (const char *ax : {"x-", "x+", "y-", "y+"}) {
      if (name != std::string(side) + ax) continue;
      const std::string letter = side[0] == 'l' ? "L" : "R";
      const float tw = type_width(letter, Face::kSmall, 2, Weight::kBold, 20 * u);
      return framed(46 * u + tw, [&](float x0) {
        const float mx = x0 + 24 * u, rad = 10 * u;
        stroke_arc(r_, mx, cy, rad, std::max(1.5f, 2 * u), 0, 6.2832f, rgb(kCream, 0.45f * a));
        const float dx = ax[0] == 'x' ? (ax[1] == '-' ? -1.0f : 1.0f) : 0.0f;
        const float dy = ax[0] == 'y' ? (ax[1] == '-' ? -1.0f : 1.0f) : 0.0f;
        fill_circle(r_, mx + dx * rad * 0.75f, cy + dy * rad * 0.75f, 4.5f * u, gold);
        type_mid(letter, x0 + 40 * u, cy, Face::kSmall, 2, Weight::kBold, 20 * u, gold);
      });
    }
  return text_cap(pad_label(name));
}

void Ui::draw_controls(const UiState &st) {
  const float u = s_, W = static_cast<float>(W_), H = static_cast<float>(H_);
  if (covers_game())
    draw_frozen_game(st, 1.0f), fill_rect(r_, {0, 0, W, H}, rgb(kDeepNavy, 0.35f));
  else
    draw_backdrop(0.18f);
  if (capture_ && !capture_strict_ && now_ - capture_t0_ > kCaptureSeconds) cancel_capture();
  const float left = edge();
  draw_header(tr(S::kControls), 170 * u);
  draw_tabs({tr(S::kCtlPlayer1), tr(S::kCtlPlayer2), tr(S::kCtlSystem)}, ctl_tab_, std::round(250 * u), 1);

  const std::vector<CtlRow> rows = ctl_rows();
  const int n = static_cast<int>(rows.size());
  const int sel = std::clamp(selection(Page::kControls), 0, n - 1);
  const int col = controls_column();
  const Controls &c = set_.controls;
  const SDL_GamepadType type = ctl_tab_ < 2 ? st.pad_types[static_cast<size_t>(ctl_tab_)]
                               : st.pads[0].empty() ? st.pad_types[1] : st.pad_types[0];
  const float dt = std::clamp(now_ - last_now_, 0.0f, 0.1f);

  // The table: the actions' names, then the keyboard's column, then the pad's.
  // Upright: the table across the page, the pads and the selected row's note side by side under it.
  const float x = left, y = std::round(tall_ ? std::max(320 * u, tabs_bottom_ + 40 * u) : 320 * u),
              w = std::round(tall_ ? W - 2 * left : std::min(1150 * u, W * 0.60f));
  const float below_h = tall_ ? std::round(380 * u) : 0, below_gap = tall_ ? std::round(36 * u) : 0;
  // Rows deep enough for the action's name in the chrome letters, tails below the line included, at any size.
  const float head_h = std::round(58 * u), row_h = row_for(Face::kLarge, 2, std::round(54 * u)), pad = 12 * u;
  const float list_top = y + head_h;
  const int shown = std::min(
      n, std::max(4, static_cast<int>((H - (tall_ ? 200 : 140) * u - below_h - below_gap - list_top - pad) / row_h)));
  const float c_key = std::round(x + w * (tall_ ? 0.47f : 0.41f)), c_pad = std::round(x + w * (tall_ ? 0.73f : 0.69f)),
              c_end = x + w - 24 * u;
  const float e = ease(t() / 0.45f);
  const SDL_FRect table{x, y, w, head_h + row_h * static_cast<float>(shown) + pad};
  fill_rect(r_, table, rgb(kDeepNavy, 0.82f));
  std::optional<InkLog::Region> in_table;
  in_table.emplace(ink_log(), "the controls table", table);
  {
    const float hy = y + head_h / 2 + 2 * u;
    type_mid(tr(S::kKeyboard), c_key, hy, Face::kSmall, 2, Weight::kBold, 20 * u, rgb(kCream, 0.7f));
    const float pe = type_mid(tr(S::kGamepad), c_pad, hy, Face::kSmall, 2, Weight::kBold, 20 * u, rgb(kCream, 0.7f));
    // Whose pad this column is: the player's pad by name, or every pad for the system's bindings.
    const std::string who = ctl_tab_ == 2 ? tr(S::kAnyPad)
                            : st.pads[static_cast<size_t>(ctl_tab_)].empty() ? tr(S::kPadNotConnected)
                                                                               : st.pads[static_cast<size_t>(ctl_tab_)];
    const bool none = ctl_tab_ < 2 && st.pads[static_cast<size_t>(ctl_tab_)].empty();
    text_mid(text_, elide_end(text_, who, Weight::kRegular, 19 * u, c_end - pe - 22 * u), pe + 16 * u, hy,
             Weight::kRegular, 19 * u, rgb(none ? kGold : kCream, none ? 0.8f : 0.55f));
    if (ctl_tab_ < 2) {
      const std::string rate = tr(S::kRate);
      type_mid(rate, c_key - 40 * u - type_width(rate, Face::kSmall, 2, Weight::kBold, 20 * u), hy, Face::kSmall, 2,
               Weight::kBold, 20 * u, rgb(kCream, 0.7f));
    }
    fill_rect(r_, {x + 24 * u, list_top - 1, w - 48 * u, 1}, rgb(kCream, 0.14f));
  }
  // The rows, scrolled so the selected one stays near the middle.
  const float target = static_cast<float>(std::clamp(sel - (shown - 1) / 2, 0, n - shown));
  ctl_scroll_ += (target - ctl_scroll_) * (1 - std::exp(-dt * 14));
  if (std::abs(target - ctl_scroll_) < 0.002f) ctl_scroll_ = target;
  float &anim = sel_anim_.try_emplace(Page::kControls, static_cast<float>(sel)).first->second;
  anim += (static_cast<float>(sel) - anim) * (1 - std::exp(-dt * 16));
  const SDL_Rect clip{static_cast<int>(x), static_cast<int>(list_top), static_cast<int>(w),
                      static_cast<int>(row_h * static_cast<float>(shown))};
  SDL_SetRenderClipRect(r_, &clip);
  {
    const float by = std::round(list_top + (anim - ctl_scroll_) * row_h);
    fill_gradient_v(r_, {x, by, w, row_h}, rgb(kTealLight, 0.92f), rgb(kTealDark, 0.92f));
    fill_rect(r_, {x, by, 5 * u, row_h}, rgb(kCrimson, 1));
  }
  const float shake = now_ - shake_t0_ < 0.3f ? std::sin((now_ - shake_t0_) * 60) * 6 * u * (1 - (now_ - shake_t0_) / 0.3f) : 0;
  for (int i = 0; i < n; ++i) {
    const float ry = std::round(list_top + (static_cast<float>(i) - ctl_scroll_) * row_h), cy = std::round(ry + row_h / 2);
    if (ry + row_h < list_top || ry > list_top + row_h * static_cast<float>(shown)) continue;
    const CtlRow &row = rows[static_cast<size_t>(i)];
    const bool on = i == sel;
    const float ei = ease((t() - 0.02f * static_cast<float>(i)) / 0.4f);
    const float a = (on ? 1.0f : 0.84f) * ei;
    const SDL_FColor ink = on ? SDL_FColor{1, 1, 1, a} : rgb(kCream, a);
    if (i) fill_rect(r_, {x + 24 * u, ry, w - 48 * u, 1}, rgb(kCream, 0.07f));
    type_mid(tr(row.label), x + 40 * u, cy, Face::kLarge, 2, on ? Weight::kBold : Weight::kRegular, 30 * u, ink);
    hits_.push_back({{x, ry, c_key - x - 20 * u, row_h}, 0, i});
    if (row.bind >= 0) {
      const Binding &b = c.bind[static_cast<size_t>(row.bind)];
      if (is_rapid(row.bind)) {
        // The rate, between chevrons, at the right of the action's column.
        const std::string v = std::to_string(b.rate) + "/s";
        const float vw = type_width(v, Face::kSmall, 2, Weight::kBold, 20 * u);
        const float vr = c_key - 40 * u, vx = vr - vw;
        const bool focus = on && col == 0;
        if (focus) {
          const SDL_FRect plate{std::round(vx - 40 * u), cy - std::round(21 * u), std::round(vw + 68 * u), std::round(42 * u)};
          fill_rect(r_, plate, rgb(kDeepNavy, 0.94f * ei));
          stroke_rect(r_, plate, std::max(1.0f, std::round(1.5f * u)), rgb(kGold, ei));
        }
        const float ca = (focus ? 1.0f : on ? 0.55f : 0.3f) * ei;
        chevron(r_, vx - 16 * u, cy, 7 * u, std::max(2.0f, 2.5f * u), -1, rgb(kGold, ca));
        type_mid(v, vx + (focus ? shake : 0.0f), cy, Face::kSmall, 2, Weight::kBold, 20 * u,
                 rgb(focus ? kGold : kCream, (focus ? 1.0f : 0.8f) * ei));
        chevron(r_, vr + 14 * u, cy, 7 * u, std::max(2.0f, 2.5f * u), +1, rgb(kGold, ca));
        // The chevrons first: a hit list is searched in order, and the cell's own hit covers them.
        hits_.push_back({{vx - 44 * u, ry, 30 * u, row_h}, 2, i});
        hits_.push_back({{vr, ry, 30 * u, row_h}, 3, i});
        hits_.push_back({{vx - 44 * u, ry, vw + 72 * u, row_h}, 7, i * 3});
      }
      for (int k = 1; k <= 2; ++k) {
        const float cx0 = k == 1 ? c_key : c_pad, cw = (k == 1 ? c_pad : c_end) - cx0 - 18 * u;
        const bool focus = on && col == k;
        const bool waiting = capture_ && !capture_strict_ && capture_bind_ == row.bind && capture_col_ == k - 1;
        const std::vector<std::string> &inputs = k == 1 ? b.keys : b.pad;
        hits_.push_back({{cx0 - 14 * u, ry, cw + 14 * u, row_h}, 7, i * 3 + k});
        if (focus) {
          // The cell in hand on a dark plate with a gold frame; while it waits, the frame pulses and a bar runs out.
          const SDL_FRect plate{cx0 - std::round(12 * u), cy - std::round(23 * u), std::round(cw + 6 * u), std::round(46 * u)};
          fill_rect(r_, plate, rgb(kDeepNavy, 0.95f * ei));
          const float pulse = waiting ? 0.55f + 0.45f * std::cos((now_ - capture_t0_) * 6.0f) : 1.0f;
          stroke_rect(r_, plate, std::max(1.0f, std::round((waiting ? 2.0f : 1.5f) * u)), rgb(kGold, pulse * ei));
          if (waiting) {
            const float left_frac = clamp01(1 - (now_ - capture_t0_) / kCaptureSeconds);
            fill_rect(r_, {plate.x, plate.y + plate.h - std::round(3 * u), std::round(plate.w * left_frac), std::round(3 * u)},
                      rgb(kGold, 0.8f * ei));
            const std::string v = tr(S::kWaiting);
            const float dots = std::fmod(now_ - capture_t0_, 1.2f);
            const float end = type_mid(v, cx0 + shake, cy, Face::kSmall, 2, Weight::kBold, 20 * u, rgb(kGold, ei));
            for (int d = 0; d < 3; ++d)
              if (dots > 0.3f * static_cast<float>(d))
                fill_rect(r_, {std::round(end + (6 + 10 * static_cast<float>(d)) * u), cy + std::round(4 * u),
                               std::round(4 * u), std::round(4 * u)},
                          rgb(kGold, ei));
            continue;
          }
        }
        float cx = cx0 + (focus ? shake : 0);
        if (inputs.empty()) {
          fill_rect(r_, {cx, cy - std::max(1.0f, std::round(u)), std::round(22 * u), std::max(2.0f, std::round(2 * u))},
                    rgb(kCream, (focus ? 0.6f : 0.28f) * ei));
          continue;
        }
        // Each input as a cap; one that another binding shares, in red.
        float need = 0;
        for (const std::string &s : inputs) need += input_cap(s, k == 2, type, 0, cy, 1, false, false, false) + 10 * u;
        const size_t fit = need - 10 * u <= cw ? inputs.size() : 1;
        for (size_t q = 0; q < fit; ++q) {
          const bool clash = shared_input(c, row.bind, inputs[q], k - 1);
          cx += input_cap(inputs[q], k == 2, type, cx, cy, ei, focus, clash, true) + 10 * u;
        }
        if (fit < inputs.size())
          type_mid("+" + std::to_string(inputs.size() - fit), cx, cy, Face::kSmall, 2, Weight::kBold, 20 * u,
                   rgb(kCream, 0.7f * ei));
      }
    } else if (row.kind == K::kToggle) {
      const std::string v = tr(toggle_on(row.id) ? S::kOn : S::kOff);
      const float vw = type_width(v, Face::kLarge, 2, Weight::kBold, 28 * u), rx = c_end - 16 * u;
      const float arrows = on ? 1.0f : 0.35f;
      chevron(r_, rx - vw - 34 * u, cy, 9 * u, std::max(2.0f, 3 * u), -1, rgb(kGold, arrows * ei));
      type_mid(v, rx - vw - 16 * u, cy, Face::kLarge, 2, Weight::kBold, 28 * u, ink);
      chevron(r_, rx + 6 * u, cy, 9 * u, std::max(2.0f, 3 * u), +1, rgb(kGold, arrows * ei));
      hits_.push_back({{x, ry, w, row_h}, 0, i});
    } else {
      chevron(r_, c_end - 10 * u, cy, 11 * u, std::max(2.0f, 3 * u), +1, rgb(kGold, (on ? 1.0f : 0.5f) * ei));
      hits_.push_back({{x, ry, w, row_h}, 0, i});
    }
  }
  SDL_SetRenderClipRect(r_, nullptr);
  in_table.reset();
  // More rows than fit: a slim scroll bar outside the panel's right edge, the part shown in gold.
  if (n > shown) {
    const float track = row_h * static_cast<float>(shown), bx = std::round(x + w + 14 * u), bw = std::round(4 * u);
    const float thumb = track * static_cast<float>(shown) / static_cast<float>(n);
    const float at = list_top + (track - thumb) * ctl_scroll_ / static_cast<float>(n - shown);
    fill_rect(r_, {bx, list_top, bw, track}, rgb(kCream, 0.14f * e));
    fill_rect(r_, {bx, std::round(at), bw, std::round(thumb)}, rgb(kGold, 0.9f * e));
  }

  // Right: the pads connected, then what the selected row does.
  const float table_bottom = list_top + row_h * static_cast<float>(shown) + pad;
  const float px0 = tall_ ? x : x + w + 60 * u, pw = tall_ ? std::round((w - 24 * u) / 2) : W - px0 - 120 * u;
  const float panel_bottom = tall_ ? std::round(table_bottom + below_gap + below_h) : table_bottom;
  const float er = ease((t() - 0.1f) / 0.5f);
  float py = tall_ ? std::round(table_bottom + below_gap) : y;
  float note_x = px0;
  {
    const float lines = 2 + (st.pads_waiting > 0 ? 0.8f : 0.0f);
    const float ph = tall_ ? below_h : std::round(74 * u + 52 * u * lines + 14 * u);
    fill_rect(r_, {px0, py, pw, ph}, rgb(kDeepNavy, 0.82f * er));
    const InkLog::Region in_pads(ink_log(), "the pads panel", {px0, py, pw, ph});
    type_mid(tr(S::kPadsTitle), px0 + 30 * u, py + 36 * u, Face::kSmall, 2, Weight::kBold, 20 * u, rgb(kGold, er));
    fill_rect(r_, {px0 + 30 * u, py + 58 * u, 44 * u, std::max(1.0f, std::round(2 * u))}, rgb(kGold, 0.9f * er));
    float ly = py + 74 * u + 26 * u;
    for (int p = 0; p < 2; ++p) {
      const bool mine = ctl_tab_ == p;
      const std::string &name = st.pads[static_cast<size_t>(p)];
      if (mine) fill_rect(r_, {px0, ly - 22 * u, std::round(4 * u), 44 * u}, rgb(kCrimson, er));
      type_mid(std::to_string(p + 1) + "P", px0 + 30 * u, ly, Face::kSmall, 3, Weight::kBold, 24 * u,
               rgb(kGold, (mine ? 1.0f : 0.7f) * er));
      const std::string shown_name = name.empty() ? tr(S::kPadNotConnected) : name;
      text_mid(text_, elide_end(text_, shown_name, Weight::kRegular, 22 * u, pw - 130 * u), px0 + 100 * u, ly,
               Weight::kRegular, 22 * u, rgb(kCream, (name.empty() ? 0.45f : mine ? 0.95f : 0.75f) * er));
      ly += 52 * u;
    }
    if (st.pads_waiting > 0)
      text_mid(text_, fmt(tr(S::kPadWaiting), std::to_string(st.pads_waiting)), px0 + 30 * u, ly - 8 * u,
               Weight::kRegular, 20 * u, rgb(kCream, 0.6f * er));
    if (tall_)
      note_x = px0 + pw + 24 * u;
    else
      py += ph + 24 * u;
  }
  {
    const CtlRow &row = rows[static_cast<size_t>(sel)];
    const float nw = tall_ ? x + w - note_x : pw;
    fill_rect(r_, {note_x, py, nw, panel_bottom - py}, rgb(kDeepNavy, 0.82f * er));
    const InkLog::Region in_note(ink_log(), "the note panel", {note_x, py, nw, panel_bottom - py});
    const float tx = note_x + 30 * u, tw = nw - 60 * u;
    float ty = py + 44 * u;
    type_mid(tr(row.label), tx, ty, Face::kLarge, 2, Weight::kBold, 30 * u, rgb(kCream, er));
    ty += 30 * u;
    fill_rect(r_, {tx, ty, 44 * u, std::max(1.0f, std::round(2 * u))}, rgb(kGold, 0.95f * er));
    ty += 42 * u;
    auto para = [&](const std::string &s, float px, SDL_FColor colour, Weight wt = Weight::kRegular) {
      for (const std::string &l : text_.wrap(s, wt, px, tw)) {
        text_.draw(l, tx, ty, wt, px, colour);
        ty += px * 1.5f;
      }
    };
    if (capture_ && !capture_strict_ && capture_bind_ == row.bind) {
      para(tr(S::kCaptureFor), 22 * u, rgb(kGold, er), Weight::kBold);
    } else {
      std::string note = tr(row.note);
      if (row.bind >= 0 && is_rapid(row.bind)) {
        const S own[4] = {S::kActShot, S::kActBomb, S::kActC, S::kActD};
        note = fmt(note.c_str(), tr(own[static_cast<int>(act_of(row.bind)) - static_cast<int>(Act::kRapidA)]));
      }
      para(note, 22 * u, rgb(kCream, 0.8f * er));
      if (row.bind >= 0 && is_rapid(row.bind)) {
        ty += 6 * u;
        para(fmt(tr(S::kPerSecond), std::to_string(c.bind[static_cast<size_t>(row.bind)].rate)), 24 * u, rgb(kGold, er),
             Weight::kBold);
      }
      if (row.bind >= 0) {
        // What shares an input with it, by column.
        std::vector<int> shared = conflicts(c, row.bind, 0);
        for (const int j : conflicts(c, row.bind, 1))
          if (std::find(shared.begin(), shared.end(), j) == shared.end()) shared.push_back(j);
        if (!shared.empty()) {
          ty += 14 * u;
          type_mid(tr(S::kConflictTitle), tx, ty, Face::kSmall, 2, Weight::kBold, 20 * u, rgb(kClash, er));
          ty += 38 * u;
          for (const int j : shared) {
            fill_rect(r_, {tx, ty - 9 * u, std::round(6 * u), std::round(6 * u)}, rgb(kClash, er));
            text_.draw(bind_title(j), tx + 20 * u, ty, Weight::kBold, 22 * u, rgb(kCream, 0.92f * er));
            ty += 33 * u;
          }
          ty += 6 * u;
          para(tr(S::kConflictNote), 20 * u, rgb(kCream, 0.62f * er));
        }
      }
    }
  }

  // The keys along the foot, for what the selected cell does.
  std::vector<std::pair<std::string, std::string>> keys;
  if (capture_ && !capture_strict_) {
    keys = {{"Esc", tr(S::kCancelCapture)}};
  } else if (rows[static_cast<size_t>(sel)].bind >= 0) {
    const bool rate = col == 0;
    keys = {{cap(Nav::kConfirm), tr(rate ? S::kFaster : S::kBind)},
            {cap(Nav::kAlt), tr(rate ? S::kSlower : S::kClear)}};
    if (!rate) keys.push_back({cap(Nav::kAdd), tr(S::kAddInput)});
    keys.push_back({cap(Nav::kLeft), tr(S::kColumn)});
    keys.push_back({cap(Nav::kBack), tr(S::kBack)});
  } else {
    keys = {{cap(Nav::kConfirm), tr(S::kSelect)}, {cap(Nav::kBack), tr(S::kBack)}};
  }
  draw_keys(keys);
}

// ---------------------------------------------------------------------------------------------------------------
// Save states and replays: the slots (a grid of the moments saved, with the selected one's details beside it), the
// recorded credits (a list, with the picture each ended on), the end of a replay, and the marks over the game in play.

namespace {

constexpr int kSlotCols = 5;  // the slots' grid: two rows of five

}  // namespace

void Ui::draw_picture(SDL_Texture *tex, float x, float y, float w, float alpha, bool smooth) {
  const float u = s_, h = std::round(w * 320.0f / 240.0f), m = std::round(8 * u);
  fill_rect(r_, {x - m, y - m, w + 2 * m, h + 2 * m}, rgb(kDeepNavy, 0.9f * alpha));
  stroke_rect(r_, {x - m, y - m, w + 2 * m, h + 2 * m}, std::max(1.0f, std::round(1.5f * u)), rgb(kCream, 0.3f * alpha));
  if (!tex) {
    fill_rect(r_, {x, y, w, h}, rgb(kPlate, alpha));
    return;
  }
  SDL_ScaleMode was = SDL_SCALEMODE_NEAREST;
  SDL_GetTextureScaleMode(tex, &was);
  SDL_SetTextureScaleMode(tex, smooth ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST);
  SDL_SetTextureAlphaModFloat(tex, alpha);
  const SDL_FRect dst{x, y, w, h};
  SDL_RenderTexture(r_, tex, nullptr, &dst);
  SDL_SetTextureAlphaModFloat(tex, 1);
  SDL_SetTextureScaleMode(tex, was);
}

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
  switch (n) {
    case Nav::kUp: to(sel - 1); return;
    case Nav::kDown: to(sel + 1); return;
    case Nav::kPrevTab: case Nav::kLeft: to(sel - 6); return;
    case Nav::kNextTab: case Nav::kRight: to(sel + 6); return;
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
      actions.push_back(Action::kWatchReplay);
      play(UiSound::kConfirm);
      return;
    case Nav::kAlt:
      if (!r) {
        play(UiSound::kLocked);
        return;
      }
      if (armed_ == Armed::kDelete && armed_index_ == sel) {
        armed_ = Armed::kNone;
        action_index = sel;
        actions.push_back(Action::kDeleteReplay);
        play(UiSound::kBack);
        return;
      }
      armed_ = Armed::kDelete;
      armed_index_ = sel;
      armed_t0_ = now_;
      play(UiSound::kAdjust, 0.8f);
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

void Ui::draw_replays(const UiState &st) {
  const float u = s_, W = static_cast<float>(W_), H = static_cast<float>(H_);
  draw_backdrop(0.22f);
  const float left = edge();
  draw_header(tr(S::kReplays), 170 * u);
  const float e = ease((t() - 0.05f) / 0.45f);
  const int n = static_cast<int>(st.replays.size());
  const float ty = std::round(250 * u);
  fill_rect(r_, {left - 18 * u, ty + 30 * u, W - 2 * left + 18 * u, 1}, rgb(kCream, 0.18f));
  if (n == 0) {
    // Nothing recorded yet: say what will be here, and how it gets here.
    const float pw = std::min(1400 * u, W - 2 * left), py = std::round(330 * u), ph = std::round(380 * u);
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
  type_mid(fmt(tr(S::kReplayCount), std::to_string(n)), left, ty, Face::kSmall, 2, Weight::kBold, 20 * u,
           rgb(kCream, 0.7f * e));
  const int sel = std::clamp(selection(Page::kReplays), 0, n - 1);

  // The list: each credit by when it was recorded, its length, the stage it reached and its score.
  // Upright: the list across the page, the picture and its details on a panel under it (the picture at a whole-number
  // scale near 640 rows at 1920).
  const float lx = left, ly = std::round(312 * u), row_h = std::round(80 * u);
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
    if (r.casual) {
      fill_circle(r_, xe + 22 * u, ry + 57 * u, 5 * u, rgb(kCrimson, er));
      text_mid(text_, tr(S::kBadgeCasual), xe + 34 * u, ry + 58 * u, Weight::kRegular, 19 * u, dim);
    }
    // The length at the right, in the game's letters.
    const float w = type_width(r.length, Face::kSmall, 3, Weight::kBold, 28 * u);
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
  // The picture and its details on a panel of their own, clear of the backdrop's art.
  const float pph = std::round(pic_w * 320.0f / 240.0f) + 2 * pm;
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
  if (iw > 160 * u) {
    label(tr(S::kReplayRecorded));
    text_mid(text_, r.recorded_date, ix, y + 38 * u, Weight::kBold, 26 * u, rgb(kCream, ex));
    text_mid(text_, r.recorded_clock, ix, y + 72 * u, Weight::kBold, 26 * u, rgb(kCream, 0.8f * ex));
    y += 130 * u;
    label(tr(S::kReplayLength));
    type_mid(r.length, ix, y + 40 * u, Face::kSmall, 3, Weight::kBold, 28 * u, rgb(kCream, ex));
    text_mid(text_, fmt(tr(S::kReplayFrames), std::to_string(r.frames)), ix, y + 76 * u, Weight::kRegular, 18 * u,
             rgb(kCream, 0.55f * ex));
    y += 130 * u;
    if (!r.stage.empty()) {
      label(tr(S::kReplayStage));
      int ks = 3;
      while (ks > 1 && type_width(r.stage, Face::kSmall, ks, Weight::kBold, 28 * u) > iw) --ks;
      type_mid(r.stage, ix, y + 40 * u, Face::kSmall, ks, Weight::kBold, 28 * u, rgb(kCream, ex));
      y += 104 * u;
    }
    if (r.score >= 0) {
      label(tr(S::kReplayScore));
      int ks = 2;
      const std::string s = std::to_string(r.score);
      while (ks > 1 && type_width(s, Face::kNumerals, ks, Weight::kBold, 30 * u) > iw) --ks;
      type_mid(s, ix, y + 40 * u, Face::kNumerals, ks, Weight::kBold, 30 * u, SDL_FColor{1, 1, 1, ex});
      y += 104 * u;
    }
    // At the foot of the column: plain or casual, or the question asked before a delete.
    const bool asking = armed_ == Armed::kDelete && armed_index_ == sel;
    const std::string what = asking ? fmt(tr(S::kSlotDeleteConfirm), cap(Nav::kAlt))
                                    : tr(r.casual ? S::kReplayCasualNote : S::kReplayPlainNote);
    const std::vector<std::string> lines = text_.wrap(what, Weight::kRegular, 21 * u, iw);
    float fy = top + pic_w * 320.0f / 240.0f - static_cast<float>(lines.size() - 1) * 31 * u - 6 * u;
    if (r.casual && !asking) {
      fill_circle(r_, ix + 6 * u, fy - 44 * u, 6 * u, rgb(kCrimson, ex));
      type_mid(tr(S::kBadgeCasual), ix + 22 * u, fy - 44 * u, Face::kSmall, 2, Weight::kBold, 18 * u, rgb(kCream, ex));
    }
    const float pulse = asking ? 0.75f + 0.25f * std::cos((now_ - armed_t0_) * 6.0f) : 1.0f;
    for (const std::string &l : lines) {
      text_mid(text_, l, ix, fy, asking ? Weight::kBold : Weight::kRegular, 21 * u,
               asking ? rgb(kGold, pulse * ex) : rgb(kCream, 0.72f * ex));
      fy += 31 * u;
    }
  }
  in_detail.reset();
  draw_keys({{cap(Nav::kConfirm), tr(S::kWatch)}, {cap(Nav::kAlt), tr(S::kDelete)}, {cap(Nav::kBack), tr(S::kBack)}});
}

void Ui::draw_replay_end(const UiState &st) {
  const float u = s_, W = static_cast<float>(W_), H = static_cast<float>(H_);
  draw_frozen_game(st, 0.72f);  // the picture the replay ended on, well back behind the card and the keys
  const float e = ease(t() / 0.45f);
  const float cw = std::round(900 * u), ch = std::round(430 * u);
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
  // The two choices, the selected one on the band.
  const std::vector<Item> list = items(Page::kReplayEnd);
  const int sel = selection(Page::kReplayEnd);
  float &anim = sel_anim_.try_emplace(Page::kReplayEnd, static_cast<float>(sel)).first->second;
  const float dt = std::clamp(now_ - last_now_, 0.0f, 0.1f);
  anim += (static_cast<float>(sel) - anim) * (1 - std::exp(-dt * 16));
  const float row_h = row_for(Face::kLarge, 2, 68 * u), ly = y + 250 * u;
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
  draw_keys({{cap(Nav::kConfirm), tr(S::kSelect)}, {cap(Nav::kBack), tr(S::kBackToReplays)}});
}

void Ui::draw_play_marks(const UiState &st, int width, int height, float now) {
  W_ = width;
  H_ = height;
  s_ = std::min(static_cast<float>(width) / 1920.0f, static_cast<float>(height) / 1080.0f);
  now_ = now;
  // On an upright screen: in the strip the gadgets keep clear at the right end of the band above the game.
  const MarksPlace place = marks_place(set_, width, height);
  if (place.bands) s_ = place.u;
  const float u = s_;
  if (!text_.ok()) return;
  SDL_SetRenderDrawBlendMode(r_, SDL_BLENDMODE_BLEND);
  std::optional<InkLog::Region> in_strip;  // the self-test's measure: their words stay in the strip
  if (place.bands) in_strip.emplace(ink_log(), "the marks' strip", place.strip);
  // At the top left of the screen, beside the game where there is room: a plate for each, one under another.
  float y = std::round(place.bands ? place.strip.y : 36 * u);
  float x = std::round(36 * u);
  auto plate = [&](std::string title, const std::string &hint, SDL_FColor accent, float progress) {
    float tw = type_width(title, Face::kSmall, 2, Weight::kBold, 18 * u);
    const float hw = hint.empty() ? 0 : text_.width(hint, Weight::kRegular, 17 * u);
    float w = std::round(std::max({tw + 48 * u, hw + 48 * u, progress >= 0 ? 260 * u : 0.0f}));
    // Upright, in the strip: as wide as it at most, set against its right end; a title too long for it gives what
    // follows its first wide gap (the replay's date) a line of its own, and the hint goes over as many as it needs.
    std::string after;
    std::vector<std::string> hints;
    if (!hint.empty()) hints.push_back(hint);
    if (place.bands) {
      w = std::min(w, place.strip.w);
      x = place.strip.x + place.strip.w - w;
      if (tw + 48 * u > w) {
        if (const size_t gap = title.find("  "); gap != std::string::npos) {
          after = title.substr(gap + 2);
          while (!after.empty() && after.front() == ' ') after.erase(0, 1);
          title.erase(gap);
          tw = type_width(title, Face::kSmall, 2, Weight::kBold, 18 * u);
        }
      }
      if (!hint.empty()) hints = text_.wrap(hint, Weight::kRegular, 17 * u, w - 48 * u);
    }
    const float lines = static_cast<float>(hints.size()) + (after.empty() ? 0.0f : 1.0f);
    const float h = place.bands ? std::round(44 * u + (lines > 0 ? 30 * u + 26 * u * (lines - 1) : 0) +
                                             (progress >= 0 ? 14 * u : 0))
                                : std::round((hint.empty() ? 44 : 74) * u + (progress >= 0 ? 14 * u : 0));
    fill_rect(r_, {x, y, w, h}, rgb(kDeepNavy, 0.86f));
    fill_rect(r_, {x, y, std::round(4 * u), h}, accent);
    type_mid(title, x + 24 * u, y + 22 * u, Face::kSmall, 2, Weight::kBold, 18 * u, rgb(kCream, 0.95f));
    float yy = y + 44 * u;
    if (!after.empty()) {
      text_mid(text_, after, x + 24 * u, yy + 4 * u, Weight::kRegular, 17 * u, rgb(kCream, 0.85f));
      yy += 26 * u;
    }
    if (progress >= 0) {
      fill_rect(r_, {x + 24 * u, yy, w - 48 * u, std::round(4 * u)}, rgb(kCream, 0.18f));
      fill_rect(r_, {x + 24 * u, yy, std::round((w - 48 * u) * std::clamp(progress, 0.0f, 1.0f)), std::round(4 * u)},
                rgb(kGold, 0.95f));
      yy += 14 * u;
    }
    for (const std::string &l : hints) {
      text_mid(text_, l, x + 24 * u, yy + 12 * u, Weight::kRegular, 17 * u, rgb(kCream, 0.7f));
      yy += 26 * u;
    }
    y += h + 12 * u;
  };
  if (st.replay)
    plate(tr(S::kBadgeReplay) + std::string("  ") + st.replay_when,
          st.fast ? std::string(tr(S::kBadgeFast)) + "  ×3" : fmt(tr(S::kBadgeFastHint), st.fast_key),
          rgb(kGold), st.replay_progress);
  else if (st.fast)
    plate(tr(S::kBadgeFast), "×3", rgb(kGold), -1);
  if (st.stepping)
    plate(tr(S::kBadgeStep), fmt(tr(S::kBadgeStepHint), st.step_key), rgb(kViolet), -1);
  else if (st.slow)
    plate(tr(S::kBadgeSlow), "×½", rgb(kViolet), -1);
  if (st.casual && !st.replay) {
    // The casual mark: small and quiet, at the foot of the same side.
    const std::string c = tr(S::kBadgeCasual);
    const float tw = type_width(c, Face::kSmall, 2, Weight::kBold, 17 * u);
    const float h = std::round(36 * u), w = std::round(tw + 56 * u);
    float by = std::round(static_cast<float>(H_) - 36 * u - h);
    if (place.bands) {
      // Under the plates in the strip, at its right end.
      x = place.strip.x + place.strip.w - w;
      by = y;
    }
    fill_rect(r_, {x, by, w, h}, rgb(kDeepNavy, 0.72f));
    fill_circle(r_, x + 20 * u, by + h / 2, 6 * u, rgb(kCrimson, 0.95f));
    type_mid(c, x + 36 * u, by + h / 2, Face::kSmall, 2, Weight::kBold, 17 * u, rgb(kCream, 0.8f));
  }
}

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
    y += 40 * u;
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

// ---------------------------------------------------------------------------------------------------------------
// The screen the game is on: the Display page's Screen row, and the question after the game moved to another screen.

bool Ui::screen_row() const { return st_ && (st_->screens.size() > 1 || !set_.screen.automatic); }

std::string Ui::screen_value(float max_w) const {
  if (set_.screen.automatic) return tr(S::kScreenAuto);
  const std::vector<ScreenInfo> none;
  const std::vector<ScreenInfo> &list = st_ ? st_->screens : none;
  const int i = find_screen(set_.screen, list);
  auto make = [&](const std::string &name) {
    if (i >= 0) {
      ScreenInfo s = list[static_cast<size_t>(i)];
      s.name = name;
      return screen_label(i + 1, s);
    }
    ScreenChoice c = set_.screen;
    c.name = name;
    return missing_label(c);
  };
  const std::string name = set_.screen.name;
  std::string v = make(name);
  // Measured in the program's own bold face at the row's size, as it is drawn when the game's face is too wide.
  const float px = 28 * s_;
  if (max_w <= 0 || name.empty() || text_.width(v, Weight::kBold, px) <= max_w) return v;
  // Too long: the name shortened at its end, a character at a time, the number and the size kept whole.
  std::vector<size_t> starts;
  for (size_t at = 0; at < name.size();) {
    starts.push_back(at);
    next_code_point(name, at);
  }
  for (size_t keep = starts.size(); keep-- > 1;) {
    v = make(name.substr(0, starts[keep]) + "…");
    if (text_.width(v, Weight::kBold, px) <= max_w) break;
  }
  return v;
}

void Ui::ask_screen() {
  screen_ask_ = true;
  screen_ask_sel_ = 0;  // Keep: one press where the player can see it; nothing at all where they cannot
  screen_ask_t0_ = now_;
  capture_ = false;
  play(UiSound::kPage);
}

void Ui::screen_ask_nav(Nav n) {
  switch (n) {
    case Nav::kLeft:
    case Nav::kUp:
    case Nav::kRight:
    case Nav::kDown: {
      const int to = n == Nav::kLeft || n == Nav::kUp ? 0 : 1;
      if (to != screen_ask_sel_) play(UiSound::kMove, to ? 1.03f : 1.0f);
      screen_ask_sel_ = to;
      return;
    }
    case Nav::kConfirm:
      play(screen_ask_sel_ == 0 ? UiSound::kConfirm : UiSound::kBack);
      actions.push_back(screen_ask_sel_ == 0 ? Action::kKeepScreen : Action::kRevertScreen);
      return;
    case Nav::kBack:
      play(UiSound::kBack);
      actions.push_back(Action::kRevertScreen);
      return;
    default: return;
  }
}

void Ui::draw_screen_ask(const UiState &st) {
  const float u = s_, W = static_cast<float>(W_), H = static_cast<float>(H_);
  const float e = ease((now_ - screen_ask_t0_) / 0.3f);
  // The page dimmed under it, so the question is the one thing to read.
  fill_rect(r_, {0, 0, W, H}, rgb(kShade, 0.72f * e));
  const float bw = std::round(std::min(840 * u, W - 80 * u)), pad = std::round(52 * u);
  const float band_h = std::round(88 * u), bar_h = std::max(2.0f, std::round(6 * u));
  const float left = std::clamp(st.screen_ask_left, 0.0f, kKeepScreenSeconds);
  const std::string secs = std::to_string(static_cast<int>(std::ceil(left - 1e-3f)));
  const std::string where = screen_value(0);
  // The words as they wrap with the most digits they will have, so the panel keeps its size as the seconds go.
  const size_t body_lines =
      text_.wrap(format(tr(S::kScreenKeepBody), {"10"}), Weight::kRegular, 24 * u, bw - 2 * pad).size();
  const std::vector<std::string> body =
      text_.wrap(format(tr(S::kScreenKeepBody), {secs}), Weight::kRegular, 24 * u, bw - 2 * pad);
  const float line_h = std::round(36 * u), btn_h = row_for(Face::kLarge, 2, 66 * u), keys_h = std::round(44 * u);
  const float where_h = std::max(std::round(46 * u), std::ceil(type_depth(Face::kLarge, 2)) + 12 * u);
  const float bh = std::round(band_h + bar_h + 34 * u + where_h + 10 * u +
                              line_h * static_cast<float>(std::max(body_lines, body.size())) + 34 * u + btn_h + 26 * u +
                              keys_h + 20 * u);
  const SDL_FRect box{std::round((W - bw) / 2), std::round((H - bh) / 2 + (1 - e) * 22 * u), bw, bh};
  screen_ask_rect_ = box;
  const InkLog::Region in_box(ink_log(), "the screen question", box);  // the self-test's measure
  // A shadow, the deep body, the title on the grey-teal band with the crimson rule at its left.
  fill_rect(r_, {box.x + 10 * u, box.y + 24 * u, bw, bh}, rgb(0x000000, 0.45f * e));
  fill_rect(r_, box, rgb(kDeepNavy, 0.98f * e));
  stroke_rect(r_, box, std::max(1.0f, std::round(1.5f * u)), rgb(kCream, 0.18f * e));
  fill_gradient_v(r_, {box.x, box.y, bw, band_h}, rgb(kTealLight, 0.95f * e), rgb(kTealDark, 0.95f * e));
  fill_rect(r_, {box.x, box.y, bw, std::max(1.0f, 1.5f * u)}, rgb(kTealRule, 0.6f * e));
  fill_rect(r_, {box.x, box.y, std::round(6 * u), band_h}, rgb(kCrimson, e));
  {
    const std::string title = tr(S::kScreenKeepTitle);
    const int k = fit_scale({title}, Face::kLarge, 3, bw - 2 * pad);
    type_mid(title, box.x + pad - (1 - e) * 20 * u, box.y + band_h / 2, Face::kLarge, k, Weight::kDisplay, 42 * u,
             rgb(kCream, e));
  }
  // The time left, draining along the band's foot.
  const float by = box.y + band_h;
  fill_rect(r_, {box.x, by, bw, bar_h}, rgb(kCream, 0.10f * e));
  fill_rect(r_, {box.x, by, std::round(bw * left / kKeepScreenSeconds), bar_h}, rgb(kGold, 0.95f * e));
  // Which screen this is, then when it goes back.
  float y = by + bar_h + 34 * u;
  // (In the program's own face where the game's is too wide for the panel, as on the row.)
  if (type_width(where, Face::kLarge, 2, Weight::kBold, 28 * u) <= bw - 2 * pad)
    type_mid(where, box.x + pad, std::round(y + where_h / 2), Face::kLarge, 2, Weight::kBold, 28 * u, rgb(kGold, e));
  else
    text_mid(text_, screen_value(bw - 2 * pad), box.x + pad, std::round(y + where_h / 2), Weight::kBold, 28 * u,
             rgb(kGold, e));
  y += where_h + 10 * u;
  for (const std::string &l : body) {
    text_mid(text_, l, box.x + pad, std::round(y + line_h / 2), Weight::kRegular, 24 * u, rgb(kCream, 0.88f * e));
    y += line_h;
  }
  y = box.y + bh - 20 * u - keys_h - 26 * u - btn_h;
  // Keep and Go back, side by side; the one selected on the band.
  const S labels[2] = {S::kScreenKeep, S::kScreenRevert};
  const float gap = std::round(24 * u), btn_w = std::floor((bw - 2 * pad - gap) / 2);
  const int k = fit_scale({tr(labels[0]), tr(labels[1])}, Face::kLarge, 2, btn_w - 48 * u);
  for (int i = 0; i < 2; ++i) {
    const bool on = i == screen_ask_sel_;
    const SDL_FRect b{box.x + pad + static_cast<float>(i) * (btn_w + gap), std::round(y), btn_w, std::round(btn_h)};
    if (on) {
      fill_gradient_v(r_, b, rgb(kTealLight, 0.95f * e), rgb(kTealDark, 0.95f * e));
      fill_rect(r_, {b.x, b.y + b.h - std::round(4 * u), b.w, std::round(4 * u)}, rgb(kCrimson, e));
    } else {
      fill_rect(r_, b, rgb(kNavy, 0.95f * e));
      stroke_rect(r_, b, std::max(1.0f, std::round(1.5f * u)), rgb(kCream, 0.22f * e));
    }
    const std::string label = tr(labels[i]);
    const float lw = type_width(label, Face::kLarge, k, on ? Weight::kBold : Weight::kRegular, 28 * u);
    type_mid(label, b.x + (b.w - lw) / 2, b.y + b.h / 2, Face::kLarge, k, on ? Weight::kBold : Weight::kRegular,
             28 * u, on ? SDL_FColor{1, 1, 1, e} : rgb(kCream, 0.8f * e));
    hits_.push_back({b, 9, i});
  }
  // The keys that answer it, along the panel's foot.
  float kx = box.x + pad;
  const float ky = std::round(box.y + bh - 20 * u - keys_h / 2);
  const std::pair<std::string, std::string> keys[2] = {{cap(Nav::kConfirm), tr(S::kSelect)},
                                                        {cap(Nav::kBack), tr(S::kScreenRevert)}};
  for (const auto &[key, what] : keys) {
    kx = type_mid(key, kx, ky, Face::kSmall, 2, Weight::kBold, 20 * u, rgb(kGold, e));
    kx = type_mid(what, kx + 12 * u, ky, Face::kSmall, 2, Weight::kRegular, 22 * u, rgb(kCream, 0.82f * e)) + 40 * u;
  }
}

}  // namespace rg
