// The menus (ui.h): the pages' stack, their entries and their values, the menu's clock, and draw(), which draws the
// page on top (each page's drawing is in a file of its own: ui_title.cpp, ui_settings.cpp...).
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

// ---------------------------------------------------------------------------------------------------------------
// Pages and their entries

namespace {

// A settings page's rows as shown: those used every day and a last row that opens the others (`seldom`, by id); or,
// with `more`, the others alone.
template <typename Item>
std::vector<Item> behind_more(std::vector<Item> rows, std::initializer_list<int> seldom, bool more) {
  std::vector<Item> shown;
  for (Item &r : rows)
    if ((std::find(seldom.begin(), seldom.end(), r.id) != seldom.end()) == more) shown.push_back(std::move(r));
  if (!more && shown.size() < rows.size()) shown.push_back({kIdMore, S::kMore, S::kMoreNote, K::kLink});
  return shown;
}

}  // namespace

std::vector<Ui::Item> Ui::items(Page p) const { return items(p, more_); }

std::vector<Ui::Item> Ui::items(Page p, bool more) const {
  switch (p) {
    case Page::kTitle:
      return {{kIdPlay, S::kPlay, S::kPlayNote, K::kAction},
              // Locked for a game practice does not know (none of this release's).
              {kIdPractice, S::kPractice, S::kPracticeNote, st_ && !st_->practice.known ? K::kLocked : K::kLink},
              {kIdReplays, S::kReplays, S::kReplaysNote, K::kLink},
              {kIdCollection, S::kCollection, S::kCollectionNote, K::kLink},
              {kIdSettings, S::kSettings, S::kSettingsNote, K::kLink},
              {kIdQuit, S::kQuit, S::kQuitNote, K::kAction}};
    case Page::kPause:
      if (st_ && st_->replay) {  // a replay playing: watched, not played; practice takes it over where it is
        // A clip of a stretch of it: one entry marks its start, then its end, then saves it; a second forgets the
        // marks once there is one.
        std::vector<Item> list = {{kIdResume, S::kResume, S::kResumeNote, K::kAction},
                                  {kIdTakeOverHere, S::kPracticeTakeOver, S::kPracticeTakeOverNote,
                                   st_->practice.known ? K::kAction : K::kLocked},
                                  {kIdRestartReplay, S::kRestartReplay, S::kRestartReplayNote, K::kAction}};
        if (st_->clip_mark_in < 0)
          list.push_back({kIdClipMark, S::kClipMarkStart, S::kClipMarkStartNote, K::kAction});
        else if (st_->clip_mark_out < 0)
          list.push_back({kIdClipMark, S::kClipMarkEnd, S::kClipMarkEndNote, K::kAction});
        else
          list.push_back({kIdClipMark, S::kClipSaveMarked, S::kClipSaveMarkedNote, K::kAction});
        if (st_->clip_mark_in >= 0) list.push_back({kIdClipClear, S::kClipClearMarks, S::kClipClearMarksNote, K::kAction});
        list.insert(list.end(), {{kIdSettings, S::kSettings, S::kSettingsNote, K::kLink},
                                 {kIdMedia, S::kMedia, S::kMediaNote, K::kAction},
                                 {kIdStopReplay, S::kStopReplay, S::kStopReplayNote, K::kAction}});
        return list;
      }
      if (st_ && st_->practice.active)  // a practice credit: its start again, or another start
        return {{kIdResume, S::kResume, S::kResumeNote, K::kAction},
                {kIdPracticeAgain, S::kPracticeAgain, S::kPracticeAgainNote, K::kAction},
                {kIdPracticeChange, S::kPracticeChange, S::kPracticeChangeNote, K::kAction},
                {kIdSettings, S::kSettings, S::kSettingsNote, K::kLink},
                {kIdMedia, S::kMedia, S::kMediaNote, K::kAction},
                {kIdQuitToMenu, S::kQuitToMenu, S::kQuitToMenuNote, K::kAction}};
      return {{kIdResume, S::kResume, S::kResumeNote, K::kAction},
              {kIdSave, S::kSaveState, S::kSaveStateNote, K::kLink},
              {kIdLoad, S::kLoadState, S::kLoadStateNote, K::kLink},
              {kIdRestart, S::kRestartCredit, S::kRestartCreditNote, K::kAction},
              {kIdSettings, S::kSettings, S::kSettingsNote, K::kLink},
              {kIdMedia, S::kMedia, S::kMediaNote, K::kAction},
              {kIdQuitToMenu, S::kQuitToMenu, S::kQuitToMenuNote, K::kAction}};
    case Page::kChallengeEnd:  // a challenge done or failed: again, its proof, back to it, or out
      return {{kIdChallengeAgain, S::kChallengeTryAgain, S::kChallengeTryAgainNote, K::kAction},
              {kIdChallengeProof, S::kChallengeCheckProof, S::kChallengeCheckProofNote,
               st_ && st_->challenge.proof_kept && !st_->challenge.checking ? K::kAction : K::kLocked},
              {kIdChallengeBack, S::kChallengeBackTo, S::kChallengeBackToNote, K::kAction},
              {kIdQuitToMenu, S::kQuitToMenu, S::kQuitToMenuNote, K::kAction}};
    case Page::kReplayEnd:
      return {{kIdWatchAgain, S::kWatchAgain, S::kWatchAgainNote, K::kAction},
              {kIdRankOfReplay, S::kRankStory, S::kRankStoryNote, K::kAction},
              st_ && st_->replay_from_board  // a shared run watched: back to the run on the board
                  ? Item{kIdBackToReplays, S::kSharedBackToRuns, S::kSharedBackToRunsNote, K::kAction}
                  : Item{kIdBackToReplays, S::kBackToReplays, S::kBackToReplaysNote, K::kAction}};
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
          // Its note names the keys that switch, or with a pad in use (a handheld) the row itself.
          rows.push_back({kIdWindow, S::kWindowMode,
                          pad_in_use() ? S::kWindowModeNotePad
                                                  : on_this_system(S::kWindowModeNote, S::kWindowModeNoteMac),
                          K::kChoice});
          rows.push_back({kIdVsync, S::kVsync, S::kVsyncNote, K::kToggle});
          rows.push_back({kIdShotKey, S::kScreenshotKey, S::kScreenshotKeyNote, K::kKey});
          // Last, so the rows above keep their places: the marks over the enemy bullets, with a picture of the look.
          rows.push_back({kIdEnemyBullets, S::kEnemyBullets, S::kEnemyBulletsNote, K::kChoice});
          return behind_more(std::move(rows),
                             {kIdSmoothing, kIdStrength, kIdVsync, kIdShotKey, kIdScreen}, more);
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
        {
          // Run-ahead's note says so when this computer cannot hold all of it at full speed.
          const int most = st_ ? st_->run_ahead_most : 2;
          const S ahead_note = most >= 2 ? S::kRunAheadNote : most == 1 ? S::kRunAheadSlow : S::kRunAheadSlowAll;
          return behind_more(
                 std::vector<Item>{{kIdOperator, S::kOperatorMenu, S::kOperatorMenuNote, K::kAction},
                  {kIdCpuTiming, S::kCpuTiming, S::kCpuTimingNote, K::kToggle},
                  {kIdRunAhead, S::kRunAhead, ahead_note, K::kChoice},
                  {kIdGhost, S::kGhost, S::kGhostNote, K::kChoice},
                  {kIdClipLength, S::kClipLength, S::kClipLengthNote, K::kChoice},
                  {kIdClipSize, S::kClipSize, S::kClipSizeNote, K::kChoice},
                  {kIdResetScores, S::kResetScores, S::kResetScoresNote, K::kLocked}},
                 {kIdCpuTiming, kIdClipLength, kIdClipSize, kIdResetScores}, more);
        }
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
          // Last, the screen they are on: absent with one screen and none remembered (as the Display page's Screen).
          if (gadget_screen_row())
            rows.push_back({kIdGadgetScreen, S::kGadgetScreen, S::kGadgetScreenNote, K::kChoice});
          return behind_more(std::move(rows),
                             {kIdGadgetSpeedSide, kIdGadgetInputsSide, kIdGadgetRank, kIdGadgetPower, kIdGadgetMedal,
                              kIdGadgetLives, kIdGadgetItems, kIdGadgetBombs, kIdGadgetShield, kIdGadgetBoss,
                              kIdGadgetPace, kIdGadgetScreen},
                             more);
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
    case Page::kMuseum: return st_ && st_->museum ? static_cast<int>(st_->museum->pictures.size()) : 0;
    case Page::kRankStory: return rank_moments();
    case Page::kPractice: return practice_row_count();
    case Page::kChallengeMake: return challenge_make_rows();
    default: return static_cast<int>(items(p).size());
  }
}

