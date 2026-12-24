// The rank story: what moved the game's rank in a credit, written down as it happens, with the cause the game's own
// code gives each change. Nothing is drawn here (a screen comes later).
//
// How a cause is told (docs/notes/findings.md, "The rank story"): in each game a handful of store instructions write the
// rank's long word, and nothing else does (checked over whole credits: every frame's change is the sum of what those
// stores wrote). The machine watches them (ibara::Machine::set_watch): before each runs, the story reads the value it
// is about to store and the rank it replaces, so every write is a change of a known size. A store in one of the
// game's shared routines ("make it harder by n", "make it easier by n") is told by the routine's caller: the return
// address in PR as the routine is entered, or, where a routine ends by jumping to it (a tail call, which leaves its own
// caller's PR), that jump, watched too. A store of its own is its own cause. A caller in neither of the game's tables,
// and any change of the rank that no watched store explains, is counted as unknown.
//
// It costs play next to nothing: the watched stores sit in small routines the recompiler leaves to the interpreter,
// a few times a frame, and the story reads a few bytes of work RAM after each frame. It depends on the machine and the
// buttons alone, so the same story is computed again from a replay (rank_story_of_replay), and saved small beside the
// replay it belongs to:
//
//   {data}/<game id>/replays/<game id>-YYYYMMDD-HHMMSS.rank   the story, zlib-compressed text (rank_story_text)
//
// The rank's word is the game's own: lower is harder in all three games. The story keeps changes as the game makes
// them, raw; `harder` and `easier` below are sizes (never negative) of the changes each way.
#pragma once
#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "machine.h"

namespace rg {

struct Replay;

enum class RankCause : uint8_t {
  kStage,    // the credit's own set-up and each stage's step
  kTime,     // each frame of play
  kShots,    // the shot pressed and each volley fired
  kItems,    // items taken (power, options, levels, bomb pieces and bombs, extends, bonuses; an option kept)
  kMedals,   // medals taken
  kBombs,    // bombs used
  kLives,    // lives lost (the rank goes back toward, or to, its ceiling)
  kEnemies,  // the enemies' own code: destroyed, near the ship
  kShip,     // the ship's own settings changed by its buttons (Pink Sweets: its speed, its options' formation)
  kUnknown,  // a caller not in the game's table, or a change no watched store made
  kCount
};
constexpr int kRankCauses = static_cast<int>(RankCause::kCount);
// Its name in files and notes: "stage", "time", ...
const char *rank_cause_name(RankCause c);
// Some callers move the rank a little all the time (time and the shots in every game; in Pink Sweets also the options
// kept and the rose readied, every frame): the story keeps what they do summed per sample, not as moments. Which
// callers creep is the game's tables' word (rank_story.cpp), so one cause may both creep and jump.

// One cause's change in one frame (its writes in that frame together): a moment of the story. (Not practice.h's
// RankMoment, the rank read at a stage's start.)
struct RankJump {
  uint32_t frame = 0;
  RankCause cause = RankCause::kUnknown;
  int32_t change = 0;  // raw: below 0 harder
  bool operator==(const RankJump &) const = default;
};

// The rank every kSampleEvery frames of a credit, and what the creeping callers did since the sample before, by cause.
struct RankSample {
  uint32_t frame = 0;
  uint32_t rank = 0;
  std::array<int32_t, kRankCauses> creep{};
  int64_t creep_sum() const;
  bool operator==(const RankSample &) const = default;
};

// What each cause did over a stretch of play.
struct RankSums {
  std::array<int64_t, kRankCauses> harder{}, easier{};
  std::array<RankJump, 3> top{};  // the three moments that moved it most (change 0: none)
  void add(RankCause c, int32_t change);
  void consider(const RankJump &m);
  int64_t net() const;  // the change of the raw word over the stretch
  bool operator==(const RankSums &) const = default;
};

// A stage of a credit: from the frame it began (or the credit did) to its last frame.
struct RankStage {
  int stage = 1;  // the game's stage, from 1
  uint32_t from = 0, to = 0;
  uint32_t rank_from = 0, rank_to = 0;  // the rank before its first frame and after its last
  RankSums sums;
  bool operator==(const RankStage &) const = default;
};

// From a Start to the return to the title (continues inside it).
struct RankCredit {
  uint32_t from = 0, to = 0;
  uint32_t rank_from = 0, rank_to = 0;
  bool ended = false;  // it went back to the title; otherwise the recording stopped in it
  std::vector<RankStage> stages;
  RankSums sums;
  bool operator==(const RankCredit &) const = default;
};

class RankStory {
 public:
  static constexpr uint32_t kSampleEvery = 15;  // four samples a second

