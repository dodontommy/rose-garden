// The replay board on the screen (app.h; board.h for the requests, ui_board.cpp for the pages): the Shared runs page's
// lists and the run opened from them or by its code, watched, raced or kept; the replays page's Share and Remove. The
// Board is made when the page opens or a share is asked for, never before: nothing is asked of the network until then.
// Every request is a job of its own taken once a loop (board_tick); leaving a page drops its jobs, which cancels them
// without waiting. Under the self-test the Board asks the group's stand-in (SelfTest::board_transport), never the
// network, and the clipboard is a string of the self-test's.
#include <algorithm>
#include <fstream>

#include "app.h"
#include "app_parts.h"
#include "replay_check.h"
#include "selftest_state.h"
#include "utf8.h"

namespace rg {

using namespace app_parts;

namespace {

BoardAsk failed_ask(const BoardResult &r) {
  BoardAsk a;
  a.failed = true;
  a.switched_off = r.problem == BoardProblem::kSwitchedOff;
  a.problem = board_problem_text(r.problem);
  a.message = r.message;
  return a;
}

BoardRowView row_of(const BoardRun &r) {
  BoardRowView v;
  v.code = r.code;
  v.name = r.name;
  v.state = r.state;
  v.listed = r.listed;
  v.score = r.score ? *r.score : -1;
  v.stage = r.stage ? *r.stage : -1;
  v.continues = r.continues ? *r.continues : -1;
  v.frames = r.frames ? *r.frames : 0;
  v.day = r.shared;
  return v;
}

}  // namespace

Board &App::board() {
  if (!board_) {
    if (selftest_mode()) {
      // Never the network under the self-test: the group's stand-in, or an answer of offline for any other start.
      http::Transport t = st_ && st_->board_transport ? st_->board_transport : [](const http::Request &) {
        http::Response r;
        r.outcome = http::Response::Outcome::kOffline;
        return r;
      };
      board_ = std::make_unique<Board>(std::move(t), std::nullopt, false);
    } else {
      board_ = std::make_unique<Board>();
    }
  }
  return *board_;
}

void App::board_read_shared() {
  shared_runs_.clear();
  if (!game_) return;
  std::string problem;
  shared_runs_ = load_shared_runs(opt_.data, game_id(), problem);
  if (!problem.empty()) warn("the runs shared from here cannot be read: " + problem);
}

void App::board_ask_list(bool more) {
  if (!game_) return;
  const BoardList which = board_view_.list == 1 ? BoardList::kNew : BoardList::kTop;
  if (more) {
    if (board_more_job_.active() || board_list_job_.active() || !board_view_.more) return;
    board_more_job_ = board().list(game_id(), which, board_page_ + 1);
    board_view_.asking_more = true;
    return;
  }
  board_more_job_ = BoardJob{};  // a page still coming of the list before is let go
  board_page_ = 0;
  board_view_.rows.clear();
  board_view_.more = false;
  board_view_.asking_more = false;
  board_view_.ask = BoardAsk{};
  board_view_.ask.asking = true;
  board_list_job_ = board().list(game_id(), which, 0);
}

void App::board_copy(const std::string &code) {
  const std::string shown = board_code_shown(code);
  if (selftest_mode()) {  // never the system's clipboard under the self-test: a person is using this computer
    if (st_) st_->clipboard = shown;
    return;
  }
  if (!SDL_SetClipboardText(shown.c_str())) warn(std::string("cannot copy the code: ") + SDL_GetError());
}

void App::board_paste() {
  std::string text;
  if (selftest_mode()) {
    if (st_) text = st_->clipboard;
  } else if (char *c = SDL_GetClipboardText()) {
    text = c;
    SDL_free(c);
  }
  if (text.size() > 256) text.resize(256);  // a code or a name: what is longer is not one
  ui_->type_paste(text);
}

void App::board_replay_view(const ReplayEntry &e, ReplayView &v) const {
  if (const auto k = kept_runs_.find(e.file); k != kept_runs_.end()) {
    v.from_board = k->second;
    return;
  }
  const std::string name = path_to_utf8(e.file.filename());
  for (const SharedRun &s : shared_runs_)
    if (s.replay == name) {
      v.shared_code = s.code;
      v.shared_name = s.name;
      v.shared_day = shown_date(s.shared);
      v.shared_removable = !s.delete_key.empty();
      break;
    }
  // Why the board would not list it (it can still be opened by its code): said before it is sent.
  if (!e.problem.empty() || !game_) return;
  if (e.head.casual && e.head.practice.empty())
    v.unranked = tr(S::kShareWhyCasual);
  else if (!e.head.practice.empty())
    v.unranked = tr(S::kShareWhyPractice);
  else if (!factory_settings(e.head.game, e.head.eeprom))
    v.unranked = tr(S::kShareWhySettings);
}

void App::forget_kept_run(const std::filesystem::path &replay) {
  if (!kept_runs_.count(replay)) return;
  std::filesystem::path side = replay;
  side.replace_extension(".json");
  std::error_code ec;
  std::filesystem::remove(side, ec);
}

void App::board_action(Action a) {
  switch (a) {
    case Action::kBoardOpen:
      // The page opened: the list of its tab asked for now (the code's tab asks nothing until a code is given).
      board_view_ = BoardView{};
      board_view_.list = ui_->board_list();
      if (ui_->board_tab() < 2) board_ask_list(false);
      break;
    case Action::kBoardLeave:
      // Let go at once: a dropped job is cancelled and finishes on its own thread, never waited for.
      board_list_job_ = BoardJob{};
      board_more_job_ = BoardJob{};
      board_run_job_ = BoardJob{};
      board_view_.ask = BoardAsk{};
      board_view_.asking_more = false;
      board_race_job_.reset();  // as kBoardRunClose
      board_view_.race_making = false;
      break;
    case Action::kBoardList:
    case Action::kBoardRefresh:
      board_list_job_ = BoardJob{};
      board_view_.list = ui_->board_list();
      board_ask_list(false);
      break;
    case Action::kBoardMore: board_ask_list(true); break;
    case Action::kBoardOpenRun:
      board_view_.run_in = false;
      board_view_.run = BoardRowView{};
      board_view_.run_ask = BoardAsk{};
      board_view_.run_ask.asking = true;
      board_view_.run_saved = false;
      board_view_.race_problem.clear();
      board_run_job_ = board().open(ui_->board_open_code());
      break;
    case Action::kBoardRunClose:
      board_run_job_ = BoardJob{};
      board_view_.run_in = false;
      board_view_.run_ask = BoardAsk{};
      // A ghost being made for the run left goes with its panel: it stops within a frame and writes nothing (GhostJob),
      // so it never races later from another run's panel nor lands beside the next run opened.
      board_race_job_.reset();
      board_view_.race_making = false;
      board_view_.race_problem.clear();
      break;
    case Action::kBoardWatch:
      if (!board_view_.run_in || board_run_file_.empty()) break;
      if (watch_replay(board_run_file_)) board_watching_ = true;
      break;
    case Action::kBoardRace:
      if (!board_view_.run_in || board_run_file_.empty() || !machine_ || board_race_job_) break;
      board_view_.race_problem.clear();
      board_race_job_ = std::make_unique<GhostJob>();
      board_race_name_ = board_run_.name;
      if (!board_race_job_->start(machine_->roms(), board_run_file_)) {
        board_view_.race_problem = board_race_job_->problem();
        board_race_job_.reset();
        audio_.ui(UiSound::kLocked);
        break;
      }
      board_view_.race_making = true;
      break;
    case Action::kBoardSaveRun: {
      if (!board_view_.run_in || board_view_.run_saved) break;
      std::filesystem::path written;
      if (const std::string e = keep_fetched_run(opt_.data, board_run_, written); !e.empty()) {
        warn("a shared run cannot be kept: " + e);
        ui_->toast(e);
        audio_.ui(UiSound::kLocked);
        break;
      }
      board_view_.run_saved = true;
      ui_->toast(tr(S::kSharedSaved));
      break;
    }
    case Action::kShareStart: {
      const int i = ui_->action_index;
      if (!game_ || i < 0 || i >= static_cast<int>(replays_.size()) || board_share_job_.active()) break;
      Replay r;
      if (const std::string e = load_replay(replays_[static_cast<size_t>(i)].file, r); !e.empty()) {
        board_view_.share_for = i;
        board_view_.share_failed = true;
        board_view_.share_problem = fmt_one(tr(S::kReplayReadFailed), e);
        break;
      }
      board_share_file_ = replays_[static_cast<size_t>(i)].file;
      board_share_name_ = ui_->share_name();
      board_view_.share_for = i;
      board_view_.sharing = true;
      board_view_.shared_now = board_view_.share_failed = board_view_.share_name_refused = false;
      board_view_.share_code.clear();
      board_view_.share_problem.clear();
      board_share_job_ = board().share(game_id(), board_share_name_, r);
      runlog::line("a replay is being shared on the replay board");
      break;
    }
    case Action::kShareRemove: {
      const int i = ui_->action_index;
      if (!game_ || i < 0 || i >= static_cast<int>(replays_.size()) || board_remove_job_.active()) break;
      const std::string name = path_to_utf8(replays_[static_cast<size_t>(i)].file.filename());
      const auto s = std::find_if(shared_runs_.begin(), shared_runs_.end(), [&](const SharedRun &x) { return x.replay == name; });
      board_view_.remove_problem.clear();
      if (s == shared_runs_.end() || s->delete_key.empty()) {
        board_view_.remove_problem = tr(S::kShareNoKey);
        break;
      }
      board_view_.removing = true;
      board_remove_code_ = s->code;
      board_remove_job_ = board().remove(s->code, s->delete_key);
      break;
    }
    case Action::kShareCopy: {
      const int i = ui_->action_index;
      if (i < 0 || i >= static_cast<int>(replays_.size())) break;
      const std::string name = path_to_utf8(replays_[static_cast<size_t>(i)].file.filename());
      for (const SharedRun &s : shared_runs_)
        if (s.replay == name) {
          board_copy(s.code);
          ui_->toast(format(tr(S::kShareCodeCopied), {board_code_shown(s.code)}));
        }
      break;
    }
    case Action::kShareClose:
      // The dialog closed: a share under way goes on and is said when it is done (board_tick).
      board_view_.remove_problem.clear();
      break;
    case Action::kBoardPaste: board_paste(); break;
    default: break;
  }
}

bool App::board_tick() {
  bool changed = false;
  if (std::optional<BoardResult> r = board_list_job_.take()) {
    changed = true;
    board_list_job_ = BoardJob{};
    board_view_.ask = BoardAsk{};
    if (r->ok()) {
      board_view_.rows.clear();
      for (const BoardRun &run : r->runs) board_view_.rows.push_back(row_of(run));
      board_view_.more = r->more;
    } else if (r->problem != BoardProblem::kCancelled) {
      board_view_.ask = failed_ask(*r);
    }
  }
  if (std::optional<BoardResult> r = board_more_job_.take()) {
    changed = true;
    board_more_job_ = BoardJob{};
    board_view_.asking_more = false;
    if (r->ok()) {
      ++board_page_;
      for (const BoardRun &run : r->runs) board_view_.rows.push_back(row_of(run));
      board_view_.more = r->more;
    } else if (r->problem != BoardProblem::kCancelled) {
      board_view_.ask = failed_ask(*r);  // said under the list; the rows had stay
    }
  }
  if (std::optional<BoardResult> r = board_run_job_.take()) {
    changed = true;
    board_run_job_ = BoardJob{};
    board_view_.run_ask = BoardAsk{};
    if (!r->ok()) {
      if (r->problem != BoardProblem::kCancelled) board_view_.run_ask = failed_ask(*r);
    } else if (!game_ || r->run.game != game_id()) {
      // Another game's run, opened by its code: it is played on its own game's set.
      const GameDesc *g = game_by_id(r->run.game);
      board_view_.run_ask.failed = true;
      board_view_.run_ask.problem =
          format(tr(S::kSharedOtherGame), {g ? (japanese() ? g->title_ja : g->title_en) : r->run.game});
    } else {
      board_run_ = std::move(r->run);
      // Its replay written where the program plays and races it from (its ghost is made beside it): the board's own
      // folder, apart from the player's replays, one at a time.
      const std::filesystem::path dir = board_dir(opt_.data, game_id()) / "open";
      std::error_code ec;
      std::filesystem::create_directories(dir, ec);
      board_run_file_ = dir / "open.toml";
      // The run opened before is gone whole: its picture, places, rank story, marks and ghost beside the file
      // (delete_replay), and the bar's places of it kept in memory under the same name.
      if (seek_file_ == board_run_file_) close_seek();
      delete_replay(board_run_file_);
      std::ofstream out(board_run_file_, std::ios::binary | std::ios::trunc);
      out << replay_text(board_run_.replay, false);
      out.close();
      if (!out) {
        board_view_.run_ask.failed = true;
        board_view_.run_ask.problem = format(tr(S::kIoCannotWrite), {path_to_utf8(board_run_file_.filename())});
        board_run_file_.clear();
      } else {
        board_view_.run_in = true;
        board_view_.run = row_of(board_run_);
        board_view_.run_length = shown_length(board_run_.replay.seconds());
        board_view_.run_saved = false;
        for (const FetchedRun &f : list_fetched_runs(opt_.data, game_id()))
          if (f.problem.empty() && f.run.code == board_run_.code) board_view_.run_saved = true;
      }
    }
  }
  if (std::optional<BoardResult> r = board_share_job_.take()) {
    changed = true;
    board_share_job_ = BoardJob{};
    board_view_.sharing = false;
    const bool shown = mode_ == Mode::kMenu && ui_->page() == Page::kShare;
    if (r->ok() || (r->problem == BoardProblem::kAlreadyShared && !r->code.empty())) {
      // Shared (or shared before, from somewhere else: its code without the key to remove it).
      SharedRun s;
      s.code = r->code;
      s.delete_key = r->ok() ? r->delete_key : std::string();
      s.name = board_share_name_;
      s.replay = path_to_utf8(board_share_file_.filename());
      s.shared = local_time_now();
      if (const std::string e = remember_shared_run(opt_.data, game_id(), s); !e.empty())
        warn("the run shared cannot be remembered: " + e);
      board_read_shared();
      board_copy(r->code);
      board_view_.shared_now = true;
      board_view_.share_code = r->code;
      runlog::line("a replay was shared on the replay board");
      if (!shown) ui_->toast(format(tr(S::kShareCodeCopied), {board_code_shown(r->code)}));
    } else if (r->problem == BoardProblem::kNameBlocked || r->problem == BoardProblem::kBadName) {
      board_view_.share_name_refused = true;
      board_view_.share_problem = board_problem_text(r->problem);
      if (!shown) ui_->toast(board_view_.share_problem);
    } else if (r->problem != BoardProblem::kCancelled) {
      board_view_.share_failed = true;
      board_view_.share_problem = board_problem_text(r->problem);
      if (r->problem == BoardProblem::kSwitchedOff && !r->message.empty())
        board_view_.share_problem += " \xE2\x80\x9C" + r->message + "\xE2\x80\x9D";
      if (!shown) ui_->toast(board_view_.share_problem);
    }
  }
  if (std::optional<BoardResult> r = board_remove_job_.take()) {
    changed = true;
    board_remove_job_ = BoardJob{};
    board_view_.removing = false;
    if (r->ok() || r->problem == BoardProblem::kNotFound) {  // gone from the board (or gone already)
      if (const std::string e = forget_shared_run(opt_.data, game_id(), board_remove_code_); !e.empty())
        warn("the run removed cannot be forgotten here: " + e);
      board_read_shared();
      if (mode_ == Mode::kMenu && ui_->page() == Page::kShare) ui_->back();
      ui_->toast(tr(S::kShareRemoved));
    } else {
      board_view_.remove_problem = board_problem_text(r->problem);
    }
  }
  if (board_race_job_ && board_race_job_->done()) {
    changed = true;
    board_race_ready();
  }
  return changed;
}

void App::board_race_ready() {
  board_race_job_->wait();
  const std::string problem = board_race_job_->problem();
  const GhostTrack track = board_race_job_->track();
  board_race_job_.reset();
  board_view_.race_making = false;
  if (!problem.empty()) {
    board_view_.race_problem = problem;
    audio_.ui(UiSound::kLocked);
    return;
  }
  // Raced only while its panel is still open: one left meanwhile keeps the track beside its replay and no more.
  if (!game_ || !machine_ || mode_ != Mode::kMenu || ui_->page() != Page::kBoardRun || !board_view_.run_in) return;
  const std::string id = game_id();
  const std::filesystem::path chosen = game_dir(opt_.data, id) / "ghost.ghost";  // as a ghost file the player chose
  if (const std::string e = save_ghost(chosen, track); !e.empty()) {
    board_view_.race_problem = e;
    audio_.ui(UiSound::kLocked);
    return;
  }
  const std::string label = format(tr(S::kSharedRacing), {board_race_name_});
  settings_.ghost_name[id] = label;
  settings_.ghost = GhostChoice::kFile;
  save_settings_now();
  ghost_source_.clear();  // read again, though it has the same name
  refresh_ghost(true);
  restart_ghost();
  // To play: the next credit races it.
  stepping_ = false;
  steps_ = 0;
  mode_ = Mode::kGame;
  audio_.set_game_level(1);
  input_.release_keys();
  if (fullscreen_) SDL_HideCursor();
  last_tick_ns_ = SDL_GetTicksNS();
  show_note(format(tr(S::kGhostSet), {label}));
  audio_.ui(UiSound::kConfirm);
}

}  // namespace rg