int Ui::selection(Page p) const {
  if (p == Page::kPractice)  // the row, the replay or the moment, or the challenge, as the page shows them
    return practice_.tab == 0   ? practice_row_
           : practice_.tab == 2 ? challenge_sel_
           : practice_level_ == 0 ? practice_replay_
                                  : practice_moment_;
  if (p == Page::kChallengeMake) return make_row_;
  const auto it = sel_.find(p);
  return it == sel_.end() ? 0 : it->second;
}

void Ui::set_selection(Page p, int i) {
  const int n = std::max(1, count(p));
  if (p == Page::kPractice) {
    (practice_.tab == 0   ? practice_row_
     : practice_.tab == 2 ? challenge_sel_
     : practice_level_ == 0 ? practice_replay_
                            : practice_moment_) = std::clamp(i, 0, n - 1);
    return;
  }
  if (p == Page::kChallengeMake) {
    make_row_ = std::clamp(i, 0, n - 1);
    return;
  }
  sel_[p] = std::clamp(i, 0, n - 1);
}

void Ui::set_tab(int t) {
  t = ((t % 6) + 6) % 6;
  if (t == tab_ && !more_) return;
  tab_ = t;
  more_ = false;
  sel_[Page::kSettings] = 0;
  sel_anim_.erase(Page::kSettings);
  set_.settings_tab = t;
  settings_changed = true;
}