  // Watches `m` for `game_id`'s rank (a game without rules: no watch, an empty story). Starts the story afresh. The
  // board watched before is not touched (it may be gone). The story must outlive the board's frames: detach() before
  // the story goes while the board runs on.
  void attach(ibara::Machine &m, const std::string &game_id);
  void detach();
  // After each frame the machine ran.
  void after_frame(const ibara::Machine &m);
  // The machine was loaded from a state: the story is no longer the whole of its recording, and is not kept.
  void state_loaded() { whole_ = tail_ = entered_ = false; }
  // Ends the credit in progress (the recording stops there).
  void finish();

  bool known() const { return rules_ != nullptr; }
  bool whole() const { return whole_; }
  const std::string &game() const { return game_; }
  const std::vector<RankCredit> &credits() const { return credits_; }
  const std::vector<RankJump> &moments() const { return moments_; }
  const std::vector<RankSample> &samples() const { return samples_; }
  // Writes of a watched store whose caller is not in the game's table, and their sum; frames whose change no watched
  // store made, and theirs.
  uint32_t unknown_callers() const { return unknown_callers_; }
  int64_t unknown_caller_change() const { return unknown_caller_change_; }
  uint32_t unseen_frames() const { return unseen_frames_; }
  int64_t unseen_change() const { return unseen_change_; }
  // Writes seen in a credit, all told.
  uint64_t writes() const { return writes_; }
  // The causes the game's code has (those its tables name; the self-test's credit shows each).
  std::vector<RankCause> causes() const;

  // The story as saved (finish() first), and read back. Equal stories have equal texts.
  std::string text() const;
  static std::string parse(const std::string &text, RankStory &out);
  bool operator==(const RankStory &o) const { return text() == o.text(); }

  struct Rules;  // rank_story.cpp

 private:
  struct Hit {
    RankCause cause;
    int32_t change;
    uint32_t value;
    bool sets;  // a store that sets the rank afresh (a credit's set-up)
    bool unknown_caller;
    bool creeps = false;  // its caller moves the rank a little every frame: summed in the samples
  };
  void on_watch(const ibara::Sh3 &cpu, uint32_t pc);
  bool by_pr(uint32_t pr, RankCause &cause, bool &creeps) const;
  void begin(uint32_t frame, uint32_t rank);
  void stage_begin(int stage, uint32_t frame, uint32_t rank);
  void stage_end(uint32_t frame, uint32_t rank);
  void note(RankCause c, int32_t change, bool creeps);

  const Rules *rules_ = nullptr;
  ibara::Machine *machine_ = nullptr;
  std::string game_;
  bool whole_ = true;
  std::vector<Hit> hits_;  // this frame's writes, in order
  // The call of a shared routine in progress: its cause as it was entered (a tail call's jump just before, or PR).
  bool tail_ = false, entered_ = false, entered_known_ = false, tail_creeps_ = false, entered_creeps_ = false;
  RankCause tail_cause_ = RankCause::kUnknown, entered_cause_ = RankCause::kUnknown;
  uint32_t rank_ = 0;      // after the last frame
  bool have_rank_ = false;
  uint64_t armed_until_ = 0;  // a Start was pressed: a credit may begin until this frame
  bool in_credit_ = false, played_ = false;
  int stage_ = 0;
  std::array<int32_t, kRankCauses> frame_change_{};  // this frame's, by cause
  std::array<int32_t, kRankCauses> frame_creep_{};   // this frame's, of the creeping callers
  std::array<int32_t, kRankCauses> creep_{};         // since the last sample
  uint32_t since_sample_ = 0;
  std::vector<RankCredit> credits_;
  std::vector<RankJump> moments_;
  std::vector<RankSample> samples_;
  uint32_t unknown_callers_ = 0, unseen_frames_ = 0;
  int64_t unknown_caller_change_ = 0, unseen_change_ = 0;
  uint64_t writes_ = 0;
};

// The story's file beside a replay's (`.rank` for `.toml`).
std::filesystem::path rank_story_file(const std::filesystem::path &replay_file);
// Writes it (compressed) through a temporary file. Returns an error text, or an empty string.
std::string save_rank_story(const std::filesystem::path &file, const RankStory &story);
std::string load_rank_story(const std::filesystem::path &file, RankStory &out);

// Plays `r` from power-on on a board of its own made from `roms` (the recompiler where `recompiler` and the system
// allows it), as a replay plays, and tells its story. Returns an error text, or an empty string.
std::string rank_story_of_replay(const Replay &r, const ibara::Roms &roms, bool recompiler, RankStory &out);

}  // namespace rg
