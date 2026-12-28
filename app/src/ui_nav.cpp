// The menus' navigation (ui.h): an entry chosen or changed, the keys and pad, the mouse and the wheel.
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
    case kIdEnemyBullets: set_.enemy_bullets = step3(set_.enemy_bullets, dir); break;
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
    case kIdGadgetScreen: {
      // With the game, then each screen connected but the game's own, from left to right, round; and the one
      // remembered that is not connected, while it is the choice. (The game's own screen would mean With the game.)
      const std::vector<ScreenInfo> none;
      const std::vector<ScreenInfo> &list = st_ ? st_->screens : none;
      const SDL_DisplayID game_on = st_ ? st_->screen_on : 0;
      std::vector<ScreenChoice> choices = {ScreenChoice{}};
      const int i = set_.gadget_screen.automatic ? -1 : find_screen(set_.gadget_screen, list);
      size_t at = 0;
      for (size_t k = 0; k < list.size(); ++k) {
        if (list[k].id == game_on && static_cast<int>(k) != i) continue;
        if (static_cast<int>(k) == i) at = choices.size();
        choices.push_back(choice_of(list[k], list));
      }
      if (!set_.gadget_screen.automatic && i < 0) {
        choices.push_back(set_.gadget_screen);
        at = choices.size() - 1;
      }
      const int n = static_cast<int>(choices.size());
      const size_t next = static_cast<size_t>(((static_cast<int>(at) + dir) % n + n) % n);
      if (next == at) return;
      set_.gadget_screen = choices[next];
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
    case kIdClipLength: {
      int i = 0;
      for (int k = 0; k < 3; ++k)
        if (Settings::kClipLengths[k] == set_.clip_seconds) i = k;
      set_.clip_seconds = Settings::kClipLengths[((i + dir) % 3 + 3) % 3];
      break;
    }
    case kIdClipSize: set_.clip_size = ((std::clamp(set_.clip_size, 0, 2) + dir) % 3 + 3) % 3; break;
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
    case kIdRunAhead: {
      // Off, 1 or 2 frames, as far as this computer holds them at full speed; from the next frame.
      const int most = st_ ? st_->run_ahead_most : 2;
      const int v = std::clamp(set_.run_ahead + dir, 0, std::max(0, std::min(most, 2)));
      if (v == set_.run_ahead) {
        if (dir > 0 && set_.run_ahead >= most && most < 2) {
          play(UiSound::kLocked);
          shake_t0_ = now_;
          toast(tr(most == 0 ? S::kRunAheadSlowAll : S::kRunAheadSlow));
        }
        return;
      }
      set_.run_ahead = v;
      break;
    }
    case kIdGhost: {
      // Off, my best run, and the file chosen for this game when there is one, round. Confirm picks a file.
      const std::string id = st_ && st_->game ? st_->game->id : set_.last_game;
      const auto named = set_.ghost_name.find(id);
      const bool file = named != set_.ghost_name.end() && !named->second.empty();
      const int n = file ? 3 : 2;
      int at = static_cast<int>(set_.ghost);
      if (at >= n) at = 0;
      set_.ghost = static_cast<GhostChoice>(((at + dir) % n + n) % n);
      break;
    }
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
    case kIdCollection:  // of the game at hand
      play(UiSound::kConfirm);
      shelf_ = nullptr;
      actions.push_back(Action::kMuseumOpen);
      push(Page::kMuseum);
      return;
    case kIdMore:
      play(UiSound::kConfirm);
      set_more(true);
      return;
    case kIdPractice:
      play(UiSound::kConfirm);
      practice_level_ = 0;
      practice_ask_ = false;
      actions.push_back(Action::kPracticeOpen);
      push(Page::kPractice);
      return;
    case kIdChallengeAgain: play(UiSound::kConfirm); actions.push_back(Action::kChallengeAgain); return;
    case kIdChallengeProof:
      play(UiSound::kConfirm);
      action_index = -1;  // the proof of the try just ended
      actions.push_back(Action::kChallengeCheckProof);
      return;
    case kIdChallengeBack: play(UiSound::kConfirm); actions.push_back(Action::kChallengeBack); return;
    case kIdPracticeAgain: play(UiSound::kConfirm); actions.push_back(Action::kPracticeAgain); return;
    case kIdPracticeChange: play(UiSound::kConfirm); actions.push_back(Action::kPracticeChange); return;
    case kIdTakeOverHere:
      if (!set_.practice_told) {  // a first practice start: the credit is Casual, said before it begins
        ask_practice_told();
        return;
      }
      play(UiSound::kConfirm);
      actions.push_back(Action::kPracticeTakeOverHere);
      return;
    case kIdRestartReplay:
    case kIdWatchAgain: play(UiSound::kConfirm); actions.push_back(Action::kRestartReplay); return;
    case kIdStopReplay:
    case kIdBackToReplays: play(UiSound::kConfirm); actions.push_back(Action::kStopReplay); return;
    case kIdRankOfReplay: play(UiSound::kConfirm); actions.push_back(Action::kRankOfReplayEnded); return;
    case kIdSettings:
      play(UiSound::kConfirm);
      tab_ = std::clamp(set_.settings_tab, 0, 5);
      push(Page::kSettings);
      return;
    case kIdRebind:
      play(UiSound::kConfirm);
      push(Page::kControls);
      return;
    case kIdAbout: play(UiSound::kConfirm); push(Page::kAbout); return;
    case kIdScreen:
      // The screens drawn as they stand, to choose one from; Left and Right on the row still step through them.
      if (st_ && st_->screens.size() > 1) {
        play(UiSound::kConfirm);
        push(Page::kScreenChoice);
        return;
      }
      break;
    case kIdGhost:
      // The system's picker for a ghost file; Left and Right on the row step through the choices.
      play(UiSound::kConfirm);
      actions.push_back(Action::kChooseGhost);
      return;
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
    case kIdMedia: play(UiSound::kConfirm); actions.push_back(Action::kOpenMedia); return;
    case kIdClipMark: play(UiSound::kConfirm); actions.push_back(Action::kClipMark); return;
    case kIdClipClear: play(UiSound::kBack); actions.push_back(Action::kClipClearMarks); return;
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
  if (d != Device::kMouse) set_device(d);
  key_pressed_ = key_pressed_ || d == Device::kKeyboard;
  if (screen_ask_) {  // the question over the page takes every press until it is answered
    screen_ask_nav(n);
    return;
  }
  const Page p = page();
  if (practice_ask_ && p == Page::kPause) {  // the dialog over a replay's pause takes every press
    practice_ask_nav(n);
    return;
  }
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
  if (p == Page::kMuseum) {
    museum_nav(n);
    return;
  }
  if (p == Page::kRankStory) {
    rank_nav(n);
    return;
  }
  if (p == Page::kPractice) {
    practice_nav(n);
    return;
  }
  if (p == Page::kChallengeMake) {
    make_nav(n);
    return;
  }
  if (p == Page::kScreenChoice) {
    screen_choice_nav(n);
    return;
  }
  if (p == Page::kBoard) {
    board_nav(n);
    return;
  }
  if (p == Page::kBoardRun) {
    board_run_nav(n);
    return;
  }
  if (p == Page::kShare) {
    share_nav(n);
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
        // With two or more screens the screen step begins with the page of screens, then the orientation.
        const Page screen = guide_has_screens() ? Page::kScreenChoice : Page::kOrientation;
        if (p == Page::kWelcome) push(guide_shows_set() ? Page::kRomCheck : screen);
        if (p == Page::kRomCheck) push(screen);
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
  if (page() == Page::kMuseum) {
    museum_wake();  // the mouse brings the interface over the pictures back
    device_ = Device::kMouse;
  }
  if (replay_menu_ && page() == Page::kReplays) {
    device_ = Device::kMouse;
    for (const Hit &h : hits_)
      if (h.kind == 18 && inside(h.r, x, y) && h.index != replay_menu_sel_) {
        replay_menu_sel_ = h.index;
        armed_ = Armed::kNone;
        play(UiSound::kMove);
      }
    return;
  }
  for (const Hit &h : hits_) {
    if (!inside(h.r, x, y)) continue;
    device_ = Device::kMouse;
    if (page() == Page::kMuseum) return;  // its targets answer a click, not the pointer passing over
    if (page() == Page::kBoard || page() == Page::kBoardRun || page() == Page::kShare) {
      board_mouse_move(h);
      return;
    }
    if (h.kind == 15) return;  // the strip's pictures change nothing until clicked
    if (h.kind == 16 || h.kind == 17) {  // a challenge of the list, a row of the page that makes one
      int &at = h.kind == 16 ? challenge_sel_ : make_row_;
      if (typing_ && h.kind == 17) return;
      if (at != h.index) play(UiSound::kMove);
      at = h.index;
      return;
    }
    if (h.kind >= 11 && h.kind <= 14) {  // the Practice page's rows, replays, moments and dialog buttons
      int &at = h.kind == 11 ? practice_row_ : h.kind == 12 ? practice_replay_ : h.kind == 13 ? practice_moment_
                                                                                              : practice_ask_sel_;
      if (h.kind == 12 && practice_level_ != 0) return;
      if (at != h.index) play(UiSound::kMove);
      at = h.index;
      return;
    }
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

bool Ui::target_rect(int kind, int index, SDL_FRect &r) const {
  for (const Hit &h : hits_)
    if (h.kind == kind && h.index == index) {
      r = h.r;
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
  if (practice_ask_ && page() == Page::kPause) {  // the dialog over a replay's pause: its buttons, or a right click
    if (button == SDL_BUTTON_RIGHT) {
      practice_ask_nav(Nav::kBack);
      return;
    }
    for (const Hit &h : hits_)
      if (button == SDL_BUTTON_LEFT && h.kind == 14 && inside(h.r, x, y)) {
        practice_ask_sel_ = h.index;
        practice_ask_nav(Nav::kConfirm);
        return;
      }
    return;
  }
  if (button == SDL_BUTTON_RIGHT) {
    back();
    return;
  }
  if (button != SDL_BUTTON_LEFT) return;
  if (replay_menu_ && page() == Page::kReplays) {  // a line of the list over the page, a key; beside it closes it
    for (const Hit &h : hits_) {
      if ((h.kind != 18 && h.kind != 4) || !inside(h.r, x, y)) continue;
      if (h.kind == 18) {
        replay_menu_sel_ = h.index;
        replay_menu_nav(Nav::kConfirm);
      } else {
        nav(static_cast<Nav>(h.index), Device::kMouse);
      }
      return;
    }
    replay_menu_nav(Nav::kBack);
    return;
  }
  // A control inside a row (a chevron, a slider's track, a key) before the row itself.
  std::vector<Hit> order;
  for (const Hit &h : hits_)
    if (h.kind != 0 && h.kind != 6) order.push_back(h);
  for (const Hit &h : hits_)
    if (h.kind == 0 || h.kind == 6) order.push_back(h);
  for (const Hit &h : order) {
    if (!inside(h.r, x, y)) continue;
    const Page p = page();
    if (p == Page::kMuseum && h.kind != 4) {  // its own targets (the keys along the foot as everywhere)
      museum_mouse(h.kind, h.index, x, h.r);
      return;
    }
    if (p == Page::kBoard || p == Page::kBoardRun || p == Page::kShare) {
      if (h.kind == 4)
        nav(static_cast<Nav>(h.index), Device::kMouse);
      else
        board_mouse_down(h);
      return;
    }
    if (p == Page::kChallengeMake) {
      // A row chosen (as Enter on it), a value's chevron, a key.
      switch (h.kind) {
        case 17:
          make_row_ = h.index;
          make_nav(Nav::kConfirm);
          break;
        case 2:
        case 3:
          make_row_ = h.index;
          make_nav(h.kind == 2 ? Nav::kLeft : Nav::kRight);
          break;
        case 4: nav(static_cast<Nav>(h.index), Device::kMouse); break;
        default: break;
      }
      return;
    }
    if (p == Page::kPractice) {
      // A row chosen (Start starts), a value's chevron, a replay (its moments), a moment (taken over), a tab, a key, a
      // button of the dialog.
      switch (h.kind) {
        case 16:  // a challenge: selected, and chosen when it was already
          if (challenge_sel_ == h.index) {
            challenges_nav(Nav::kConfirm);
          } else {
            challenge_sel_ = h.index;
            play(UiSound::kMove);
          }
          break;
        case 11:  // a row is chosen; the Start row (the last) starts
          practice_row_ = h.index;
          if (practice_.tab == 0 && h.index + 1 == practice_row_count()) practice_nav(Nav::kConfirm);
          break;
        case 15:  // a picture of the strip: that place, at its usual values
          if (h.index != practice_.entry) {
            practice_.entry = h.index;
            practice_.set = false;
            practice_changed = true;
            play(UiSound::kAdjust);
          }
          practice_row_ = 0;
          break;
        case 12: practice_replay_ = h.index; practice_level_ = 0; practice_nav(Nav::kConfirm); break;
        case 13: practice_moment_ = h.index; practice_nav(Nav::kConfirm); break;
        case 14: practice_ask_sel_ = h.index; practice_nav(Nav::kConfirm); break;
        case 1:
          if (h.index != practice_.tab) practice_nav(h.index > practice_.tab ? Nav::kNextTab : Nav::kPrevTab);
          break;
        case 2:
        case 3:
          practice_row_ = h.index;
          if (practice_.tab == 0 && h.index < practice_row_count()) practice_nav(h.kind == 2 ? Nav::kLeft : Nav::kRight);
          break;
        case 4: nav(static_cast<Nav>(h.index), Device::kMouse); break;
        default: break;
      }
      return;
    }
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
        else if (p == Page::kReplays)
          set_runs_tab(h.index);
        else if (p == Page::kRecords)
          set_collection_tab(h.index);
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
      case 10: choose_screen(h.index); break;  // a screen on the page of screens
      case 11: start_step(h.index); break;     // the replays page's start: a chevron
      case 12:                                 // and a mark on its line
        start_step(h.index - (start_for_ == selection(Page::kReplays) ? start_choice_ : 0));
        break;
      case 19: nav(Nav::kAlt, Device::kMouse); break;  // the Collection's games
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
  // Nothing scrolls on the page of screens, and a notch is no choice of a screen: the wheel does nothing there.
  if (page() == Page::kScreenChoice) return;
  // A field's letters are not turned by the wheel; the run panel and the share dialog have no list to scroll.
  if ((page() == Page::kBoard && board_tab_ == 2) || page() == Page::kShare) return;
  if (page() == Page::kAbout) {
    scroll_ = std::clamp(scroll_ - dy * 120 * s_, 0.0f, scroll_max_);
    return;
  }
  if (page() == Page::kMuseum && museum_room_ == 0) {  // the pictures: the wheel turns them
    if (dy > 0) nav(Nav::kLeft, Device::kMouse);
    if (dy < 0) nav(Nav::kRight, Device::kMouse);
    return;
  }
  if (dy > 0) nav(Nav::kUp, Device::kMouse);
  if (dy < 0) nav(Nav::kDown, Device::kMouse);
}

}  // namespace rg