void Ui::set_more(bool on) {
  if (on == more_) return;
  more_ = on;
  const std::vector<Item> list = items(Page::kSettings);
  // Back among the everyday rows: on the row that led away.
  sel_[Page::kSettings] = on ? 0 : static_cast<int>(list.size()) - 1;
  sel_anim_.erase(Page::kSettings);
  page_t0_ = now_ - 0.3f;
}

bool Ui::covers_game() const {
  return !stack_.empty() && (stack_.front() == Page::kPause || stack_.front() == Page::kRestarting ||
                             stack_.front() == Page::kReplayEnd || stack_.front() == Page::kRankStory ||
                             stack_.front() == Page::kChallengeEnd);
}

void Ui::set_states_saving(bool save) {
  if (save == states_save_) return;
  states_save_ = save;
  armed_ = Armed::kNone;
  page_t0_ = now_ - 0.3f;  // the cards stay; only the words change
}

void Ui::open(Page p) {
  stack_.clear();
  practice_ask_ = false;  // the dialog said once belongs to the page it was asked over
  typing_ = 0;
  if (p == Page::kPractice) practice_level_ = 0;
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
  return id == kIdQuit ? 0 : i;
}

void Ui::enter_game() {
  if (!set_.first_run_done) {
    open(Page::kWelcome);
    return;
  }
  sel_anim_.erase(Page::kTitle);
  const int card = selection(Page::kGameSelect);
  open(Page::kTitle);
  sel_[Page::kGameSelect] = card;
}

void Ui::push(Page p) {
  stack_.push_back(p);
  page_t0_ = now_;
  if (p == Page::kPractice) {  // opened again (Change the start too): on the list of replays, no dialog up
    practice_level_ = 0;
    practice_ask_ = false;
  }
  if (p == Page::kAbout) scroll_ = scroll_anim_ = 0;
  if (p == Page::kSettings) {
    sel_[Page::kSettings] = 0;
    more_ = false;
  }
  if (p == Page::kReplays) replay_menu_ = false;
  if (p == Page::kMuseum) {
    museum_hidden_ = false;
    museum_zoom_ = 0;
    museum_wake_t_ = now_;
  }
  if (p == Page::kControls) ctl_col_ = 1;
  armed_ = Armed::kNone;
}

