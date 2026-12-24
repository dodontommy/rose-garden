// The rank's story as the screen shows it (ui_rank.cpp draws it): a credit of a RankStory (rank_story.h, used as it
// is) turned into a line over the credit, the stages, bosses and lives lost under it, what raised the rank and what
// lowered it, largest first, and the three moments that moved it most. Nothing is drawn here.
//
// The amounts are in the rank gauge's own measure (the gadgets', gadgets.h rank_fill): 100 is the whole way from the
// rank the credit began with, the easiest it can be, to 0, the hardest. So a cause's amount and a life lost's compare
// on one scale, in every game, whatever the game's own word holds. "Raised" is harder (the game's word went down).
//
// What the story does not hold, the credit's marks: each life lost, each boss's coming and end, each game over and
// continue, read from the game's own memory as the gadgets and the achievements read them (gadgets.h GadgetMemory,
// boss_watch.h), after each frame, beside the story. They are kept beside the replay too:
//
//   {data}/<game id>/replays/<game id>-YYYYMMDD-HHMMSS.marks   "rank-marks 1", then a line a mark (frame, kind)
//
// and a replay without them (or without its .rank) has both told again by playing it (tell_rank_of_replay).
#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "boss_watch.h"
#include "rank_story.h"

namespace rg {

struct GadgetMemory;
struct Replay;

struct RankMark {
  enum class Kind : uint8_t { kLifeLost, kBossCame, kBossBeaten, kBossGone, kGameOver, kContinue, kCount };
  uint32_t frame = 0;
  Kind kind = Kind::kLifeLost;
  bool operator==(const RankMark &) const = default;
};

class RankMarks {
 public:
  // Starts afresh for `game_id` (a game the gadgets do not read: no marks).
  void attach(const std::string &game_id);
  // After each frame the machine ran.
  void after_frame(const ibara::Machine &m);
  // A state loaded: the marks are no longer the recording's whole.
  void state_loaded() { whole_ = false; }

  bool known() const { return mem_ != nullptr; }
  bool whole() const { return whole_; }
  const std::string &game() const { return game_; }
  const std::vector<RankMark> &marks() const { return marks_; }
  // Player 1 left play with no life left (a game over) and is not back: since that frame.
  bool out() const { return out_; }
  uint32_t out_since() const { return out_since_; }

  std::string text() const;
  static std::string parse(const std::string &text, RankMarks &out);
  bool operator==(const RankMarks &o) const { return text() == o.text(); }

 private:
  const GadgetMemory *mem_ = nullptr;
  std::string game_;
  bool whole_ = true;
  bool have_ = false, out_ = false;
  uint8_t state_ = 0;
  uint32_t out_since_ = 0;
  BossWatch boss_;
  BossWatch::State boss_state_ = BossWatch::State::kNone;
  std::vector<RankMark> marks_;
};

std::filesystem::path rank_marks_file(const std::filesystem::path &replay_file);
// Written through a temporary file. Each returns an error text, or an empty string.
std::string save_rank_marks(const std::filesystem::path &file, const RankMarks &marks);
std::string load_rank_marks(const std::filesystem::path &file, RankMarks &out);

// Plays `r` from power-on on a board of its own (as rank_story_of_replay does) and tells its story and its marks.
// `progress` (0 to 1) is set as it goes; a `cancel` set stops it ("cancelled"). Returns an error text, or empty.
std::string tell_rank_of_replay(const Replay &r, const ibara::Roms &roms, bool recompiler, RankStory &story,
                                RankMarks &marks, std::atomic<float> *progress = nullptr,
                                const std::atomic<bool> *cancel = nullptr);

// One credit of a story, as the screen shows it.
struct RankView {
  std::string game;
  int credits = 0;  // in the story
  int credit = -1;  // the one shown; -1: the story has none
  bool ended = false;  // it went back to the title (else the recording stopped in it)
  bool marks = false;  // the marks were known (bosses, lives and game overs from the game's memory)
  uint32_t from = 0, to = 0;  // its frames
  uint32_t base = 0;  // the rank it began with: the gauge's 0
  double start = 0, end = 0;  // the gauge at its start and end (0 to 100)

  // The line: the gauge (0 easiest to 100 hardest) at each sample of the story, and just before and after each of its
  // moments. Between samples what creeps (time, shots) is spread evenly, so a point between them is as near as the
  // creep of one sample (RankStory::kSampleEvery frames) allows; at the samples it is the board's.
  struct Point {
    uint32_t frame = 0;
    double gauge = 0;
  };
  std::vector<Point> line;
  double top = 25;   // the axis' top: a round number a little above the line's highest
  double grid = 5;   // a rule on the axis each this much (top and floor are whole numbers of them)
  double floor = 0;  // the axis' foot: 0, or below it when the rank went easier than the credit began

  struct Stage {
    int stage = 1;
    uint32_t from = 0, to = 0;
  };
  std::vector<Stage> stages;
  struct Boss {
    uint32_t from = 0, to = 0;
    bool beaten = false;
    int stage = 0;
  };
  std::vector<Boss> bosses;
  std::vector<uint32_t> lives, game_overs, continues;  // frames

  // What raised the rank (harder) and what lowered it, largest first; only causes that moved it.
  struct Row {
    RankCause cause = RankCause::kUnknown;
    int64_t raw = 0;  // the story's sum, in the game's own word (never negative)
    double amount = 0;  // on the gauge
  };
  std::vector<Row> raised, lowered;
  // The three moments that moved it most (the story's own), the largest first.
  struct Moment {
    RankJump jump;
    double amount = 0;  // on the gauge; above 0 raised
    int stage = 0;
  };
  std::vector<Moment> top_moments;

  bool empty() const { return credit < 0; }
  // The gauge at `frame` along the line (between its points, straight).
  double gauge_at(uint32_t frame) const;
  int stage_at(uint32_t frame) const;
};

// The gauge for the raw rank `raw` of a credit that began at `base`.
double rank_gauge(uint32_t raw, uint32_t base);
// An amount of the game's word on the gauge.
double rank_amount(int64_t raw, uint32_t base);
// As the screen writes an amount: "12.4", "0.3", "<0.1", "140".
std::string rank_amount_text(double amount);

// `credit`: an index into story.credits(), or -1 for the last. `marks` may be null (none known).
RankView make_rank_view(const RankStory &story, const RankMarks *marks, int credit = -1);

// The line in `n` columns across the credit, each the lowest and highest the line has in it (so no peak is lost
// between two columns); `any` false for a column the line does not reach.
struct RankColumn {
  double lo = 0, hi = 0;
  bool any = false;
};
std::vector<RankColumn> rank_columns(const RankView &v, int n);

}  // namespace rg
