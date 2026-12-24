// The rank's story's screen, the program's side (app.h, RankScreen): where the story shown comes from (the credit just
// played, a replay of the list, the replay just watched, the player's best credit kept), a replay's told again on a
// worker thread when its story is not kept beside it, the quiet note at a game over that opens it, and a moment of it
// watched in the replay. The page itself is ui_rank.cpp; the model rank_view.h.
#include <algorithm>

#include "app.h"
#include "controls.h"
#include "run_log.h"
#include "selftest_state.h"
#include "utf8.h"

namespace rg {

namespace {

// The note stays this long after a game over at the most (the continue's count, the game over, the title), and goes
// as soon as the player is back in play.
constexpr uint64_t kNoteFrames = 60 * 60;
// A moment is shown from this many frames before it, so it is seen coming.
constexpr uint64_t kLeadFrames = 180;

std::shared_ptr<const std::vector<RankView>> views_of(const RankStory &s, const RankMarks *m) {
  auto v = std::make_shared<std::vector<RankView>>();
  for (int i = 0; i < static_cast<int>(s.credits().size()); ++i) v->push_back(make_rank_view(s, m, i));
  return v;
}

}  // namespace

bool App::rank_note_on() const {
  if (mode_ != Mode::kGame || player_ || !machine_ || !rec_.practice.empty() || !rec_.credit) return false;
  if (!story_.known() || !story_.whole() || story_.credits().empty() || !marks_.whole() || !marks_.out()) return false;
  return machine_->frame() - marks_.out_since() < kNoteFrames;
}

void App::show_rank(std::shared_ptr<const std::vector<RankView>> views) {
  rank_.views = std::move(views);
  ui_->set_rank_credit(-1);  // the last credit first
  ui_->set_selection(Page::kRankStory, 0);
}

void App::open_rank_live() {
  close_rank();
  rank_.story = story_;  // a copy: the board's own goes on (and is never detached through it)
  rank_.story.finish();
  rank_.marks = marks_;
  rank_.live = true;
  show_rank(views_of(rank_.story, &rank_.marks));
  // Over the game, frozen where it stands, as the pause menu is.
  mode_ = Mode::kMenu;
  hud_ = find_hud(machine_->work_ram());
  ui_->open(Page::kRankStory);
  input_.release_keys();
  SDL_ShowCursor();
  audio_.ui(UiSound::kPage);
  runlog::line("the rank's story of the credit just played, from its game over's note");
}

void App::open_rank_of_replay(const std::filesystem::path &file, const std::string &when, bool push) {
  close_rank();
  rank_.replay = file;
  rank_.when = when;
  RankStory story;
  RankMarks marks;
  const std::string e1 = load_rank_story(rank_story_file(file), story);
  const std::string e2 = e1.empty() ? load_rank_marks(rank_marks_file(file), marks) : e1;
  if (e2.empty() && story.game() == game_id() && story.whole() && marks.game() == game_id()) {
    rank_.story = std::move(story);
    rank_.marks = std::move(marks);
    show_rank(views_of(rank_.story, &rank_.marks));
  } else {
    // Not kept beside it (a replay of an earlier version, or a file gone): told again from the replay, once.
    show_rank(nullptr);
    Replay r;
    if (std::string e = load_replay(file, r); !e.empty()) {
      rank_.problem = e;
    } else if (r.game != game_id() || !machine_) {
      rank_.problem = "it is from another game";
    } else {
      rank_.progress = std::make_shared<std::atomic<float>>(0.0f);
      rank_.cancel = std::make_shared<std::atomic<bool>>(false);
      rank_.told = std::make_shared<RankStory>();
      rank_.told_marks = std::make_shared<RankMarks>();
      rank_.job = std::async(std::launch::async, [r = std::move(r), roms = machine_->roms(), recompiler = settings_.cpu_engine_auto,
                                                  story = rank_.told, marks = rank_.told_marks, progress = rank_.progress,
                                                  cancel = rank_.cancel, file] {
        std::string e = tell_rank_of_replay(r, roms, recompiler, *story, *marks, progress.get(), cancel.get());
        if (!e.empty()) return e;
        // Kept beside the replay for the next time (a failure to write is not the page's trouble: it is shown anyway).
        if (std::string w = save_rank_story(rank_story_file(file), *story); !w.empty())
          runlog::warn("the rank story could not be written: " + w);
        if (std::string w = save_rank_marks(rank_marks_file(file), *marks); !w.empty())
          runlog::warn("the credit's marks could not be written: " + w);
        return std::string();
      });
      runlog::line("the rank's story of " + runlog::shown(file) + ": told again from the replay");
    }
  }
  if (push)
    ui_->push(Page::kRankStory);
  else
    ui_->open(Page::kRankStory);
}

void App::open_rank_of_best() {
  // The player's best credit kept: the plain one with the highest score among the replays.
  const std::vector<ReplayEntry> list = game_ ? list_replays(replays_dir(opt_.data, game_id())) : std::vector<ReplayEntry>{};
  const ReplayEntry *best = nullptr;
  for (const ReplayEntry &e : list)
    if (e.problem.empty() && earns(e.head) && e.head.score >= 0 && (!best || e.head.score > best->head.score)) best = &e;
  if (!best) {
    ui_->toast(tr(S::kRankNoBest));
    audio_.ui(UiSound::kLocked);
    return;
  }
  open_rank_of_replay(best->file, shown_time(best->head.recorded), true);
}

bool App::collect_rank_job() {
  for (auto it = rank_dropped_.begin(); it != rank_dropped_.end();)
    it = it->wait_for(std::chrono::seconds(0)) == std::future_status::ready ? (it->get(), rank_dropped_.erase(it)) : it + 1;
  if (!rank_.job.valid() || rank_.job.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
  const std::string e = rank_.job.get();
  if (e.empty() && rank_.told && rank_.told_marks) {
    rank_.story = *rank_.told;
    rank_.marks = *rank_.told_marks;
    show_rank(views_of(rank_.story, &rank_.marks));
  } else {
    rank_.problem = e;
    runlog::warn("the rank's story could not be told: " + e);
  }
  rank_.told.reset();
  rank_.told_marks.reset();
  return true;
}

void App::close_rank() {
  if (rank_.job.valid()) {
    if (rank_.cancel) rank_.cancel->store(true);
    rank_dropped_.push_back(std::move(rank_.job));
  }
  rank_.views.reset();
  rank_.story = RankStory{};
  rank_.marks = RankMarks{};
  rank_.live = false;
  rank_.replay.clear();
  rank_.when.clear();
  rank_.problem.clear();
  rank_.progress.reset();
  rank_.cancel.reset();
  rank_.told.reset();
  rank_.told_marks.reset();
}

void App::rank_moment(int index) {
  if (!rank_.views || rank_.views->empty()) return;
  const int n = static_cast<int>(rank_.views->size());
  const int c = ui_->rank_credit() < 0 || ui_->rank_credit() >= n ? n - 1 : ui_->rank_credit();
  const RankView &v = (*rank_.views)[static_cast<size_t>(c)];
  if (index < 0 || index >= static_cast<int>(v.top_moments.size())) return;
  const uint64_t frame = v.top_moments[static_cast<size_t>(index)].jump.frame;
  const uint64_t to = frame > kLeadFrames ? frame - kLeadFrames : 0;
  std::filesystem::path file = rank_.replay;
  if (rank_.live) {
    // The credit just played becomes its replay now (as leaving it would), and that is what is watched.
    last_replay_.clear();
    finish_credit();
    file = last_replay_;
  }
  close_rank();
  if (file.empty()) {
    ui_->toast(tr(S::kRankNoReplay));
    audio_.ui(UiSound::kLocked);
    return;
  }
  if (!watch_replay(file, to)) return;
  runlog::line("a moment of the rank's story watched: frame " + std::to_string(frame) + " of " + runlog::shown(file));
}

}  // namespace rg
