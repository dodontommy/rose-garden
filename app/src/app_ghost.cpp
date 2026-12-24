// The ghost in the program (app.h): Settings > Game's choice and the track it makes, the follower and the view around the
// board's frames, the line said at each stage and boss, ghost files given and saved, and every plain credit's own track
// kept beside its replay. ghost.h is the engine (it follows); ghost_view.h paints. Nothing here writes to the board.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>

#include "app.h"
#include "app_parts.h"
#include "selftest_state.h"
#include "utf8.h"

namespace rg {

using namespace app_parts;

namespace {

// The ghost file the player chose for a game, kept in its folder.
std::filesystem::path chosen_file(const std::filesystem::path &data, const std::string &game) {
  return game_dir(data, game) / "ghost.ghost";
}

// The best plain credit kept of the game: the replay of the highest score that is neither casual nor practice (of
// equal scores, the newest: the list is newest first).
const ReplayEntry *best_run(const std::vector<ReplayEntry> &list) {
  const ReplayEntry *best = nullptr;
  for (const ReplayEntry &e : list) {
    if (!e.problem.empty() || !earns(e.head) || e.head.score < 0) continue;
    if (!best || e.head.score > best->head.score) best = &e;
  }
  return best;
}

// A file's bytes, up to one past the most a ghost file may hold (parse_ghost refuses it then). False: unreadable.
bool read_some(const std::filesystem::path &file, std::string &out) {
  std::ifstream in(file, std::ios::binary);
  if (!in) return false;
  out.assign(kGhostMaxFile + 1, '\0');
  in.read(out.data(), static_cast<std::streamsize>(out.size()));
  out.resize(static_cast<size_t>(in.gcount()));
  return !in.bad();
}

bool ends_with_ghost(const std::filesystem::path &file) {
  std::string ext = path_to_utf8(file.extension());
  for (char &c : ext) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
  return ext == ".ghost";
}

// A difference in the game's frames as seconds of play: "2.4". Never 0.0 for frames that differ.
std::string seconds_of(int64_t frames) {
  const double s = static_cast<double>(frames < 0 ? -frames : frames) / App::kFrameRate;
  char b[32];
  std::snprintf(b, sizeof b, "%.1f", std::max(s, 0.1));
  return b;
}

// A difference in score with its sign: "+8,540", "−9,140", "±0".
std::string signed_score(int64_t v) {
  if (v == 0) return "\xC2\xB1" "0";
  return std::string(v > 0 ? "+" : "\xE2\x88\x92") + shown_score(v < 0 ? -v : v);
}

}  // namespace

bool App::ghost_line_shown() const {
  return ghost_line_.at_ns && mode_ == Mode::kGame && !practising() && SDL_GetTicksNS() - ghost_line_.at_ns < kGhostLineNs;
}

void App::ghost_ui_state(UiState &s) const {
  switch (settings_.ghost) {
    case GhostChoice::kOff: s.ghost_value = tr(S::kOff); break;
    case GhostChoice::kBest:
      s.ghost_value = tr(!ghost_have_best_ ? S::kGhostBestNone : ghost_best_unusable_ ? S::kGhostBestUnusable : S::kGhostBest);
      break;
    case GhostChoice::kFile: {
      const auto named = game_ ? settings_.ghost_name.find(game_->id) : settings_.ghost_name.end();
      s.ghost_value = named != settings_.ghost_name.end() ? named->second : std::string(tr(S::kOff));
      break;
    }
  }
  if (ghost_line_shown()) {
    s.ghost_title = ghost_line_.title;
    s.ghost_detail = ghost_line_.detail;
    s.ghost_tone = ghost_line_.tone;
    s.ghost_age = static_cast<float>(static_cast<double>(SDL_GetTicksNS() - ghost_line_.at_ns) / 1e9);
  }
  s.ghost_making = ghost_job_ != nullptr && (ghost_work_ == GhostWork::kSave || !ghost_save_next_.empty());
}

void App::refresh_ghost(bool told) {
  ghost_applied_ = settings_.ghost;
  if (!game_ || !machine_) {
    ghost_track_.reset();
    ghost_source_.clear();
    return;
  }
  const std::string id = game_id();
  std::shared_ptr<const GhostTrack> track;
  std::string source;
  bool best = false;
  {
    const std::vector<ReplayEntry> list = list_replays(replays_dir(opt_.data, id));
    const ReplayEntry *b = best_run(list);
    ghost_have_best_ = b != nullptr;
    ghost_best_unusable_ = b && b->file == ghost_best_failed_;
  }
  auto say = [&](const std::string &text) {
    if (!told) return;
    if (mode_ == Mode::kMenu)
      ui_->toast(text);
    else
      show_note(text);
  };
  if (settings_.ghost == GhostChoice::kFile) {
    const std::filesystem::path file = chosen_file(opt_.data, id);
    std::error_code ec;
    if (settings_.ghost_name.count(id) && std::filesystem::is_regular_file(file, ec)) {
      source = path_to_utf8(file);
      if (source == ghost_source_ && ghost_track_ && !ghost_best_) return;  // as it is
      auto t = std::make_shared<GhostTrack>();
      if (const std::string e = load_ghost(file, id, *t); e.empty()) {
        track = std::move(t);
      } else {
        warn("the ghost file chosen cannot be used: " + e);
        say(format(tr(S::kGhostRefused), {e}));
      }
    }
  } else if (settings_.ghost == GhostChoice::kBest) {
    const std::vector<ReplayEntry> list = list_replays(replays_dir(opt_.data, id));
    const ReplayEntry *b = best_run(list);
    if (!b) {
      say(tr(S::kGhostNoBest));
    } else {
      const std::filesystem::path file = ghost_file(b->file);
      source = path_to_utf8(file);
      best = true;
      if (source == ghost_source_ && ghost_track_ && ghost_best_) return;  // as it is
      auto t = std::make_shared<GhostTrack>();
      std::error_code ec;
      // Its track, when one is beside it and is of it (the same length of replay); else made from it.
      if (std::filesystem::is_regular_file(file, ec) && load_ghost(file, id, *t).empty() &&
          t->replay_frames == b->head.frames) {
        track = std::move(t);
      } else if (b->file == ghost_best_failed_) {
        // Tried and refused (best_run_failed): not made again at every board start; said again when asked for.
        say(format(tr(S::kGhostRefused), {ghost_best_problem_}));
      } else if (!ghost_job_) {
        ghost_job_ = std::make_unique<GhostJob>();
        if (ghost_job_->start(machine_->roms(), b->file)) {
          ghost_work_ = GhostWork::kBest;
          ghost_job_replay_ = b->file;
        } else {
          const std::string problem = ghost_job_->problem();
          ghost_job_.reset();
          best_run_failed(b->file, problem);
        }
      }
    }
  }
  ghost_track_ = std::move(track);
  ghost_source_ = ghost_track_ ? source : std::string();
  ghost_best_ = best;
}

void App::ghost_replays_changed() {
  if (!game_ || !machine_) return;
  // Settings > Game's "none yet" read again whatever is chosen; the track raced too when it is the best run's.
  const std::string before = ghost_source_;
  const bool had = ghost_track_ != nullptr;
  refresh_ghost(false);
  if (ghost_source_ != before || had != (ghost_track_ != nullptr)) restart_ghost();
}

void App::best_run_failed(const std::filesystem::path &replay, const std::string &problem) {
  warn("the best run's ghost cannot be made: " + problem);
  ghost_best_failed_ = replay;
  ghost_best_problem_ = problem;
  ghost_best_unusable_ = true;
  const std::string said = format(tr(S::kGhostRefused), {problem});
  if (mode_ == Mode::kMenu)
    ui_->toast(said);
  else
    show_note(said);
  audio_.ui(UiSound::kLocked);
  if (st_) st_->ghost_refused = said;
}

void App::restart_ghost() {
  ghost_follow_.reset(game_id(), ghost_track_);
  ghost_view_.reset(game_id());
  ghost_splits_ = 0;
  ghost_credit_ = 0;
  ghost_line_ = GhostLine{};
  ghost_painted_ = 0;
}

void App::ghost_watch() {
  if (ghost_on() && machine_) ghost_view_.watch(*machine_);
}

void App::ghost_after_frame() {
  if (!machine_) return;
  if (practising()) {
    // A practice credit: no ghost races it, and its board (made from a state) is no credit's from power-on. The
    // follower starts again from nothing, so a credit after it joins the ghost at its next stage.
    ghost_view_.unwatch(*machine_);
    ghost_rec_whole_ = false;
    if (ghost_track_ && (ghost_follow_.present().started() || ghost_line_.at_ns)) restart_ghost();
    return;
  }
  // The credit's own track, for its replay (keep_credit_ghost).
  if (ghost_rec_whole_ && !player_) ghost_rec_.frame(*machine_);
  if (!ghost_on()) return;
  ghost_view_.unwatch(*machine_);
  ghost_follow_.frame(*machine_);
  ghost_view_.after_frame(*machine_, ghost_follow_);
  // The line at each stage's start and each boss's coming and end: how the run stands against the ghost there.
  if (ghost_follow_.present().credit() != ghost_credit_) {
    ghost_credit_ = ghost_follow_.present().credit();
    ghost_splits_ = 0;
  }
  const std::vector<GhostSplit> &splits = ghost_follow_.splits();
  for (; ghost_splits_ < splits.size(); ++ghost_splits_) {
    const GhostSplit &s = splits[ghost_splits_];
    GhostLine l;
    l.at_ns = SDL_GetTicksNS();
    const std::string stage = std::to_string(s.mark.stage), boss = std::to_string(s.mark.boss);
    if (ghost_splits_ == 0 && s.mark.kind == GhostMarkKind::kStage && s.timed) {
      // The credit's start: which ghost it races.
      l.title = tr(S::kGhost);
      const auto named = settings_.ghost_name.find(game_id());
      l.detail = ghost_best_ || named == settings_.ghost_name.end()
                     ? std::string(tr(S::kGhostRacingBest))
                     : format(tr(S::kGhostRacingFile), {named->second});
      ghost_line_ = l;
      continue;
    }
    switch (s.mark.kind) {
      case GhostMarkKind::kStage: l.title = format(tr(S::kGhostSplitStage), {stage}); break;
      case GhostMarkKind::kBossComes: l.title = format(tr(S::kGhostSplitBoss), {stage, boss}); break;
      case GhostMarkKind::kBossEnds:
        l.title = format(tr(s.mark.beaten ? S::kGhostSplitBeaten : S::kGhostSplitGone), {stage, boss});
        break;
    }
    if (!s.ghost_has) {
      l.detail = tr(S::kGhostNeverHere);
      l.tone = 1;
    } else {
      const std::string points = format(tr(S::kGhostPoints), {signed_score(s.score_difference)});
      if (s.timed && s.frames_difference != 0) {
        // Fewer of the game's frames to get here: ahead.
        l.tone = s.frames_difference < 0 ? 1 : -1;
        l.detail = format(tr(l.tone > 0 ? S::kGhostAhead : S::kGhostBehind), {seconds_of(s.frames_difference)}) + "   " + points;
      } else if (s.timed) {
        l.detail = std::string(tr(S::kGhostLevel)) + "   " + points;
        l.tone = s.score_difference > 0 ? 1 : s.score_difference < 0 ? -1 : 0;
      } else {
        l.detail = points;
        l.tone = s.score_difference > 0 ? 1 : s.score_difference < 0 ? -1 : 0;
      }
    }
    ghost_line_ = l;
  }
}

void App::ghost_paint(std::vector<uint32_t> &picture) {
  ghost_painted_ = 0;
  if (!ghost_on() || !machine_ || !ghost_view_.has_shape()) return;
  ghost_picture_ = picture;
  ghost_painted_ = ghost_view_.paint(ghost_picture_, machine_->video_ram(), ahead_shown_ ? ahead_now_ : 0);
}

void App::collect_ghost_job() {
  if (!ghost_job_ || !ghost_job_->done()) return;
  finish_ghost_job();
  // A Save as a ghost asked for while it was being made: now its turn (of the same game only: another's replay would
  // be played on this game's set).
  if (!ghost_job_ && !ghost_save_next_.empty()) {
    const std::filesystem::path next = ghost_save_next_;
    const bool same_game = ghost_save_next_game_ == game_id();
    ghost_save_next_.clear();
    ghost_save_next_game_.clear();
    if (same_game) save_replay_ghost(next, false);
  }
}

void App::finish_ghost_job() {
  ghost_job_->wait();
  const std::string problem = ghost_job_->problem();
  const std::filesystem::path file = ghost_job_->file();
  const GhostWork work = ghost_work_;
  ghost_job_.reset();
  ghost_work_ = GhostWork::kNone;
  if (work == GhostWork::kSave) {
    if (!problem.empty()) {
      ui_->toast(format(tr(S::kGhostSaveFailed), {problem}));
      audio_.ui(UiSound::kLocked);
      return;
    }
    // Asked for where only while the player is still on the replays page with no other picker open; else (gone to
    // play, a replay, another page) no dialog comes up over what they do: the track is kept beside its replay (the
    // job wrote it there), and the next Save as a ghost asks at once.
    if (mode_ == Mode::kMenu && ui_->page() == Page::kReplays && !pick_) {
      ghost_save_from_ = file;
      pick(PickFor::kGhostSave, -1);
    } else {
      if (mode_ == Mode::kMenu)
        ui_->toast(tr(S::kGhostReady));
      else
        show_note(tr(S::kGhostReady));
      if (st_) ++st_->ghost_ready_told;
    }
    return;
  }
  if (!problem.empty()) {
    // The best run cannot be followed (it holds no credit in the stages, or plays differently here): said, and not
    // tried again for that replay until the setting or the replays change.
    best_run_failed(ghost_job_replay_, problem);
    return;
  }
  if (settings_.ghost != GhostChoice::kBest) return;
  // Made while the menus or a credit went on: from now, or a credit under way from its next stage.
  const bool mid = ghost_follow_.present().started() && !ghost_follow_.present().over();
  refresh_ghost(false);
  restart_ghost();
  if (mid && ghost_on() && mode_ == Mode::kGame) show_note(tr(S::kGhostNextStage));
}

bool App::take_ghost_file(const std::filesystem::path &file) {
  if (!game_ || !machine_) return false;
  auto say = [&](const std::string &text) {
    if (mode_ == Mode::kMenu)
      ui_->toast(text);
    else
      show_note(text);
  };
  const std::string id = game_id();
  std::string bytes;
  GhostTrack t;
  std::string e = read_some(file, bytes) ? parse_ghost(bytes, id, t) : ghost_problem_text(GhostProblem::kUnreadable, {}, id);
  if (e.empty()) e = save_ghost(chosen_file(opt_.data, id), t);
  if (!e.empty()) {
    warn("the ghost file " + runlog::scrub(path_to_utf8(file)) + " cannot be used: " + e);
    say(format(tr(S::kGhostRefused), {e}));
    audio_.ui(UiSound::kLocked);
    if (st_) st_->ghost_refused = format(tr(S::kGhostRefused), {e});
    return false;
  }
  const std::string name = path_to_utf8(file.filename());
  settings_.ghost_name[id] = name;
  settings_.ghost = GhostChoice::kFile;
  save_settings_now();
  const bool mid = ghost_follow_.present().started() && !ghost_follow_.present().over();
  ghost_source_.clear();  // read again, though it has the same name
  refresh_ghost(true);
  restart_ghost();
  std::string said = format(tr(S::kGhostSet), {name});
  if (mid) said += "  " + std::string(tr(S::kGhostNextStage));
  say(said);
  audio_.ui(UiSound::kConfirm);
  if (st_) st_->ghost_refused.clear();
  return true;
}

void App::save_replay_ghost(const std::filesystem::path &replay, bool asked_now) {
  if (!game_ || !machine_) return;
  const std::filesystem::path file = ghost_file(replay);
  GhostTrack t;
  std::error_code ec;
  if (std::filesystem::is_regular_file(file, ec) && load_ghost(file, game_id(), t).empty()) {
    if (!asked_now && !(mode_ == Mode::kMenu && ui_->page() == Page::kReplays && !pick_)) {
      // Asked for a while ago and the player has gone on: no dialog over what they do now (as collect_ghost_job).
      if (mode_ == Mode::kMenu)
        ui_->toast(tr(S::kGhostReady));
      else
        show_note(tr(S::kGhostReady));
      if (st_) ++st_->ghost_ready_told;
      return;
    }
    ghost_save_from_ = file;
    pick(PickFor::kGhostSave, -1);
    return;
  }
  if (ghost_job_) {
    // One made at a time (the best run's, or another save's): this one follows it (the last asked for, if more).
    ghost_save_next_ = replay;
    ghost_save_next_game_ = game_id();
    ui_->toast(tr(S::kGhostMaking));
    return;
  }
  ghost_job_ = std::make_unique<GhostJob>();
  if (!ghost_job_->start(machine_->roms(), replay)) {
    ui_->toast(format(tr(S::kGhostSaveFailed), {ghost_job_->problem()}));
    audio_.ui(UiSound::kLocked);
    ghost_job_.reset();
    return;
  }
  ghost_work_ = GhostWork::kSave;
  ghost_job_replay_ = replay;
  ui_->toast(tr(S::kGhostMaking));
}

void App::write_saved_ghost(const std::filesystem::path &picked) {
  std::filesystem::path to = picked;
  if (!ends_with_ghost(to)) to += ".ghost";
  std::error_code ec;
  std::filesystem::copy_file(ghost_save_from_, to, std::filesystem::copy_options::overwrite_existing, ec);
  if (ec) {
    warn("the ghost cannot be written to " + runlog::scrub(path_to_utf8(to)) + ": " + ec.message());
    ui_->toast(format(tr(S::kGhostSaveFailed), {format(tr(S::kIoCannotWrite), {path_to_utf8(to.filename())})}));
    audio_.ui(UiSound::kLocked);
    return;
  }
  ui_->toast(format(tr(S::kGhostSaved), {path_to_utf8(to.filename())}));
  audio_.ui(UiSound::kConfirm);
  if (st_) st_->ghost_saved_to = to;
}

void App::keep_credit_ghost(const std::filesystem::path &replay, const Replay &r) {
  const bool whole = ghost_rec_whole_;
  ghost_rec_whole_ = false;  // what follows on this board is not a recording's from its power-on
  if (!whole || !earns(r) || !ghost_rec_.started()) return;
  GhostTrack t = ghost_rec_.finish();
  if (t.frames.empty() || t.marks.empty()) return;
  t.replay_frames = r.frames;
  t.replay_ram = r.end_ram;
  t.replay_picture = r.end_picture;
  if (const std::string e = save_ghost(ghost_file(replay), t); !e.empty()) {
    warn("the credit's ghost could not be kept: " + e);
    return;
  }
  // A new best run: the next credit races it.
  if (settings_.ghost == GhostChoice::kBest) {
    const std::string before = ghost_source_;
    refresh_ghost(false);
    if (ghost_source_ != before) restart_ghost();
  }
}

bool App::looks_like_ghost(const std::filesystem::path &file) {
  if (ends_with_ghost(file)) return true;
  std::ifstream in(file, std::ios::binary);
  char head[7] = {};
  in.read(head, sizeof head);
  return in.gcount() == 7 && std::string(head, 7) == "RGGHOST";
}

}  // namespace rg
