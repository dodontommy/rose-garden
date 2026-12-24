#include "score_pace.h"

#include <algorithm>
#include <fstream>
#include <sstream>
#include <system_error>

#include "data_dir.h"
#include "file_replace.h"
#include "utf8.h"

namespace rg {
namespace {

constexpr int kFirstStage = 2;  // the stage counter's value in the first stage
constexpr int kFormat = 1;

}  // namespace

void RankHistory::add(int rank, bool life_lost) {
  ++frames_;
  if (points_.empty() || in_last_ >= per_) {
    if (static_cast<int>(points_.size()) >= kPoints) {
      // Full: two points become one, each holding twice the frames.
      std::vector<Point> half;
      for (size_t i = 0; i + 1 < points_.size(); i += 2)
        half.push_back({std::min(points_[i].lo, points_[i + 1].lo), std::max(points_[i].hi, points_[i + 1].hi),
                        points_[i].life_lost || points_[i + 1].life_lost});
      points_ = std::move(half);
      per_ *= 2;
    }
    points_.push_back({rank, rank, life_lost});
    in_last_ = 1;
    return;
  }
  Point &p = points_.back();
  p.lo = std::min(p.lo, rank);
  p.hi = std::max(p.hi, rank);
  p.life_lost = p.life_lost || life_lost;
  ++in_last_;
}

// ---------------------------------------------------------------------------------------------------------------
// The curve and its file

uint32_t PaceCurve::score_at(size_t stage, uint32_t at) const {
  if (stage >= stages.size()) return score;
  const std::vector<Point> &p = stages[stage].points;
  const auto after = std::upper_bound(p.begin(), p.end(), at, [](uint32_t v, const Point &q) { return v < q.at; });
  return after == p.begin() ? 0 : std::prev(after)->score;
}

std::filesystem::path pace_file(const std::filesystem::path &data, const std::string &game_id) {
  return eeprom_path(data, game_id).parent_path() / "best-pace.txt";
}

// The file: `key = value` lines, and after each `stage = <its frames>` a line for each change of the score in it,
// "<frames since the line before> <points gained>" (the first from the stage's start and from no points).
PaceCurve load_pace(const std::filesystem::path &file, const std::string &game_id, std::string *problem) {
  std::ifstream in(file, std::ios::binary);
  if (!in) return {};
  auto bad = [&](const std::string &why) {
    if (problem) *problem = path_to_utf8(file.filename()) + " is not used: " + why;
    return PaceCurve{};
  };
  PaceCurve c;
  bool format_ok = false, game_ok = false;
  uint64_t at = 0, score = 0;
  int number = 0;
  for (std::string line; std::getline(in, line);) {
    ++number;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.empty() || line[0] == '#') continue;
    if (const size_t eq = line.find(" = "); eq != std::string::npos) {
      const std::string key = line.substr(0, eq), value = line.substr(eq + 3);
      std::istringstream v(value);
      if (key == "format") {
        int f = 0;
        format_ok = (v >> f) && f == kFormat;
        if (!format_ok) return bad("another version wrote it");
      } else if (key == "game") {
        game_ok = value == game_id;
        if (!game_ok) return bad("it is another game's");
      } else if (key == "score") {
        if (!(v >> c.score)) return bad("its score is not a number");
      } else if (key == "stage") {
        PaceCurve::Stage s;
        if (!(v >> s.frames)) return bad("line " + std::to_string(number) + " is not a stage");
        c.stages.push_back(std::move(s));
        at = score = 0;
      }
      continue;
    }
    std::istringstream v(line);
    uint32_t frames = 0, points = 0;
    if (c.stages.empty() || !(v >> frames >> points)) return bad("line " + std::to_string(number) + " is not a point");
    at += frames;
    score += points;
    if (at > 0xFFFFFFFFull || score > 0xFFFFFFFFull) return bad("line " + std::to_string(number) + " is too large");
    c.stages.back().points.push_back({static_cast<uint32_t>(at), static_cast<uint32_t>(score)});
  }
  if (!format_ok || !game_ok || !c.known()) return bad("it is not whole");
  // The last line is the credit's end: a file cut short does not reach its score.
  if (c.stages.back().points.empty() || c.stages.back().points.back().score != c.score) return bad("it is cut short");
  return c;
}

std::string save_pace(const std::filesystem::path &file, const std::string &game_id, const PaceCurve &curve) {
  std::ostringstream o;
  o << "# The best credit's score as it went, for the score pace gadget: under each stage, the game's frames since the\n"
       "# line before and the points gained.\n"
    << "format = " << kFormat << "\ngame = " << game_id << "\nscore = " << curve.score << "\n";
  for (const PaceCurve::Stage &s : curve.stages) {
    o << "stage = " << s.frames << "\n";
    PaceCurve::Point last;
    for (const PaceCurve::Point &p : s.points) {
      o << p.at - last.at << ' ' << p.score - last.score << "\n";
      last = p;
    }
  }
  std::error_code ec;
  std::filesystem::create_directories(file.parent_path(), ec);
  std::filesystem::path temp = file;
  temp += ".new";
  {
    std::ofstream f(temp, std::ios::binary | std::ios::trunc);
    if (!f || !(f << o.str()) || !f.flush()) return "cannot write " + path_to_utf8(temp);
  }
  replace_file(temp, file, ec);
  if (ec) return "cannot write " + path_to_utf8(file) + ": " + ec.message();
  return {};
}

