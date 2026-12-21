// The score pace gadget's model (gadgets.h): the credit's score against the player's best credit at the same point of
// the game: the same stage, and the same number of the game's own frames since it began (docs/notes/findings.md,
// "Score pace").
//
// The best credit's curve is kept per game, as text, in
//
//   {data}/<game id>/saves/best-pace.txt
//
// and replaced when a plain credit ends (its game over, the game's end, or the player leaving it) with a higher score.
// A plain credit is player 1's alone, followed from its start, with no state loaded, slow motion or frame advance;
// its run ends at its first game over, so continues add nothing.
#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace rg {

// The rank over the whole credit, or the difference in score: a point for every so many frames, each holding the lowest
// and highest value of its frames; when they fill, two become one and each point holds twice the frames.
class RankHistory {
 public:
  static constexpr int kPoints = 120;
  struct Point {
    int lo = 0, hi = 0;
    bool life_lost = false;
  };
  void reset() { *this = RankHistory{}; }
  void add(int rank, bool life_lost);
  const std::vector<Point> &points() const { return points_; }
  int frames() const { return frames_; }
  int per_point() const { return per_; }

 private:
  std::vector<Point> points_;
  int per_ = 1, in_last_ = 0, frames_ = 0;
};

struct PaceCurve {
  struct Point {
    uint32_t at = 0, score = 0;  // from this frame of the stage on, this score
  };
  struct Stage {
    uint32_t frames = 0;  // how long the credit was in it
    std::vector<Point> points;
  };
  uint32_t score = 0;  // as the credit ended; 0: no curve
  std::vector<Stage> stages;

  bool known() const { return score > 0 && !stages.empty(); }
  // The score it had at frame `at` of the stage (from 0): what it left the stage with once past its time there, and
  // what it ended with once past its last stage.
  uint32_t score_at(size_t stage, uint32_t at) const;
};

std::filesystem::path pace_file(const std::filesystem::path &data, const std::string &game_id);
// The curve in `file`; one that is not known when there is none, or with `problem` saying why it cannot be read.
PaceCurve load_pace(const std::filesystem::path &file, const std::string &game_id, std::string *problem = nullptr);
// Writes it through a temporary file. Returns an error text, or an empty string.
std::string save_pace(const std::filesystem::path &file, const std::string &game_id, const PaceCurve &curve);

class ScorePace {
 public:
  enum class State {
    kWaiting,   // no credit
    kRunning,   // in the credit's one run
    kUnplaced,  // in a credit whose place in the stage is not known (a state without it): from the next stage on it is
    kOver,      // the run has ended: the difference it ended with stays
  };
  struct Reading {
    int stage_counter = 0;   // 2 is the first stage; less: no credit in play
    uint32_t game_frame = 0;
    uint32_t score = 0;
    bool playing = false, out = false;  // player 1 in play; out of it (a game over, or never in)
    bool p2_playing = false;
    bool plain = false;  // the credit may be kept
  };

  // A new board: the best curve is read from `file` (empty: none is kept).
  void reset(const std::filesystem::path &file, const std::string &game_id);
  // Before the first frame after a state was loaded: the game's frame the stage began at.
  void resume(uint32_t stage_from);
  // Or that its run was over.
  void resume_over();
  void frame(const Reading &r);
  // The player leaves the credit: it ends with the score it has.
  void leave();

  State state() const { return state_; }
  const PaceCurve &best() const { return best_; }
  // The credit so far (kept from its start only).
  const PaceCurve &credit() const { return now_; }
  bool compares() const { return compares_; }  // `difference` stands
  int64_t difference() const { return difference_; }
  uint32_t best_here() const { return best_here_; }  // the best credit's score at this point
  bool new_best() const { return new_best_; }        // this credit's curve replaced it
  // The difference over the credit; `life_lost` marks the start of a stage.
  const RankHistory &history() const { return history_; }
  // The stage (from 0) and the game's frame in it; the frame it began at.
  size_t stage() const { return stage_; }
  uint32_t at() const { return at_; }
  uint32_t stage_from() const { return from_; }
  // `stage_from` stands: the stage's start was seen, in this session or by the one that saved the state.
  bool stage_known() const { return state_ == State::kRunning; }
  // An error writing the curve, once.
  std::string take_problem();

  // The self-test's: a difference as given.
  void show_for_test(int64_t difference, uint32_t against);

 private:
  void begin(const Reading &r);
  void compare(uint32_t score, bool stage_began);
  void end(uint32_t score);

  std::filesystem::path file_;
  std::string game_, problem_;
  PaceCurve best_, now_;
  State state_ = State::kWaiting;
  Reading prev_;
  bool have_prev_ = false, resumed_ = false, resumed_over_ = false;
  bool whole_ = false;  // followed from its start, plain in every frame and player 1's alone
  size_t stage_ = 0;
  uint32_t from_ = 0, at_ = 0;
  bool compares_ = false, new_best_ = false;
  int64_t difference_ = 0;
  uint32_t best_here_ = 0;
  RankHistory history_;
};

}  // namespace rg