void Ui::back() {
  const Page p = page();
  switch (p) {
    case Page::kWelcome: return;
    case Page::kRestarting:
      // Restarting a credit takes a second or two; running a replay on to a moment can take long: Back stops it. Asked
      // whatever the state drawn last says (a Back in the loop the replay began comes before it is drawn); stopping
      // does nothing without a replay, as while a credit restarts.
      play(st_ && st_->seeking ? UiSound::kBack : UiSound::kLocked);
      actions.push_back(Action::kStopReplay);
      return;
    case Page::kPause:
      play(UiSound::kBack);
      actions.push_back(Action::kResume);
      return;
    case Page::kReplayEnd:
      play(UiSound::kBack);
      actions.push_back(Action::kStopReplay);
      return;
    case Page::kChallengeEnd:  // as Back to the challenge
      play(UiSound::kBack);
      actions.push_back(Action::kChallengeBack);
      return;
    case Page::kChallengeMake:
      play(UiSound::kBack);
      if (typing_) {  // what was there is kept
        draft_.name = typing_ == 1 ? typing_before_ : draft_.name;
        draft_.text = typing_ == 2 ? typing_before_ : draft_.text;
        typing_ = 0;
        return;
      }
      if (stack_.size() > 1) stack_.pop_back();
      page_t0_ = now_ - kSettled;
      return;
    case Page::kRankStory:
      // Over the game after its game over: back to it, as it was. Over a page: back to that page.
      play(UiSound::kBack);
      actions.push_back(Action::kRankClose);
      if (stack_.size() <= 1) {
        actions.push_back(Action::kResume);
        return;
      }
      stack_.pop_back();
      page_t0_ = now_;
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
    case Page::kSettings:
      if (more_) {  // the seldom used rows: back to the everyday ones
        play(UiSound::kBack);
        set_more(false);
        return;
      }
      break;
    case Page::kReplays:
      if (replay_menu_) {
        replay_menu_nav(Nav::kBack);
        return;
      }
      break;
    case Page::kMuseum:
      if (museum_hidden_ || museum_chrome() < 1) {  // the interface away: Back brings it back first
        museum_hidden_ = false;
        museum_wake();
        play(UiSound::kBack);
        return;
      }
      break;
    case Page::kPractice:
      // The question is let be, a start being made let go, the moments closed; else back to the title menu.
      play(UiSound::kBack);
      if (practice_ask_) {
        practice_ask_ = false;
        return;
      }
      if (st_ && st_->practice.preparing) {
        actions.push_back(Action::kPracticeCancel);
        return;
      }
      if (practice_.tab == 1 && practice_level_ == 1) {
        practice_level_ = 0;
        return;
      }
      actions.push_back(Action::kPracticeLeave);
      if (stack_.size() > 1) stack_.pop_back();
      page_t0_ = now_;
      return;
    case Page::kBoard:  // the page left at once: what it was asking is let go, never waited for
      play(UiSound::kBack);
      typing_ = 0;
      actions.push_back(Action::kBoardLeave);
      if (stack_.size() > 1) stack_.pop_back();
      page_t0_ = now_;
      return;
    case Page::kBoardRun:
      play(UiSound::kBack);
      actions.push_back(Action::kBoardRunClose);
      if (stack_.size() > 1) stack_.pop_back();
      page_t0_ = now_ - kSettled;
      // Back on the code's tab: the keyboard types again.
      typing_ = board_tab_ == 2 && device_ != Device::kPad ? 4 : 0;
      return;
    case Page::kShare:
      play(UiSound::kBack);
      if (share_step_ == ShareStep::kAskRemove) {  // the question let be
        share_step_ = ShareStep::kShared;
        share_sel_ = 0;
        return;
      }
      typing_ = 0;
      actions.push_back(Action::kShareClose);
      if (stack_.size() > 1) stack_.pop_back();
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
  if (replay_menu_ && now - replay_menu_t0_ < 0.6f) return true;
  if (practice_ask_ && now - practice_ask_t0_ < 0.8f) return true;  // the practice dialog easing in
  if (art_.ok() && now - art_.appeared_at < 2.6f) return true;  // the art fading in, the sky settling
  if (page() == Page::kRestarting) return true;
  if (page() == Page::kMuseum && st_ && st_->museum) {
    // Music playing (its meter and clock), the museum being made, a picture that moves, the interface fading.
    const MuseumView &m = *st_->museum;
    if (m.playing >= 0 || m.making || (m.sounds_ready && !m.pictures_ready && !m.failed)) return true;
    if (museum_room_ == 0) {
      const int i = selection(Page::kMuseum);
      if (i >= 0 && i < static_cast<int>(m.pictures.size()) && m.pictures[static_cast<size_t>(i)].frames.size() > 1)
        return true;
      const float c = museum_chrome();
      if (c > 0 && c < 1) return true;
      if (c >= 1 && !museum_hidden_ && m.pictures_ready && !m.pictures.empty()) return true;  // the wait before it goes
    }
  }
  if (page() == Page::kRankStory && st_ && st_->rank_reading) return true;  // its progress
  if (page() == Page::kPractice && st_) {
    // A start being made, pictures and ranks coming, a replay's moments being found: each shows as it comes.
    const PracticeView &v = st_->practice;
    if (v.preparing || v.ranks_reading || v.pictures_made < static_cast<int>(v.entries.size()) ||
        (v.replay_open >= 0 && !v.moments_complete) || practice_ask_ || st_->challenge.checking)
      return true;
  }
  if (page() == Page::kChallengeEnd && st_ && st_->challenge.checking) return true;  // the proof's check, as it goes
  if ((page() == Page::kBoard || page() == Page::kBoardRun || page() == Page::kShare) && st_) {
    // A request under way turns its mark; a share or removal answered changes the dialog's step.
    const BoardView &b = st_->board;
    if (b.ask.asking || b.asking_more || b.run_ask.asking || b.sharing || b.removing || b.race_making) return true;
    if (page() == Page::kBoardRun && !b.run_in && !b.run_ask.failed) return true;
    if (now - share_t0_ < 0.8f || now - board_shake_t0_ < 0.35f) return true;
  }
  if (typing_) return true;  // the caret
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
  std::vector<Item> all = items(Page::kSettings, false);  // the rows behind More too
  const std::vector<Item> seldom = items(Page::kSettings, true);
  all.insert(all.end(), seldom.begin(), seldom.end());
  for (const Item &it : all) {
    if (it.label != label) continue;
    if (it.kind == K::kSlider) return std::to_string(slider(it.id).value) + "%";
    if (it.kind == K::kToggle) return tr(toggle_on(it.id) ? S::kOn : S::kOff);
    switch (it.id) {
      case kIdRotation: return tr(kRotNames[set_.rotation / 90]);
      case kIdScaling: return tr(kScalingNames[static_cast<int>(set_.scaling)]);
      case kIdFilter: return tr(kFilterNames[static_cast<int>(set_.filter)]);
      case kIdWindow: return tr(kWindowNames[static_cast<int>(set_.window)]);
      case kIdScreen: return screen_value(0);
      case kIdGadgetScreen: return gadget_screen_value(0);
      case kIdSide: return tr(kPanelNames[static_cast<int>(set_.side_panels)]);
      case kIdEnemyBullets: return tr(kBulletNames[static_cast<int>(set_.enemy_bullets)]);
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
      case kIdRunAhead:
        return tr(set_.run_ahead <= 0 ? S::kOff : set_.run_ahead == 1 ? S::kRunAheadOne : S::kRunAheadTwo);
      case kIdGhost:
        if (st_ && !st_->ghost_value.empty()) return st_->ghost_value;
        return tr(set_.ghost == GhostChoice::kBest ? S::kGhostBest : S::kOff);
      case kIdClipLength: return format(tr(S::kClipSeconds), {std::to_string(set_.clip_seconds)});
      case kIdClipSize: return tr(kClipSizeNames[std::clamp(set_.clip_size, 0, 2)]);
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
    // The limits settings.toml is read with (settings.h), which RecompLauncher's page offers too.
    case kIdStrength:
      return {set_.filter_strength, kFilterStrengthRange.lo, kFilterStrengthRange.hi, kFilterStrengthRange.step};
    case kIdBrightness: return {set_.brightness, kBrightnessRange.lo, kBrightnessRange.hi, kBrightnessRange.step};
    case kIdGameVolume:
      return {set_.volume_of(st_ && st_->game ? st_->game->id : set_.last_game), kGameVolumeRange.lo,
              kGameVolumeRange.hi, kGameVolumeRange.step};
    default: return {set_.master_volume, kMasterVolumeRange.lo, kMasterVolumeRange.hi, kMasterVolumeRange.step};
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
  // A screen smaller than 1080p's (a handheld's): no words smaller than kLeastCap's capitals, for the time of the draw
  // (the gadgets and the play screen, drawn with the same type, keep their own sizes).
  least_cap_ = s_ < 0.999f ? kLeastCap : 0;
  text_.set_least_cap(least_cap_);
  hits_.clear();
  screens_drawn_ = 0;
  upright_note_ = false;
  SDL_SetRenderDrawBlendMode(r_, SDL_BLENDMODE_BLEND);
  if (text_.ok() && screen_ask_) {
    {
      const InkLog::Mute under(ink_log());  // under the question: its words are not the page's to measure
      draw_page(st);
    }
    hits_.clear();  // the page under the question takes no clicks
    draw_screen_ask(st);
  } else if (text_.ok() && practice_ask_ && page() == Page::kPause) {
    // A replay's Take over here before the first practice start: the dialog said once, over its pause.
    {
      const InkLog::Mute under(ink_log());
      under_ = true;
      draw_page(st);
      under_ = false;
    }
    draw_practice_told(st);
  } else if (text_.ok()) {
    draw_page(st);
  }
  text_.set_least_cap(0);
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
    case Page::kMuseum: draw_museum(st); break;
    case Page::kRankStory: draw_rank(st); break;
    case Page::kPractice: draw_practice(st); break;
    case Page::kChallengeMake: draw_challenge_make(st); break;
    case Page::kChallengeEnd: draw_challenge_end(st); break;
    case Page::kBoard: draw_board(st); break;
    case Page::kBoardRun: draw_board_run(st); break;
    case Page::kShare: draw_share(st); break;
    case Page::kScreenChoice:
      if (screen_choice_in_settings())
        draw_screen_choice(st);
      else
        draw_first_run(st);
      break;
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

}  // namespace rg