// ---------------------------------------------------------------------------------------------------------------
// The credit against it

void ScorePace::reset(const std::filesystem::path &file, const std::string &game_id) {
  *this = ScorePace{};
  file_ = file;
  game_ = game_id;
  if (!file_.empty()) best_ = load_pace(file_, game_, &problem_);
}

void ScorePace::resume(uint32_t stage_from) {
  resumed_ = true;
  from_ = stage_from;
}

void ScorePace::resume_over() { resumed_over_ = true; }

std::string ScorePace::take_problem() {
  std::string p = std::move(problem_);
  problem_.clear();
  return p;
}

void ScorePace::begin(const Reading &r) {
  now_ = PaceCurve{};
  now_.stages.emplace_back();
  now_.stages.back().points.push_back({0, r.score});
  history_.reset();
  state_ = State::kRunning;
  whole_ = r.plain && !r.p2_playing;
  stage_ = 0;
  from_ = r.game_frame;
  at_ = 0;
  new_best_ = false;
}

void ScorePace::compare(uint32_t score, bool stage_began) {
  compares_ = best_.known();
  if (!compares_) return;
  best_here_ = best_.score_at(stage_, at_);
  difference_ = static_cast<int64_t>(score) - static_cast<int64_t>(best_here_);
  history_.add(static_cast<int>(std::clamp<int64_t>(difference_, INT32_MIN / 4, INT32_MAX / 4)), stage_began);
}

void ScorePace::end(uint32_t score) {
  const bool kept = state_ == State::kRunning && whole_;
  state_ = State::kOver;
  if (!kept || now_.stages.empty()) return;
  now_.score = score;
  now_.stages.back().frames = at_;
  std::vector<PaceCurve::Point> &p = now_.stages.back().points;
  if (p.back().score != score) p.push_back({at_, score});
  if (score <= best_.score) return;
  best_ = now_;
  new_best_ = true;
  if (!file_.empty()) problem_ = save_pace(file_, game_, best_);
}

void ScorePace::leave() {
  if (state_ == State::kRunning && have_prev_) end(prev_.score);
}

void ScorePace::frame(const Reading &r) {
  const bool first = !have_prev_;
  const Reading p = first ? r : prev_;
  prev_ = r;
  have_prev_ = true;
  const bool in = r.stage_counter >= kFirstStage && r.stage_counter < 0x80;
  if (first && in) {
    // Read from the middle of a credit (a state loaded): shown, never kept.
    whole_ = false;
    stage_ = static_cast<size_t>(r.stage_counter - kFirstStage);
    state_ = resumed_over_ ? State::kOver : resumed_ ? State::kRunning : State::kUnplaced;
  }
  if (p.stage_counter < kFirstStage && r.stage_counter == kFirstStage) {
    // A credit begins; one player 2 plays alone has nothing to show.
    if (!r.playing) {
      state_ = State::kWaiting;
      compares_ = false;
      history_.reset();
      return;
    }
    begin(r);
    compare(r.score, false);
    return;
  }
  if (state_ == State::kWaiting || state_ == State::kOver) return;
  if (!in) {  // back to the title after the game's end, or the board started again
    end(p.score);
    return;
  }
  whole_ = whole_ && r.plain && !r.p2_playing;
  // A continue starts the score again; a game over with none stands at the frame player 1 leaves play.
  if (r.score < p.score || (p.out && r.playing)) {
    end(p.score);
    return;
  }
  bool stage_began = false;
  if (r.stage_counter != p.stage_counter) {
    stage_began = true;
    if (r.stage_counter != p.stage_counter + 1) whole_ = false;  // a jump this does not follow
    if (whole_) {
      now_.stages.back().frames = r.game_frame - from_;
      now_.stages.emplace_back();
      now_.stages.back().points.push_back({0, r.score});
    }
    stage_ = static_cast<size_t>(r.stage_counter - kFirstStage);
    from_ = r.game_frame;
    state_ = State::kRunning;
  }
  if (state_ == State::kUnplaced) {
    if (r.out) state_ = State::kOver;
    return;
  }
  at_ = r.game_frame - from_;
  if (whole_) {
    std::vector<PaceCurve::Point> &points = now_.stages.back().points;
    if (points.back().score != r.score) {
      // While the game stands still (slowdown) its frame is the same: the last score in it stands.
      if (points.back().at == at_)
        points.back().score = r.score;
      else
        points.push_back({at_, r.score});
    }
  }
  compare(r.score, stage_began);
  if (r.out) end(r.score);
}

void ScorePace::show_for_test(int64_t difference, uint32_t against) {
  state_ = State::kRunning;
  compares_ = true;
  new_best_ = false;
  difference_ = difference;
  best_.score = against;
  if (best_.stages.empty()) best_.stages.emplace_back();
}

}  // namespace rg
