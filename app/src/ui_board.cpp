// The replay board's pages (ui.h): Shared runs (the lists and a code typed), a run opened over it, and the replays
// page's Share. What they show comes from the program (UiState::board, board_view.h); nothing here asks the board.
// A name is a stranger's plain text: drawn in the shipped face as it is, cut to its column, never read for anything.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <optional>
#include <string>
#include <vector>

#include "board.h"
#include "ink_log.h"
#include "replay.h"
#include "ui.h"
#include "ui_parts.h"

namespace rg {

using namespace palette;
using namespace ui_parts;

namespace {

// What the pad's letter wheel goes through: a code's alphabet; a name's printable ASCII, letters first.
const std::string kCodeSet = kBoardCodeAlphabet;
const std::string &kNameSet = kWheelLetters;

// The share dialog's entries and the run panel's.
enum : int {
  kTellYes = 10, kTellNo, kNameSend = 20, kNameCancel, kDoneOk = 30, kFailedAgain = 40, kFailedBack,
  kSharedCopy = 50, kSharedRemove, kSharedBack, kAskYes = 60, kAskNo,
  kRunWatch = 1, kRunRace, kRunSave, kRunBack, kRunAgain,
};

// Hit kinds of these pages (ui.h's Hit): a row of a list, a button, a dialog's entry, a field, a tab.
constexpr int kHitRow = 20, kHitButton = 21, kHitEntry = 22, kHitField = 23, kHitTab = 24;

// The character at the caret a step on or back in `set` (at the end: a new one, the set's first or last), as the pad
// types. False when nothing changed.
bool wheel_step(std::string &s, int caret, int dir, const std::string &set, size_t most) {
  if (caret >= static_cast<int>(s.size())) {
    if (s.size() >= most) return false;
    s.push_back(dir > 0 ? set.front() : set.back());
    return true;
  }
  const size_t at = set.find(s[static_cast<size_t>(caret)]);
  const int n = static_cast<int>(set.size());
  const int i = at == std::string::npos ? 0 : ((static_cast<int>(at) + dir) % n + n) % n;
  s[static_cast<size_t>(caret)] = set[static_cast<size_t>(i)];
  return true;
}

// "2026-12-23" as the menus show a day.
std::string day_shown(const std::string &day) { return day.empty() ? std::string() : shown_date(day + "T00:00:00"); }

// The same day without its year ("23 Dec", "12月23日"), for a column too narrow for the whole of it.
std::string day_short(const std::string &day) {
  int y = 0, mo = 0, d = 0;
  if (std::sscanf(day.c_str(), "%d-%d-%d", &y, &mo, &d) != 3 || mo < 1 || mo > 12) return day_shown(day);
  std::vector<std::string> months;
  const std::string names = tr(S::kMonths);
  for (size_t at = 0; at < names.size();) {
    size_t end = names.find(' ', at);
    if (end == std::string::npos) end = names.size();
    if (end > at) months.push_back(names.substr(at, end - at));
    at = end + 1;
  }
  const std::string month = months.size() == 12 ? months[static_cast<size_t>(mo - 1)] : std::to_string(mo);
  return format(tr(S::kSharedDayShort), {std::to_string(y), month, std::to_string(d)});
}

std::string number_or_dash(long long v) { return v < 0 ? std::string("\xE2\x80\x94") : std::to_string(v); }

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// Navigation

void Ui::set_board_tab(int t) {
  t = std::clamp(t, 0, 2);
  if (t == board_tab_) return;
  board_tab_ = t;
  board_row_ = 0;
  board_scroll_ = 0;
  sel_anim_.erase(Page::kBoard);
  page_t0_ = now_ - 0.3f;  // the page stays; its list comes in
  // The code is typed at once from the keyboard; a pad picks its letters with the wheel.
  typing_ = t == 2 && device_ != Device::kPad ? 4 : 0;
  if (t < 2) actions.push_back(Action::kBoardList);
}

void Ui::set_runs_tab(int t) {
  t = ((t % 4) + 4) % 4;
  const bool board = page() == Page::kBoard;
  if (t == (board ? board_tab_ + 1 : 0)) return;
  armed_ = Armed::kNone;
  replay_menu_ = false;
  if (t == 0) {  // the player's own: what the board was asked is let go
    typing_ = 0;
    actions.push_back(Action::kBoardLeave);
    actions.push_back(Action::kListReplays);
    stack_.back() = Page::kReplays;
    page_t0_ = now_ - 0.3f;
    return;
  }
  if (board) {
    set_board_tab(t - 1);
    return;
  }
  stack_.back() = Page::kBoard;  // the board is asked from here on, not before
  page_t0_ = now_ - 0.3f;
  board_tab_ = t - 1;
  board_row_ = 0;
  board_scroll_ = 0;
  sel_anim_.erase(Page::kBoard);
  typing_ = board_tab_ == 2 && device_ != Device::kPad ? 4 : 0;
  actions.push_back(Action::kBoardOpen);
}

void Ui::board_open_typed() {
  const std::optional<std::string> code = board_code(board_code_);
  if (!code) {
    play(UiSound::kLocked);
    shake_t0_ = now_;
    toast(board_problem_text(BoardProblem::kBadCode));
    return;
  }
  board_open_ = *code;
  typing_ = 0;
  run_sel_ = 0;
  play(UiSound::kConfirm);
  actions.push_back(Action::kBoardOpenRun);
  push(Page::kBoardRun);
}

void Ui::type_paste(const std::string &text) {
  if (page() == Page::kShare && share_step_ == ShareStep::kName) {
    for (const char c : text)
      if (c >= 0x20 && c <= 0x7e && share_name_.size() < kBoardMaxName) {
        share_name_.insert(static_cast<size_t>(std::clamp(name_caret_, 0, static_cast<int>(share_name_.size()))), 1, c);
        ++name_caret_;
      }
    play(UiSound::kAdjust);
    return;
  }
  if (page() != Page::kBoard || board_tab_ != 2) return;
  // A code, or the start of one: letters of the code alphabet in either case, spaces, dashes and line ends left out,
  // at most a code's length. Anything else is not a code, and the field keeps what it had.
  std::string got;
  bool other = false;
  for (char c : text) {
    if (c == ' ' || c == '-' || c == '\n' || c == '\r' || c == '\t') continue;
    if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    if (kCodeSet.find(c) == std::string::npos) other = true;
    got += c;
  }
  if (got.empty() || other || got.size() > kBoardCodeLength) {
    play(UiSound::kLocked);
    shake_t0_ = now_;
    toast(board_problem_text(BoardProblem::kBadCode));
    return;
  }
  board_code_ = got;
  code_caret_ = static_cast<int>(got.size());
  play(UiSound::kAdjust);
  if (board_code(board_code_)) board_open_typed();
}

void Ui::board_type_text(const std::string &utf8) {
  const bool code = typing_ == 4;
  std::string &into = code ? board_code_ : share_name_;
  int &caret = code ? code_caret_ : name_caret_;
  const size_t most = code ? kBoardCodeLength : kBoardMaxName;
  caret = std::clamp(caret, 0, static_cast<int>(into.size()));
  bool refused = false;
  for (char c : utf8) {
    const unsigned char b = static_cast<unsigned char>(c);
    if (code) {
      if (c == ' ' || c == '-') continue;  // as a code is written ("ABCD-EFGH"): left out
      if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
      if (kCodeSet.find(c) == std::string::npos) {
        refused = true;
        continue;
      }
    } else if (b < 0x20 || b > 0x7e) {
      refused = true;  // a name is plain ASCII (the board's rule): a letter it cannot take is not typed
      continue;
    }
    if (into.size() >= most) {
      refused = true;
      break;
    }
    into.insert(static_cast<size_t>(caret), 1, c);
    ++caret;
  }
  if (refused) {
    play(UiSound::kLocked);
    board_shake_t0_ = now_;
  }
}

void Ui::board_type_key(SDL_Scancode sc) {
  const bool code = typing_ == 4;
  std::string &into = code ? board_code_ : share_name_;
  int &caret = code ? code_caret_ : name_caret_;
  caret = std::clamp(caret, 0, static_cast<int>(into.size()));
  switch (sc) {
    case SDL_SCANCODE_BACKSPACE:
      if (caret == 0) {
        play(UiSound::kLocked);
        return;
      }
      into.erase(static_cast<size_t>(caret - 1), 1);
      --caret;
      return;
    case SDL_SCANCODE_RETURN:
    case SDL_SCANCODE_KP_ENTER:
      if (code)
        board_open_typed();
      else
        share_send();
      return;
    case SDL_SCANCODE_ESCAPE: back(); return;
    default: return;
  }
}

void Ui::board_nav(Nav n) {
  const BoardView *v = st_ ? &st_->board : nullptr;
  if (n == Nav::kPrevTab || n == Nav::kNextTab) {
    set_runs_tab(board_tab_ + 1 + (n == Nav::kNextTab ? 1 : -1));
    play(UiSound::kPage);
    return;
  }
  if (board_tab_ == 2) {
    // The code: typed, or a letter at a time with the pad's wheel (up and down), the caret moved (left and right), the
    // one at it taken out (X); pasted (Y, Tab); opened.
    code_caret_ = std::clamp(code_caret_, 0, static_cast<int>(board_code_.size()));
    switch (n) {
      case Nav::kUp:
      case Nav::kDown:
        if (wheel_step(board_code_, code_caret_, n == Nav::kUp ? 1 : -1, kCodeSet, kBoardCodeLength))
          play(UiSound::kAdjust, n == Nav::kUp ? 1.05f : 0.95f);
        else
          play(UiSound::kLocked);
        return;
      case Nav::kLeft:
      case Nav::kRight: {
        const int c = std::clamp(code_caret_ + (n == Nav::kRight ? 1 : -1), 0,
                                 std::min(static_cast<int>(board_code_.size()), static_cast<int>(kBoardCodeLength) - 1));
        if (c == code_caret_) {
          play(UiSound::kLocked);
          return;
        }
        code_caret_ = c;
        play(UiSound::kMove);
        return;
      }
      case Nav::kAdd:
        if (board_code_.empty()) {
          play(UiSound::kLocked);
          return;
        }
        board_code_.erase(static_cast<size_t>(std::min(code_caret_, static_cast<int>(board_code_.size()) - 1)), 1);
        code_caret_ = std::min(code_caret_, static_cast<int>(board_code_.size()));
        play(UiSound::kBack);
        return;
      case Nav::kAlt:
        play(UiSound::kConfirm);
        actions.push_back(Action::kBoardPaste);
        return;
      case Nav::kConfirm:
        if (typing_ == 0 && device_ != Device::kPad && board_code_.size() < kBoardCodeLength) {
          typing_ = 4;  // the keyboard types again
          play(UiSound::kConfirm);
          return;
        }
        board_open_typed();
        return;
      default: return;
    }
  }
  const int n_rows = v ? static_cast<int>(v->rows.size()) : 0;
  switch (n) {
    case Nav::kUp:
    case Nav::kDown: {
      if (n_rows == 0) return;
      const int i = std::clamp(board_row_ + (n == Nav::kUp ? -1 : 1), 0, n_rows - 1);
      if (n == Nav::kDown && board_row_ == n_rows - 1 && v->more && !v->asking_more) actions.push_back(Action::kBoardMore);
      if (i == board_row_) return;
      board_row_ = i;
      play(UiSound::kMove, 1.0f + 0.02f * static_cast<float>(std::min(i, 12)));
      // Near the end of what is here: the next page asked for before it is reached.
      if (i >= n_rows - 3 && v->more && !v->asking_more) actions.push_back(Action::kBoardMore);
      return;
    }
    case Nav::kAlt:
      play(UiSound::kConfirm);
      actions.push_back(Action::kBoardRefresh);
      return;
    case Nav::kConfirm:
      if (n_rows == 0) {
        // Nothing listed: a failed ask is asked again (never a dead end); while it asks, nothing to choose.
        if (v && v->ask.failed && !v->ask.asking) {
          play(UiSound::kConfirm);
          actions.push_back(Action::kBoardRefresh);
        } else {
          play(UiSound::kLocked);
        }
        return;
      }
      board_row_ = std::clamp(board_row_, 0, n_rows - 1);
      board_open_ = v->rows[static_cast<size_t>(board_row_)].code;
      run_sel_ = 0;
      play(UiSound::kConfirm);
      actions.push_back(Action::kBoardOpenRun);
      push(Page::kBoardRun);
      return;
    default: return;
  }
}

std::vector<std::pair<int, S>> Ui::run_entries() const {
  const BoardView *v = st_ ? &st_->board : nullptr;
  if (!v || !v->run_in) {
    if (v && v->run_ask.failed && !v->run_ask.asking) return {{kRunAgain, S::kSharedTryAgain}, {kRunBack, S::kBack}};
    return {{kRunBack, S::kBack}};
  }
  return {{kRunWatch, S::kWatch}, {kRunRace, S::kSharedRace}, {kRunSave, S::kSharedSave}, {kRunBack, S::kBack}};
}

void Ui::board_run_activate(int id) {
  const BoardView *v = st_ ? &st_->board : nullptr;
  switch (id) {
    case kRunWatch:
      play(UiSound::kConfirm);
      actions.push_back(Action::kBoardWatch);
      return;
    case kRunRace:
      if (v && v->race_making) {
        play(UiSound::kLocked);
        toast(tr(S::kSharedRaceMaking));
        return;
      }
      play(UiSound::kConfirm);
      actions.push_back(Action::kBoardRace);
      return;
    case kRunSave:
      if (v && v->run_saved) {
        play(UiSound::kLocked);
        toast(tr(S::kSharedSaved));
        return;
      }
      play(UiSound::kConfirm);
      actions.push_back(Action::kBoardSaveRun);
      return;
    case kRunAgain:
      play(UiSound::kConfirm);
      actions.push_back(Action::kBoardOpenRun);
      return;
    default: back(); return;
  }
}

void Ui::board_run_nav(Nav n) {
  const std::vector<std::pair<int, S>> list = run_entries();
  run_sel_ = std::clamp(run_sel_, 0, static_cast<int>(list.size()) - 1);
  switch (n) {
    case Nav::kUp:
    case Nav::kDown: {
      const int i = std::clamp(run_sel_ + (n == Nav::kUp ? -1 : 1), 0, static_cast<int>(list.size()) - 1);
      if (i != run_sel_) play(UiSound::kMove, 1.0f + 0.03f * static_cast<float>(i));
      run_sel_ = i;
      return;
    }
    case Nav::kConfirm: board_run_activate(list[static_cast<size_t>(run_sel_)].first); return;
    default: return;
  }
}

void Ui::open_share(int index) {
  const ReplayView *r = st_ && index >= 0 && index < static_cast<int>(st_->replays.size())
                            ? &st_->replays[static_cast<size_t>(index)]
                            : nullptr;
  if (!r || !r->problem.empty()) {
    play(UiSound::kLocked);
    return;
  }
  if (!r->from_board.empty()) {  // a stranger's run kept here: theirs to share, not this player's
    play(UiSound::kLocked);
    shake_t0_ = now_;
    toast(format(tr(S::kShareFromBoard), {r->from_board}));
    return;
  }
  const BoardView &v = st_->board;
  if (v.sharing && v.share_for != index) {  // one share at a time
    play(UiSound::kLocked);
    toast(tr(S::kShareSending));
    return;
  }
  share_index_ = index;
  share_sel_ = 0;
  share_t0_ = now_;
  armed_ = Armed::kNone;
  typing_ = 0;
  if (v.sharing) {
    share_step_ = ShareStep::kSending;
  } else if (!r->shared_code.empty()) {
    share_step_ = ShareStep::kShared;
  } else if (!set_.share_told) {
    share_step_ = ShareStep::kTell;  // said once: what is sent, and that anyone can see it
  } else {
    share_step_ = ShareStep::kName;
    set_share_name(set_.share_name);
    typing_ = device_ != Device::kPad ? 3 : 0;
  }
  play(UiSound::kConfirm);
  push(Page::kShare);
}

void Ui::share_answered(ShareStep step) {
  if (page() != Page::kShare) return;
  share_step_ = step;
  share_sel_ = 0;
  share_t0_ = now_;
  typing_ = step == ShareStep::kName && device_ != Device::kPad ? 3 : 0;
  if (step == ShareStep::kName) {
    name_caret_ = static_cast<int>(share_name_.size());
    board_shake_t0_ = now_;
  }
}

std::vector<std::pair<int, S>> Ui::share_entries() const {
  switch (share_step_) {
    case ShareStep::kTell: return {{kTellYes, S::kShareTellYes}, {kTellNo, S::kShareTellNo}};
    case ShareStep::kName: return {{kNameSend, S::kShareKey}, {kNameCancel, S::kCancel}};
    case ShareStep::kDone: return {{kDoneOk, S::kShareDone}};
    case ShareStep::kFailed: return {{kFailedAgain, S::kSharedTryAgain}, {kFailedBack, S::kBack}};
    case ShareStep::kShared:
      return {{kSharedCopy, S::kShareCopy}, {kSharedRemove, S::kShareRemove}, {kSharedBack, S::kBack}};
    case ShareStep::kAskRemove: return {{kAskYes, S::kShareRemoveYes}, {kAskNo, S::kShareRemoveNo}};
    default: return {};
  }
}

void Ui::share_send() {
  if (!board_name_ok(share_name_)) {
    play(UiSound::kLocked);
    board_shake_t0_ = now_;
    toast(board_problem_text(BoardProblem::kBadName));
    return;
  }
  typing_ = 0;
  share_step_ = ShareStep::kSending;
  share_t0_ = now_;
  set_.share_name = share_name_;  // offered again at the next share
  settings_changed = true;
  action_index = share_index_;
  play(UiSound::kConfirm);
  actions.push_back(Action::kShareStart);
}

void Ui::share_activate(int id) {
  const ReplayView *r = st_ && share_index_ >= 0 && share_index_ < static_cast<int>(st_->replays.size())
                            ? &st_->replays[static_cast<size_t>(share_index_)]
                            : nullptr;
  switch (id) {
    case kTellYes:
      set_.share_told = true;
      settings_changed = true;
      share_step_ = ShareStep::kName;
      share_sel_ = 0;
      share_t0_ = now_;
      set_share_name(set_.share_name);
      typing_ = device_ != Device::kPad ? 3 : 0;
      play(UiSound::kConfirm);
      return;
    case kNameSend:
    case kFailedAgain: share_send(); return;
    case kSharedCopy:
      play(UiSound::kConfirm);
      action_index = share_index_;
      actions.push_back(Action::kShareCopy);
      return;
    case kSharedRemove:
      if (!r || !r->shared_removable) {
        play(UiSound::kLocked);
        shake_t0_ = now_;
        toast(tr(S::kShareNoKey));
        return;
      }
      share_step_ = ShareStep::kAskRemove;
      share_sel_ = 1;  // Keep it first: taking a run off is a second, deliberate press
      share_t0_ = now_;
      play(UiSound::kAdjust, 0.8f);
      return;
    case kAskYes:
      share_step_ = ShareStep::kRemoving;
      share_t0_ = now_;
      action_index = share_index_;
      play(UiSound::kConfirm);
      actions.push_back(Action::kShareRemove);
      return;
    case kAskNo:
      share_step_ = ShareStep::kShared;
      share_sel_ = 0;
      play(UiSound::kBack);
      return;
    default: back(); return;  // Not now, Cancel, Done, Back
  }
}

void Ui::share_nav(Nav n) {
  const std::vector<std::pair<int, S>> list = share_entries();
  if (share_step_ == ShareStep::kName) {
    // The name: typed, or a letter at a time with the pad's wheel, as the code is.
    name_caret_ = std::clamp(name_caret_, 0, static_cast<int>(share_name_.size()));
    switch (n) {
      case Nav::kUp:
      case Nav::kDown:
        if (wheel_step(share_name_, name_caret_, n == Nav::kUp ? 1 : -1, kNameSet, kBoardMaxName))
          play(UiSound::kAdjust, n == Nav::kUp ? 1.05f : 0.95f);
        else
          play(UiSound::kLocked);
        return;
      case Nav::kLeft:
      case Nav::kRight: {
        const int c = std::clamp(name_caret_ + (n == Nav::kRight ? 1 : -1), 0,
                                 std::min(static_cast<int>(share_name_.size()), static_cast<int>(kBoardMaxName) - 1));
        if (c == name_caret_) {
          play(UiSound::kLocked);
          return;
        }
        name_caret_ = c;
        play(UiSound::kMove);
        return;
      }
      case Nav::kAdd:
        if (share_name_.empty()) {
          play(UiSound::kLocked);
          return;
        }
        share_name_.erase(static_cast<size_t>(std::min(name_caret_, static_cast<int>(share_name_.size()) - 1)), 1);
        name_caret_ = std::min(name_caret_, static_cast<int>(share_name_.size()));
        play(UiSound::kBack);
        return;
      case Nav::kAlt:
        play(UiSound::kConfirm);
        actions.push_back(Action::kBoardPaste);
        return;
      case Nav::kConfirm:
        if (share_sel_ == 1) {
          back();
          return;
        }
        share_send();
        return;
      case Nav::kPrevTab:
      case Nav::kNextTab:
        share_sel_ = 1 - share_sel_;
        play(UiSound::kMove);
        return;
      default: return;
    }
  }
  if (list.empty()) return;  // sending or removing: Back alone
  share_sel_ = std::clamp(share_sel_, 0, static_cast<int>(list.size()) - 1);
  switch (n) {
    case Nav::kUp:
    case Nav::kDown:
    case Nav::kLeft:
    case Nav::kRight: {
      const int d = n == Nav::kUp || n == Nav::kLeft ? -1 : 1;
      const int i = std::clamp(share_sel_ + d, 0, static_cast<int>(list.size()) - 1);
      if (i != share_sel_) play(UiSound::kMove);
      share_sel_ = i;
      return;
    }
    case Nav::kConfirm: share_activate(list[static_cast<size_t>(share_sel_)].first); return;
    default: return;
  }
}

void Ui::board_mouse_move(const Hit &h) {
  int *at = nullptr;
  if (h.kind == kHitRow && page() == Page::kBoard) at = &board_row_;
  if (h.kind == kHitEntry && page() == Page::kShare) at = &share_sel_;
  if (h.kind == kHitEntry && page() == Page::kBoardRun) at = &run_sel_;
  if (!at) return;
  if (*at != h.index) play(UiSound::kMove);
  *at = h.index;
}

void Ui::board_mouse_down(const Hit &h) {
  switch (h.kind) {
    case kHitTab:
      if (h.index != board_tab_ + 1) {
        set_runs_tab(h.index);
        play(UiSound::kPage);
      }
      return;
    case kHitRow:  // a row: selected, and opened when it already was
      if (board_row_ == h.index) {
        board_nav(Nav::kConfirm);
      } else {
        board_row_ = h.index;
        play(UiSound::kMove);
      }
      return;
    case kHitField:  // the code's or the name's field: typed into from the keyboard
      typing_ = page() == Page::kShare ? 3 : 4;
      if (page() == Page::kShare)
        name_caret_ = static_cast<int>(share_name_.size());
      else
        code_caret_ = static_cast<int>(board_code_.size());
      play(UiSound::kConfirm);
      return;
    case kHitButton:  // the code's Open and Paste
      if (h.index == 1) {
        board_open_typed();
      } else {
        play(UiSound::kConfirm);
        actions.push_back(Action::kBoardPaste);
      }
      return;
    case kHitEntry:
      if (page() == Page::kShare) {
        const std::vector<std::pair<int, S>> list = share_entries();
        if (h.index >= 0 && h.index < static_cast<int>(list.size())) {
          share_sel_ = h.index;
          if (share_step_ == ShareStep::kName && list[static_cast<size_t>(h.index)].first == kNameSend)
            share_send();
          else
            share_activate(list[static_cast<size_t>(h.index)].first);
        }
      } else if (page() == Page::kBoardRun) {
        const std::vector<std::pair<int, S>> list = run_entries();
        if (h.index >= 0 && h.index < static_cast<int>(list.size())) {
          run_sel_ = h.index;
          board_run_activate(list[static_cast<size_t>(h.index)].first);
        }
      }
      return;
    default: return;
  }
}

// ---------------------------------------------------------------------------------------------------------------
// Drawing

void Ui::draw_board_line(const BoardAsk &a, const std::string &empty, const SDL_FRect &r, float alpha) {
  // One quiet line in the middle of the room, and under it what can be done: never a dead end.
  const float u = s_, cy = std::round(r.y + r.h / 2 - 20 * u);
  std::string line, sub;
  SDL_FColor ink = rgb(kCream, 0.85f * alpha);
  if (a.asking) {
    line = tr(S::kSharedAsking);
  } else if (a.switched_off) {
    line = board_problem_text(BoardProblem::kSwitchedOff);
    sub = a.message;
  } else if (a.failed) {
    line = a.problem;
    sub = format("{1}  {2}", {cap(Nav::kConfirm), tr(S::kSharedTryAgain)});
  } else {
    line = empty;
    sub = tr(S::kSharedEmptyHint);
  }
  const float px = 27 * u, w = r.w - 120 * u;
  const std::vector<std::string> lines = text_.wrap(line, Weight::kBold, px, w);
  float y = cy - (static_cast<float>(lines.size()) - 1) * 19 * u;
  float widest = 0;
  for (const std::string &l : lines) widest = std::max(widest, text_.width(l, Weight::kBold, px));
  const float x0 = std::round(r.x + (r.w - widest) / 2);
  if (a.asking) {
    // A turning mark beside the words: it is under way.
    const float a0 = now_ * 4.0f, sx = x0 - 46 * u;
    stroke_arc(r_, sx, cy, 15 * u, 3.5f * u, a0, a0 + 4.4f, rgb(kGold, 0.95f * alpha));
  } else if (a.failed || a.switched_off) {
    fill_circle(r_, x0 - 30 * u, cy, 6 * u, rgb(kCrimson, alpha));
  }
  for (const std::string &l : lines) {
    text_mid(text_, l, std::round(r.x + (r.w - text_.width(l, Weight::kBold, px)) / 2), y, Weight::kBold, px, ink);
    y += 38 * u;
  }
  if (!sub.empty()) {
    // The board's own message is plain text from elsewhere: as it is, in quotes, cut to the room.
    const std::string shown = a.switched_off ? "\xE2\x80\x9C" + sub + "\xE2\x80\x9D" : sub;
    for (const std::string &l : text_.wrap(shown, Weight::kRegular, 22 * u, w)) {
      text_mid(text_, l, std::round(r.x + (r.w - text_.width(l, Weight::kRegular, 22 * u)) / 2), y + 6 * u,
               Weight::kRegular, 22 * u, rgb(kCream, 0.6f * alpha));
      y += 32 * u;
    }
  }
}

void Ui::draw_field(const std::string &text, int caret, int cells, const SDL_FRect &r, bool typing_here, float alpha) {
  const float u = s_;
  const bool pad = pad_in_use();  // the last of the pad and the keyboard pressed (a touch leaves it)
  const bool blink = std::fmod(now_ - page_t0_, 1.0f) < 0.6f;
  const float shake = now_ - board_shake_t0_ < 0.3f
                          ? std::sin((now_ - board_shake_t0_) * 60) * 7 * u * (1 - (now_ - board_shake_t0_) / 0.3f)
                          : 0;
  const SDL_FColor line = rgb(typing_here || pad ? kGold : kCream, (typing_here || pad ? 0.9f : 0.35f) * alpha);
  caret = std::clamp(caret, 0, static_cast<int>(text.size()));
  if (cells > 0) {
    // The code: a cell a letter in the game's large letters, a dash after the fourth; the caret's cell lit.
    const float gap = std::round(14 * u), dash = std::round(46 * u);
    const float cw = std::floor((r.w - gap * static_cast<float>(cells - 2) - dash) / static_cast<float>(cells));
    float x = r.x + shake;
    for (int i = 0; i < cells; ++i) {
      const SDL_FRect c{std::round(x), r.y, cw, r.h};
      const bool at = i == caret && (typing_here || pad);
      fill_rect(r_, c, rgb(kNavy, 0.95f * alpha));
      stroke_rect(r_, c, std::max(1.0f, std::round((at ? 3.0f : 1.5f) * u)), at ? rgb(kGold, alpha) : line);
      if (i < static_cast<int>(text.size())) {
        const std::string ch(1, text[static_cast<size_t>(i)]);
        int k = 4;
        while (k > 1 && type_width(ch, Face::kLarge, k, Weight::kBold, 56 * u) > cw - 16 * u) --k;
        type_mid(ch, c.x + (cw - type_width(ch, Face::kLarge, k, Weight::kBold, 56 * u)) / 2, c.y + c.h / 2, Face::kLarge,
                 k, Weight::kBold, 56 * u, SDL_FColor{1, 1, 1, alpha});
      } else if (at && blink && !pad) {
        fill_rect(r_, {std::round(c.x + cw / 2 - 2 * u), c.y + 22 * u, std::round(4 * u), c.h - 44 * u}, rgb(kGold, alpha));
      }
      if (at && pad) {  // the wheel: up and down turn the letter
        thick_line(r_, c.x + cw / 2 - 10 * u, c.y - 10 * u, c.x + cw / 2, c.y - 20 * u, 2.6f * u, rgb(kGold, alpha));
        thick_line(r_, c.x + cw / 2, c.y - 20 * u, c.x + cw / 2 + 10 * u, c.y - 10 * u, 2.6f * u, rgb(kGold, alpha));
        thick_line(r_, c.x + cw / 2 - 10 * u, c.y + c.h + 10 * u, c.x + cw / 2, c.y + c.h + 20 * u, 2.6f * u, rgb(kGold, alpha));
        thick_line(r_, c.x + cw / 2, c.y + c.h + 20 * u, c.x + cw / 2 + 10 * u, c.y + c.h + 10 * u, 2.6f * u, rgb(kGold, alpha));
      }
      x += cw + gap;
      if (i == cells / 2 - 1) {
        fill_rect(r_, {std::round(x - gap + (dash - 18 * u) / 2), std::round(r.y + r.h / 2 - 2 * u), std::round(18 * u),
                       std::round(4 * u)},
                  rgb(kCream, 0.6f * alpha));
        x += dash - gap;
      }
    }
    hits_.push_back({r, kHitField, 0});
    return;
  }
  // A name: plain text in a box, the caret a bar (typing) or the letter it is on lit (the pad's wheel).
  const SDL_FRect box{std::round(r.x + shake), r.y, r.w, r.h};
  fill_rect(r_, box, rgb(kNavy, 0.95f * alpha));
  stroke_rect(r_, box, std::max(1.0f, std::round(2 * u)), line);
  const float px = 40 * u, tx = box.x + 28 * u, cy = box.y + box.h / 2;
  const float before = text_.width(text.substr(0, static_cast<size_t>(caret)), Weight::kBold, px);
  if (pad) {
    const float cwid = caret < static_cast<int>(text.size())
                           ? text_.width(text.substr(static_cast<size_t>(caret), 1), Weight::kBold, px)
                           : 24 * u;
    fill_rect(r_, {std::round(tx + before - 3 * u), box.y + 14 * u, std::round(std::max(cwid, 16 * u) + 6 * u),
                   box.h - 28 * u},
              rgb(kTealDark, 0.95f * alpha));
    const float mx = tx + before + std::max(cwid, 16 * u) / 2;
    thick_line(r_, mx - 9 * u, box.y - 6 * u, mx, box.y - 15 * u, 2.6f * u, rgb(kGold, alpha));
    thick_line(r_, mx, box.y - 15 * u, mx + 9 * u, box.y - 6 * u, 2.6f * u, rgb(kGold, alpha));
    thick_line(r_, mx - 9 * u, box.y + box.h + 6 * u, mx, box.y + box.h + 15 * u, 2.6f * u, rgb(kGold, alpha));
    thick_line(r_, mx, box.y + box.h + 15 * u, mx + 9 * u, box.y + box.h + 6 * u, 2.6f * u, rgb(kGold, alpha));
  }
  text_mid(text_, text, tx, cy, Weight::kBold, px, SDL_FColor{1, 1, 1, alpha});
  if (typing_here && !pad && blink)
    fill_rect(r_, {std::round(tx + before + 2 * u), box.y + 18 * u, std::round(3 * u), box.h - 36 * u}, rgb(kGold, alpha));
  // How many of the twelve, at the right.
  const std::string count = std::to_string(text.size()) + " / " + std::to_string(kBoardMaxName);
  const float cwid = text_.width(count, Weight::kRegular, 20 * u);
  text_mid(text_, count, box.x + box.w - 24 * u - cwid, cy, Weight::kRegular, 20 * u, rgb(kCream, 0.5f * alpha));
  hits_.push_back({box, kHitField, 0});
}

void Ui::draw_board(const UiState &st) {
  const float u = s_, W = static_cast<float>(W_);
  draw_backdrop_headed(0.22f);
  draw_header(tr(S::kReplays), 170 * u);
  // The game it is for, small and gold at the header's right.
  if (st.game) {
    const std::string g = upper(japanese() ? st.game->title_ja : st.game->title_en);
    const float e = ease(t() / 0.5f), gw = type_width(g, Face::kSmall, 2, Weight::kBold, 19 * u);
    if (!tall_) type_mid(g, W - edge() - gw, 170 * u - 85 * u, Face::kSmall, 2, Weight::kBold, 19 * u, rgb(kGold, 0.9f * e));
  }
  draw_tabs({tr(S::kReplaysYours), tr(S::kSharedTop), tr(S::kSharedNewest), tr(S::kSharedEnterCode)}, board_tab_ + 1,
            std::round(250 * u), kHitTab);
  const float top = tall_ ? std::round(tabs_bottom_ + 32 * u) : std::round(312 * u);
  if (board_tab_ == 2)
    draw_board_code(st, top);
  else
    draw_board_list(st, top);
}

void Ui::draw_board_list(const UiState &st, float top) {
  const float u = s_, W = static_cast<float>(W_), H = static_cast<float>(H_);
  const BoardView &v = st.board;
  const float e = ease((t() - 0.05f) / 0.45f);
  const float left = edge(), pw = W - 2 * left, ph = std::round(H - (tall_ ? 170 : 150) * u - top);
  const SDL_FRect panel{left, top, pw, ph};
  fill_rect(r_, panel, rgb(kDeepNavy, 0.86f * e));
  fill_rect(r_, {left, top, std::round(6 * u), ph}, rgb(kCrimson, e));
  std::optional<InkLog::Region> in_panel;
  in_panel.emplace(ink_log(), "the shared runs' list", panel);
  // The columns, as parts of the panel's width: place, name, score, stage, continues, the day.
  struct Col {
    float x0, x1;
    int align;  // -1 left, 0 middle, 1 right
    S label;
  };
  const Col cols[] = {{0.015f, 0.075f, 1, S::kSharedColPlace},  {0.095f, 0.40f, -1, S::kSharedColName},
                      {0.42f, 0.62f, 1, S::kSharedColScore},    {0.64f, 0.72f, 0, S::kSharedColStage},
                      {0.735f, 0.865f, 0, S::kSharedColContinues}, {0.88f, 0.975f, 1, S::kSharedColDay}};
  auto cx0 = [&](const Col &c) { return std::round(left + pw * c.x0); };
  auto cx1 = [&](const Col &c) { return std::round(left + pw * c.x1); };
  // `s` in its column: set smaller where it is wide, then cut, so it never reaches the next.
  auto cell = [&](const Col &c, const std::string &s, float cy, Weight w, float px, SDL_FColor ink) {
    const float room = cx1(c) - cx0(c);
    float p = px;
    while (p > px * 0.75f && text_.width(s, w, p) > room) p -= 1 * u;
    const std::string shown = elide_end(text_, s, w, p, room);
    const float tw = text_.width(shown, w, p);
    const float x = c.align < 0 ? cx0(c) : c.align > 0 ? cx1(c) - tw : std::round((cx0(c) + cx1(c) - tw) / 2);
    text_mid(text_, shown, x, cy, w, p, ink);
  };
  const float head_y = std::round(top + 36 * u);
  // A place is a row's on Top scores alone: on Newest the order is the day shared, and the board tells no place.
  const bool places = v.list == 0;
  for (const Col &c : cols)
    if (places || c.label != S::kSharedColPlace) cell(c, tr(c.label), head_y, Weight::kBold, 19 * u, rgb(kGold, 0.9f * e));
  fill_rect(r_, {left + 24 * u, std::round(top + 62 * u), pw - 48 * u, 1}, rgb(kCream, 0.16f * e));
  const float ly = std::round(top + 70 * u), row_h = std::round(tall_ ? 70 * u : 66 * u);
  const float avail = ph - (ly - top) - 12 * u;
  const SDL_FRect room{left, ly, pw, avail};
  // Whole rows only: the list never ends on half of one.
  const float list_h = std::max(row_h, std::floor(avail / row_h) * row_h);
  const int n = static_cast<int>(v.rows.size());
  if (n == 0) {
    draw_board_line(v.ask, tr(S::kSharedEmpty), room, e);
    in_panel.reset();
    draw_keys({{cap(Nav::kAlt), tr(S::kSharedRefresh)}, {cap(Nav::kBack), tr(S::kBack)}});
    return;
  }
  const int visible = std::max(1, static_cast<int>(list_h / row_h));
  const int sel = std::clamp(board_row_, 0, n - 1);
  board_row_ = sel;
  {
    const float want = std::clamp(static_cast<float>(sel) - static_cast<float>(visible) / 2 + 0.5f, 0.0f,
                                  static_cast<float>(std::max(0, n - visible)));
    const float dt = std::clamp(now_ - last_now_, 0.0f, 0.1f);
    board_scroll_ += (std::round(want) - board_scroll_) * (1 - std::exp(-dt * 14));
  }
  float &anim = sel_anim_.try_emplace(Page::kBoard, static_cast<float>(sel)).first->second;
  {
    const float dt = std::clamp(now_ - last_now_, 0.0f, 0.1f);
    anim += (static_cast<float>(sel) - anim) * (1 - std::exp(-dt * 16));
  }
  const SDL_Rect clip{static_cast<int>(left), static_cast<int>(ly), static_cast<int>(pw), static_cast<int>(list_h)};
  SDL_SetRenderClipRect(r_, &clip);
  {
    const float by = std::round(ly + (anim - board_scroll_) * row_h);
    fill_gradient_v(r_, {left + 6 * u, by, pw - 6 * u, row_h}, rgb(kTealLight, 0.92f * e), rgb(kTealDark, 0.92f * e));
    fill_rect(r_, {left + pw - 5 * u, by, 5 * u, row_h}, rgb(kCrimson, e));
  }
  const int first = std::max(0, static_cast<int>(std::floor(board_scroll_)));
  const float px = (tall_ ? 24 : 26) * u;
  // The day column, whole or without its year for every row alike: whole only where the widest day of the list, and
  // a two-digit one of the year's last month, fit it.
  bool whole_days = true;
  {
    const float room = cx1(cols[5]) - cx0(cols[5]);
    auto fits = [&](const std::string &day) {
      return day.empty() || text_.width(day_shown(day), Weight::kRegular, px * 0.85f) <= room;
    };
    whole_days = fits("2026-12-28");
    for (int i = 0; whole_days && i < n; ++i) whole_days = fits(v.rows[static_cast<size_t>(i)].day);
  }
  for (int i = first; i < n && i <= first + visible; ++i) {
    const BoardRowView &r = v.rows[static_cast<size_t>(i)];
    const bool on = i == sel;
    const float ry = std::round(ly + (static_cast<float>(i) - board_scroll_) * row_h), cy = std::round(ry + row_h / 2);
    if (i > first) fill_rect(r_, {left + 24 * u, ry, pw - 48 * u, 1}, rgb(kCream, 0.07f));
    if (ry + row_h > ly && ry < ly + list_h) hits_.push_back({{left, std::max(ry, ly), pw, row_h}, kHitRow, i});
    const SDL_FColor ink = on ? SDL_FColor{1, 1, 1, e} : rgb(kCream, 0.9f * e);
    const SDL_FColor dim = on ? SDL_FColor{1, 1, 1, 0.8f * e} : rgb(kCream, 0.62f * e);
    // The place, in the game's letters; the first three in gold. Top scores only (above).
    if (places) {
      const std::string p = std::to_string(i + 1);
      const float tw = type_width(p, Face::kSmall, 3, Weight::kBold, 26 * u);
      type_mid(p, cx1(cols[0]) - tw, cy, Face::kSmall, 3, Weight::kBold, 26 * u,
               v.list == 0 && i < 3 && !on ? rgb(kGold, e) : ink);
    }
    cell(cols[1], r.name, cy, Weight::kBold, px, ink);
    if (r.score >= 0) {
      const std::string s = std::to_string(r.score);
      int k = 2;
      while (k > 1 && type_width(s, Face::kNumerals, k, Weight::kBold, 28 * u) > cx1(cols[2]) - cx0(cols[2])) --k;
      const float tw = type_width(s, Face::kNumerals, k, Weight::kBold, 28 * u);
      type_mid(s, cx1(cols[2]) - tw, cy, Face::kNumerals, k, Weight::kBold, 28 * u, ink);
    } else {
      cell(cols[2], tr(r.state == "failed" ? S::kSharedFailed : S::kSharedNotChecked), cy, Weight::kRegular, 18 * u, dim);
    }
    cell(cols[3], number_or_dash(r.stage), cy, Weight::kRegular, px, ink);
    cell(cols[4], number_or_dash(r.continues), cy, Weight::kRegular, px, ink);
    cell(cols[5], whole_days ? day_shown(r.day) : day_short(r.day), cy, Weight::kRegular, px * 0.85f, dim);
  }
  SDL_SetRenderClipRect(r_, nullptr);
  in_panel.reset();
  if (n > visible) {
    const float track = list_h, bar = std::max(30 * u, track * static_cast<float>(visible) / static_cast<float>(n));
    const float at = (track - bar) * board_scroll_ / static_cast<float>(n - visible);
    fill_rect(r_, {left + pw + 10 * u, ly, 3 * u, track}, rgb(kCream, 0.12f * e));
    fill_rect(r_, {left + pw + 10 * u, ly + at, 3 * u, bar}, rgb(kGold, 0.8f * e));
  }
  // More coming: a quiet line under the panel.
  if (v.asking_more || (v.ask.failed && n > 0)) {
    const std::string s = v.asking_more ? tr(S::kSharedAskingMore) : v.ask.problem;
    text_mid(text_, elide_end(text_, s, Weight::kRegular, 20 * u, pw), left, std::round(top + ph + 24 * u),
             Weight::kRegular, 20 * u, rgb(kCream, 0.6f * e));
  }
  draw_keys({{cap(Nav::kConfirm), tr(S::kSharedOpen)}, {cap(Nav::kAlt), tr(S::kSharedRefresh)},
             {cap(Nav::kBack), tr(S::kBack)}});
}

void Ui::draw_board_code(const UiState &, float top) {
  const float u = s_, W = static_cast<float>(W_);
  const float e = ease((t() - 0.05f) / 0.45f);
  const bool pad = pad_in_use();  // the last of the pad and the keyboard pressed (a touch leaves it)
  const float left = edge(), pw = std::round(std::min(1180 * u, W - 2 * left));
  const float pad_in = std::round(60 * u), fw = std::min(pw - 2 * pad_in, std::round(860 * u)), fh = std::round(116 * u);
  const std::vector<std::string> lead = text_.wrap(tr(S::kSharedCodeLead), Weight::kBold, 28 * u, pw - 2 * pad_in);
  const std::vector<std::string> hint = text_.wrap(tr(S::kSharedCodeHint), Weight::kRegular, 22 * u, pw - 2 * pad_in);
  const float bh = std::round(64 * u);
  const float ph = std::round(50 * u + static_cast<float>(lead.size()) * 40 * u + 46 * u + fh + 46 * u +
                              static_cast<float>(hint.size()) * 32 * u + 40 * u + bh + 50 * u);
  const SDL_FRect panel{left, top + (1 - e) * 20 * u, pw, ph};
  fill_rect(r_, panel, rgb(kDeepNavy, 0.88f * e));
  fill_rect(r_, {panel.x, panel.y, std::round(6 * u), ph}, rgb(kCrimson, e));
  std::optional<InkLog::Region> in_panel;
  in_panel.emplace(ink_log(), "the code's panel", panel);
  float y = panel.y + 50 * u;
  for (const std::string &l : lead) {
    text_mid(text_, l, panel.x + pad_in, y + 14 * u, Weight::kBold, 28 * u, rgb(kCream, e));
    y += 40 * u;
  }
  y += 46 * u;
  draw_field(board_code_, code_caret_, static_cast<int>(kBoardCodeLength), {panel.x + pad_in, std::round(y), fw, fh},
             typing_ == 4, e);
  y += fh + 46 * u;
  for (const std::string &l : hint) {
    text_mid(text_, l, panel.x + pad_in, y, Weight::kRegular, 22 * u, rgb(kCream, 0.66f * e));
    y += 32 * u;
  }
  y += 40 * u;
  // Open and Paste as buttons: the key and the word, as the cards' Game data button.
  float bx = panel.x + pad_in;
  const std::pair<Nav, S> buttons[] = {{Nav::kConfirm, S::kSharedOpen}, {Nav::kAlt, S::kSharedPaste}};
  for (int i = 0; i < 2; ++i) {
    const std::string key = cap(buttons[i].first), word = upper(tr(buttons[i].second));
    const float kw = type_width(key, Face::kSmall, 2, Weight::kBold, 20 * u), ww = type_width(word, Face::kSmall, 3, Weight::kBold, 24 * u);
    const SDL_FRect b{std::round(bx), std::round(y), std::round(kw + ww + 64 * u), bh};
    const bool ready = i == 1 || board_code(board_code_).has_value();
    fill_rect(r_, b, i == 0 && ready ? rgb(kTealDark, 0.95f * e) : rgb(kNavy, 0.95f * e));
    stroke_rect(r_, b, std::max(1.0f, std::round(1.5f * u)), rgb(kGold, (ready ? 0.7f : 0.3f) * e));
    type_mid(key, b.x + 22 * u, b.y + bh / 2, Face::kSmall, 2, Weight::kBold, 20 * u, rgb(kGold, e));
    type_mid(word, b.x + 42 * u + kw, b.y + bh / 2, Face::kSmall, 3, Weight::kBold, 24 * u, rgb(kCream, (ready ? 0.95f : 0.5f) * e));
    hits_.push_back({b, kHitButton, i + 1});
    bx = b.x + b.w + 24 * u;
  }
  in_panel.reset();
  std::vector<std::pair<std::string, std::string>> keys = {{cap(Nav::kConfirm), tr(S::kSharedOpen)}};
  if (pad) {
    keys.push_back({cap(Nav::kUp), tr(S::kSharedCode)});
    keys.push_back({cap(Nav::kAdd), tr(S::kDelete)});
  }
  keys.push_back({cap(Nav::kAlt), tr(S::kSharedPaste)});
  keys.push_back({cap(Nav::kBack), tr(S::kBack)});
  draw_keys(keys);
}

void Ui::draw_board_run(const UiState &st) {
  const float u = s_, W = static_cast<float>(W_), H = static_cast<float>(H_);
  draw_under(st, 0.6f);
  const BoardView &v = st.board;
  const float e = ease(t() / 0.35f);
  const std::vector<std::pair<int, S>> list = run_entries();
  run_sel_ = std::clamp(run_sel_, 0, static_cast<int>(list.size()) - 1);
  const float cw = std::round(std::min(1260 * u, W - 2 * edge())), pad = std::round(56 * u), band_h = std::round(100 * u);
  const float row_h = row_for(Face::kLarge, 2, 64 * u);
  const bool wide = !tall_ && cw > 1000 * u;
  // Wide: the run's facts at the left, the choices at the right; upright, one above the other.
  const float facts_w = wide ? std::round(cw * 0.52f) : cw - 2 * pad;
  std::vector<std::string> state_lines;
  S state_s = S::kSharedChecked;
  if (v.run_in) {
    state_s = v.run.state == "failed" ? S::kSharedFailed : v.run.state == "waiting" ? S::kSharedNotChecked : S::kSharedChecked;
    state_lines = text_.wrap(tr(state_s), Weight::kRegular, 22 * u, facts_w - 50 * u);
    if (v.run.state == "checked" && !v.run.listed)
      for (const std::string &l : text_.wrap(tr(S::kSharedUnlisted), Weight::kRegular, 22 * u, facts_w - 50 * u))
        state_lines.push_back(l);
  }
  const float facts_h = v.run_in ? std::round(2 * 112 * u + 20 * u + static_cast<float>(state_lines.size()) * 32 * u) : 150 * u;
  const float rows_h = row_h * static_cast<float>(list.size()) + 60 * u;
  const float ch = std::round(band_h + 40 * u + (wide ? std::max(facts_h, rows_h) : facts_h + 30 * u + rows_h) + 40 * u);
  const SDL_FRect box{std::round((W - cw) / 2), std::round((H - ch) / 2 + (1 - e) * 24 * u), cw, ch};
  fill_rect(r_, {box.x + 10 * u, box.y + 24 * u, cw, ch}, rgb(0x000000, 0.4f * e));
  fill_rect(r_, box, rgb(kDeepNavy, 0.97f * e));
  stroke_rect(r_, box, std::max(1.0f, std::round(1.5f * u)), rgb(kCream, 0.16f * e));
  fill_gradient_v(r_, {box.x, box.y, cw * e, band_h}, rgb(kTealLight, 0.95f * e), rgb(kTealDark, 0.95f * e));
  fill_rect(r_, {box.x, box.y, std::round(6 * u), band_h}, rgb(kCrimson, e));
  std::optional<InkLog::Region> in_box;
  in_box.emplace(ink_log(), "the run's panel", box);
  // On the band: the player's name as they wrote it (plain text), and the code at the right.
  const std::string code = board_code_shown(v.run_in ? v.run.code : board_open_);
  const float code_w = type_width(code, Face::kSmall, 3, Weight::kBold, 26 * u);
  type_mid(code, box.x + cw - pad - code_w, box.y + band_h / 2, Face::kSmall, 3, Weight::kBold, 26 * u, rgb(kCream, 0.9f * e));
  if (v.run_in) {
    const float room = cw - 2 * pad - code_w - 40 * u;
    const std::string name = elide_end(text_, v.run.name, Weight::kBold, 44 * u, room);
    text_mid(text_, name, box.x + pad, box.y + band_h / 2, Weight::kBold, 44 * u, SDL_FColor{1, 1, 1, e});
  }
  const float y0 = box.y + band_h + 40 * u;
  if (!v.run_in) {
    // Being fetched, or why not.
    BoardAsk a = v.run_ask;
    const SDL_FRect r{box.x, y0, cw, facts_h};
    if (!a.asking && !a.failed) a.asking = true;
    if (a.asking) {
      const std::string s = format(tr(S::kSharedOpening), {code});
      const float a0 = now_ * 4.0f;
      stroke_arc(r_, box.x + pad + 15 * u, r.y + 50 * u, 15 * u, 3.5f * u, a0, a0 + 4.4f, rgb(kGold, 0.95f * e));
      text_mid(text_, s, box.x + pad + 50 * u, r.y + 50 * u, Weight::kBold, 27 * u, rgb(kCream, 0.9f * e));
    } else {
      fill_circle(r_, box.x + pad + 8 * u, r.y + 50 * u, 6 * u, rgb(kCrimson, e));
      float yy = r.y + 50 * u;
      for (const std::string &l : text_.wrap(a.switched_off && !a.message.empty() ? a.problem + " \xE2\x80\x9C" + a.message + "\xE2\x80\x9D"
                                                                                : a.problem,
                                             Weight::kBold, 26 * u, cw - 2 * pad - 30 * u)) {
        text_mid(text_, l, box.x + pad + 30 * u, yy, Weight::kBold, 26 * u, rgb(kCream, 0.9f * e));
        yy += 36 * u;
      }
    }
  } else {
    // The facts: score, stage and continues, the length and the day; then whether the board has checked it.
    const float fx = box.x + pad;
    struct Fact {
      S label;
      std::string value;
      Face face;
    };
    const Fact facts[] = {{S::kSharedColScore, number_or_dash(v.run.score), Face::kNumerals},
                          {S::kSharedColStage, number_or_dash(v.run.stage), Face::kSmall},
                          {S::kSharedColContinues, number_or_dash(v.run.continues), Face::kSmall},
                          {S::kReplayLength, v.run_length, Face::kSmall},
                          {S::kSharedColDay, day_shown(v.run.day), Face::kSmall}};
    const float colw = std::floor(facts_w / 3);
    for (int i = 0; i < 5; ++i) {
      const float x = fx + colw * static_cast<float>(i % 3), y = y0 + 112 * u * static_cast<float>(i / 3);
      // The day, last on its line, has the empty column after it too.
      const float room = (i == 4 ? 2 * colw : colw) - 24 * u;
      type_mid(tr(facts[i].label), x, y + 12 * u, Face::kSmall, 2, Weight::kBold, 18 * u, rgb(kGold, 0.95f * e));
      int k = facts[i].face == Face::kNumerals ? 2 : 3;
      while (k > 1 && type_width(facts[i].value, facts[i].face, k, Weight::kBold, 28 * u) > room) --k;
      if (type_width(facts[i].value, facts[i].face, k, Weight::kBold, 28 * u) > room)
        text_mid(text_, elide_end(text_, facts[i].value, Weight::kBold, 24 * u, room), x, y + 56 * u, Weight::kBold,
                 24 * u, rgb(kCream, e));
      else
        type_mid(facts[i].value, x, y + 56 * u, facts[i].face, k, Weight::kBold, 28 * u,
                 facts[i].face == Face::kNumerals ? SDL_FColor{1, 1, 1, e} : rgb(kCream, e));
    }
    float sy = y0 + 2 * 112 * u + 20 * u;
    const float ix = fx + 6 * u;
    if (state_s == S::kSharedChecked)
      check_mark(r_, ix - 4 * u, sy, u, rgb(kGold, e));
    else if (state_s == S::kSharedFailed)
      cross_mark(r_, ix - 6 * u, sy, u, rgb(0xe0566e, e));
    else
      stroke_arc(r_, ix + 4 * u, sy, 9 * u, 2.5f * u, 0, 6.2831853f, rgb(kGold, 0.9f * e));
    for (const std::string &l : state_lines) {
      text_mid(text_, l, fx + 40 * u, sy, Weight::kRegular, 22 * u, rgb(kCream, 0.85f * e));
      sy += 32 * u;
    }
  }
  // The choices, the selected one on the band; under them a ghost being made, or why it cannot be.
  const float lx = wide ? box.x + facts_w + 2 * pad : box.x + pad - 28 * u;
  const float lw = wide ? box.x + cw - lx - pad + 28 * u : cw - 2 * pad + 28 * u;
  const float ly = wide ? y0 - 6 * u : y0 + facts_h + 30 * u;
  {
    float &anim = sel_anim_.try_emplace(Page::kBoardRun, static_cast<float>(run_sel_)).first->second;
    const float dt = std::clamp(now_ - last_now_, 0.0f, 0.1f);
    anim += (static_cast<float>(run_sel_) - anim) * (1 - std::exp(-dt * 16));
    if (std::abs(anim - static_cast<float>(run_sel_)) > 1.5f) anim = static_cast<float>(run_sel_);
    const float by = std::round(ly + anim * row_h);
    fill_gradient_v(r_, {lx, by + 5 * u, lw, row_h - 10 * u}, rgb(kTealLight, 0.95f * e), rgb(kTealDark, 0.95f * e));
    fill_rect(r_, {lx + lw - 4 * u, by + 5 * u, 4 * u, row_h - 10 * u}, rgb(kCrimson, e));
    std::vector<std::string> labels;
    for (const auto &[id, label] : list) labels.push_back(tr(label));
    const int k = fit_scale(labels, Face::kLarge, 2, lw - 60 * u);
    for (size_t i = 0; i < list.size(); ++i) {
      const bool on = static_cast<int>(i) == run_sel_;
      const float cy = std::round(ly + row_h * (static_cast<float>(i) + 0.5f));
      const bool dimmed = (list[i].first == kRunRace && v.race_making) || (list[i].first == kRunSave && v.run_saved);
      type_mid(tr(list[i].second), lx + 28 * u + (on ? 8 * u : 0), cy, Face::kLarge, k, on ? Weight::kBold : Weight::kRegular,
               30 * u, on ? SDL_FColor{1, 1, 1, (dimmed ? 0.6f : 1.0f) * e} : rgb(kCream, (dimmed ? 0.4f : 0.74f) * e));
      if (list[i].first == kRunSave && v.run_saved)
        check_mark(r_, lx + lw - 50 * u, cy, u, rgb(kGold, e));
      hits_.push_back({{lx, ly + row_h * static_cast<float>(i), lw, row_h}, kHitEntry, static_cast<int>(i)});
    }
    const float ny = std::round(ly + row_h * static_cast<float>(list.size()) + 26 * u);
    if (v.race_making) {
      const float a0 = now_ * 4.0f;
      stroke_arc(r_, lx + 40 * u, ny, 11 * u, 3 * u, a0, a0 + 4.4f, rgb(kGold, 0.95f * e));
      text_mid(text_, tr(S::kSharedRaceMaking), lx + 64 * u, ny, Weight::kRegular, 21 * u, rgb(kCream, 0.8f * e));
    } else if (!v.race_problem.empty()) {
      text_mid(text_, elide_end(text_, format(tr(S::kSharedRaceProblem), {v.race_problem}), Weight::kRegular, 21 * u, lw - 40 * u),
               lx + 28 * u, ny, Weight::kRegular, 21 * u, rgb(kPaleRose, 0.9f * e));
    }
  }
  in_box.reset();
  draw_keys({{cap(Nav::kConfirm), tr(S::kSelect)}, {cap(Nav::kBack), tr(S::kBack)}});
}

void Ui::draw_share(const UiState &st) {
  const float u = s_, W = static_cast<float>(W_), H = static_cast<float>(H_);
  draw_under(st, 0.62f);
  const BoardView &v = st.board;
  const ReplayView *rv = share_index_ >= 0 && share_index_ < static_cast<int>(st.replays.size())
                             ? &st.replays[static_cast<size_t>(share_index_)]
                             : nullptr;
  // The step follows the program's answers: a share sent and answered, a removal done or refused.
  if (share_step_ == ShareStep::kSending && !v.sharing && v.share_for == share_index_) {
    if (v.shared_now)
      share_answered(ShareStep::kDone);
    else if (v.share_name_refused)
      share_answered(ShareStep::kName);
    else if (v.share_failed)
      share_answered(ShareStep::kFailed);
  }
  if (share_step_ == ShareStep::kRemoving && !v.removing && !v.remove_problem.empty()) share_answered(ShareStep::kShared);
  const float e = ease((now_ - share_t0_) / 0.35f) * ease(t() / 0.3f);
  const float cw = std::round(std::min(1100 * u, W - 2 * edge())), pad = std::round(60 * u), band_h = std::round(96 * u);
  const float tw = cw - 2 * pad;
  // The dialog's blocks, each measured, then drawn in order.
  enum class B { kPara, kStrong, kLabel, kBullet, kNote, kField, kCode, kSpin, kGap };
  struct Block {
    B kind;
    std::string text;
    std::vector<std::string> lines;
    float h = 0;
  };
  std::vector<Block> blocks;
  auto add = [&](B kind, const std::string &text) {
    Block b{kind, text, {}, 0};
    switch (kind) {
      case B::kPara:
        b.lines = text_.wrap(text, Weight::kRegular, 24 * u, tw);
        b.h = static_cast<float>(b.lines.size()) * 36 * u + 14 * u;
        break;
      case B::kStrong:
        b.lines = text_.wrap(text, Weight::kBold, 26 * u, tw);
        b.h = static_cast<float>(b.lines.size()) * 38 * u + 14 * u;
        break;
      case B::kLabel: b.h = 44 * u; break;
      case B::kBullet:
        b.lines = text_.wrap(text, Weight::kRegular, 23 * u, tw - 34 * u);
        b.h = static_cast<float>(b.lines.size()) * 33 * u + 10 * u;
        break;
      case B::kNote:
        b.lines = text_.wrap(text, Weight::kRegular, 22 * u, tw - 50 * u);
        b.h = static_cast<float>(b.lines.size()) * 32 * u + 40 * u;
        break;
      case B::kField: b.h = 96 * u + 56 * u; break;  // the pad's wheel marks above and below it
      case B::kCode: b.h = 150 * u; break;
      case B::kSpin: b.h = 70 * u; break;
      case B::kGap: b.h = 16 * u; break;
    }
    blocks.push_back(std::move(b));
  };
  const std::string unranked = rv && !rv->unranked.empty() ? format(tr(S::kShareUnranked), {rv->unranked}) : std::string();
  const std::string code = board_code_shown(share_step_ == ShareStep::kDone ? v.share_code : rv ? rv->shared_code : "");
  std::string title;
  switch (share_step_) {
    case ShareStep::kTell:
      title = tr(S::kShareTellTitle);
      add(B::kStrong, tr(S::kShareTellLead));
      add(B::kLabel, tr(S::kShareTellWhat));
      add(B::kBullet, tr(S::kShareTellPresses));
      add(B::kBullet, tr(S::kShareTellBoard));
      add(B::kBullet, tr(S::kShareTellScore));
      add(B::kBullet, tr(S::kShareTellName));
      add(B::kGap, "");
      add(B::kPara, tr(S::kShareTellNothingElse));
      if (!unranked.empty()) add(B::kNote, unranked);
      break;
    case ShareStep::kName:
      title = tr(S::kShareNameTitle);
      add(B::kField, "");
      add(B::kPara, v.share_name_refused && v.share_for == share_index_ ? v.share_problem : tr(S::kShareNameRule));
      add(B::kPara, tr(pad_in_use() ? S::kShareNamePad : S::kShareNameKeys));
      if (!unranked.empty()) add(B::kNote, unranked);
      break;
    case ShareStep::kSending:
      title = tr(S::kShareSending);
      add(B::kSpin, "");
      add(B::kPara, tr(S::kShareSendingNote));
      break;
    case ShareStep::kDone:
      title = tr(S::kShareDoneTitle);
      add(B::kCode, code);
      add(B::kStrong, tr(S::kShareCopied));
      add(B::kPara, tr(S::kShareDoneNote));
      break;
    case ShareStep::kFailed:
      title = tr(S::kShareFailedTitle);
      add(B::kStrong, v.share_problem);
      break;
    case ShareStep::kShared:
      title = tr(S::kShareSharedTitle);
      add(B::kCode, code);
      if (rv) add(B::kPara, format(tr(S::kShareSharedAs), {rv->shared_name, rv->shared_day}));
      if (rv && !rv->shared_removable) add(B::kPara, tr(S::kShareNoKey));
      if (!v.remove_problem.empty()) add(B::kNote, v.remove_problem);
      break;
    case ShareStep::kAskRemove:
      title = tr(S::kShareRemove);
      add(B::kCode, code);
      add(B::kStrong, tr(S::kShareRemoveAsk));
      break;
    case ShareStep::kRemoving:
      title = tr(S::kShareRemoving);
      add(B::kCode, code);
      add(B::kSpin, "");
      break;
  }
  const std::vector<std::pair<int, S>> list = share_entries();
  share_sel_ = list.empty() ? 0 : std::clamp(share_sel_, 0, static_cast<int>(list.size()) - 1);
  const float row_h = row_for(Face::kLarge, 2, 62 * u);
  float content = 0;
  for (const Block &b : blocks) content += b.h;
  const float ch = std::round(band_h + 36 * u + content + (list.empty() ? 0 : 20 * u + row_h * static_cast<float>(list.size())) + 36 * u);
  const SDL_FRect box{std::round((W - cw) / 2), std::round(std::max(20 * u, (H - ch) / 2) + (1 - e) * 24 * u), cw, ch};
  fill_rect(r_, {box.x + 10 * u, box.y + 24 * u, cw, ch}, rgb(0x000000, 0.4f * e));
  fill_rect(r_, box, rgb(kDeepNavy, 0.97f * e));
  stroke_rect(r_, box, std::max(1.0f, std::round(1.5f * u)), rgb(kCream, 0.16f * e));
  fill_gradient_v(r_, {box.x, box.y, cw * e, band_h}, rgb(kTealLight, 0.95f * e), rgb(kTealDark, 0.95f * e));
  fill_rect(r_, {box.x, box.y, std::round(6 * u), band_h}, rgb(kCrimson, e));
  std::optional<InkLog::Region> in_box;
  in_box.emplace(ink_log(), "the share dialog", box);
  {
    const int k = fit_scale({title}, Face::kLarge, 3, tw);
    type_mid(title, box.x + pad - (1 - e) * 20 * u, box.y + band_h / 2, Face::kLarge, k, Weight::kDisplay, 44 * u,
             rgb(kCream, e));
  }
  float y = box.y + band_h + 36 * u;
  for (const Block &b : blocks) {
    switch (b.kind) {
      case B::kPara: {
        float ly = y + 16 * u;
        for (const std::string &l : b.lines) {
          text_mid(text_, l, box.x + pad, ly, Weight::kRegular, 24 * u, rgb(kCream, 0.82f * e));
          ly += 36 * u;
        }
        break;
      }
      case B::kStrong: {
        float ly = y + 17 * u;
        for (const std::string &l : b.lines) {
          text_mid(text_, l, box.x + pad, ly, Weight::kBold, 26 * u, rgb(kCream, e));
          ly += 38 * u;
        }
        break;
      }
      case B::kLabel: {
        const float cy = std::round(y + 24 * u);
        fill_rect(r_, {box.x + pad, cy - 1 * u, 26 * u, std::max(1.0f, std::round(2 * u))}, rgb(kGold, e));
        type_mid(b.text, box.x + pad + 40 * u, cy, Face::kSmall, 2, Weight::kBold, 19 * u, rgb(kGold, e));
        break;
      }
      case B::kBullet: {
        float ly = y + 15 * u;
        fill_rect(r_, {std::round(box.x + pad + 4 * u), std::round(ly - 4 * u), std::round(8 * u), std::round(8 * u)},
                  rgb(kGold, 0.9f * e));
        for (const std::string &l : b.lines) {
          text_mid(text_, l, box.x + pad + 34 * u, ly, Weight::kRegular, 23 * u, rgb(kCream, 0.88f * e));
          ly += 33 * u;
        }
        break;
      }
      case B::kNote: {
        // A thing to know before it is sent: on a panel of its own with a crimson edge.
        const SDL_FRect nb{box.x + pad, y + 10 * u, tw, b.h - 20 * u};
        fill_rect(r_, nb, rgb(kNavy, 0.95f * e));
        fill_rect(r_, {nb.x, nb.y, std::round(5 * u), nb.h}, rgb(kCrimson, e));
        float ly = nb.y + 26 * u;
        for (const std::string &l : b.lines) {
          text_mid(text_, l, nb.x + 30 * u, ly, Weight::kRegular, 22 * u, rgb(kCream, 0.9f * e));
          ly += 32 * u;
        }
        break;
      }
      case B::kField:
        draw_field(share_name_, name_caret_, 0, {box.x + pad, std::round(y + 20 * u), tw, std::round(96 * u)}, typing_ == 3, e);
        break;
      case B::kCode: {
        // The code, large, in the game's own letters.
        int k = 6;
        while (k > 2 && type_width(b.text, Face::kLarge, k, Weight::kDisplay, 90 * u) > tw) --k;
        type_mid(b.text, box.x + pad, std::round(y + 70 * u), Face::kLarge, k, Weight::kDisplay, 90 * u, SDL_FColor{1, 1, 1, e});
        break;
      }
      case B::kSpin: {
        const float a0 = now_ * 4.0f, cy = std::round(y + 34 * u);
        stroke_arc(r_, box.x + pad + 26 * u, cy, 24 * u, 4.5f * u, a0, a0 + 4.4f, rgb(kGold, 0.95f * e));
        stroke_arc(r_, box.x + pad + 26 * u, cy, 14 * u, 3 * u, -a0 * 0.7f, -a0 * 0.7f + 2.6f, rgb(kCream, 0.5f * e));
        break;
      }
      case B::kGap: break;
    }
    y += b.h;
  }
  if (!list.empty()) {
    y += 20 * u;
    std::vector<std::string> labels;
    for (const auto &[id, label] : list) labels.push_back(tr(label));
    const float lx = box.x + 6 * u, lw = cw - 6 * u;
    float &anim = sel_anim_.try_emplace(Page::kShare, static_cast<float>(share_sel_)).first->second;
    const float dt = std::clamp(now_ - last_now_, 0.0f, 0.1f);
    anim += (static_cast<float>(share_sel_) - anim) * (1 - std::exp(-dt * 16));
    if (std::abs(anim - static_cast<float>(share_sel_)) > 1.5f) anim = static_cast<float>(share_sel_);
    fill_gradient_v(r_, {lx, std::round(y + anim * row_h), lw, row_h}, rgb(kTealLight, 0.95f * e), rgb(kTealDark, 0.95f * e));
    const int k = fit_scale(labels, Face::kLarge, 2, tw);
    for (size_t i = 0; i < list.size(); ++i) {
      const bool on = static_cast<int>(i) == share_sel_;
      const bool locked = list[i].first == kSharedRemove && rv && !rv->shared_removable;
      const float cy = std::round(y + row_h * (static_cast<float>(i) + 0.5f));
      const float end = type_mid(tr(list[i].second), box.x + pad + (on ? 10 * u : 0), cy, Face::kLarge, k,
                                 on ? Weight::kBold : Weight::kRegular, 32 * u,
                                 on ? SDL_FColor{1, 1, 1, (locked ? 0.55f : 1.0f) * e} : rgb(kCream, (locked ? 0.36f : 0.75f) * e));
      if (locked) padlock(r_, end + 16 * u, cy - 5 * u, u, rgb(kCream, 0.42f * e));
      hits_.push_back({{box.x, y + row_h * static_cast<float>(i), cw, row_h}, kHitEntry, static_cast<int>(i)});
    }
  }
  in_box.reset();
  std::vector<std::pair<std::string, std::string>> keys;
  if (share_step_ == ShareStep::kName) {
    keys.push_back({cap(Nav::kConfirm), tr(S::kShareKey)});
    if (pad_in_use()) keys.push_back({cap(Nav::kAdd), tr(S::kDelete)});
    keys.push_back({cap(Nav::kBack), tr(S::kCancel)});
  } else if (list.empty()) {
    keys.push_back({cap(Nav::kBack), tr(S::kBack)});
  } else {
    keys.push_back({cap(Nav::kConfirm), tr(S::kSelect)});
    keys.push_back({cap(Nav::kBack), tr(S::kBack)});
  }
  draw_keys(keys);
}

}  // namespace rg
