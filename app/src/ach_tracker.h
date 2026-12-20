// The achievement tracker: watches the board after each frame and turns the game's state into the list's events and
// leaderboard values, each at the frame the thing happens (docs/notes/findings.md, "Achievements and leaderboards").
//
// It only reads work RAM. Each game has a table of where its program keeps what is read (AchMemory); the events are
// worked out from the table the same way for every game, so another game adds its row (and its list,
// packaging/achievements/<game>.json) and nothing else. A game without a row fires nothing.
//
// Whether a frame counts (a plain credit, not a replay, a state loaded or slow motion) is the caller's business
// (achievements.h); the tracker reports what the game did.
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ibara {
class Machine;
}

namespace rg {

// Where a game keeps what the tracker reads: work RAM, big-endian, each found in the game's program and verified by
// behaviour (findings.md). Player 1's block and the medal chain's step are the gadgets' (gadget_memory, gadgets.h):
// +0x000 state (top byte), +0x253 lives in stock, +0x256 whole bombs, +0x257 bomb pieces, +0x270 score.
struct AchMemory {
  const char *game;          // GameDesc::id
  uint32_t stage_counter;    // byte: 0 before a credit and in the attract demo, 1 at the ship select, then stage + 1
  uint32_t boss_bonus;       // a boss beaten adds this to the score in one frame (a boss that leaves adds nothing)
  int stages;                // the last stage: its boss beaten ends the game
  int bomb_top;              // whole bombs held at most
  int medal_1000, medal_top;  // the chain's steps whose medals are worth 1,000 and the most (10,000)
};
const AchMemory *ach_memory(std::string_view game_id);

// The events the tracker can fire for a game (the list's events must be among them, and should be all of them).
std::vector<std::string> ach_tracker_events(std::string_view game_id);
// The leaderboards it sends to: 1 the credit's score, 1 + N the score as stage N is cleared.
std::vector<uint32_t> ach_tracker_boards(std::string_view game_id);

// One thing that happened, at the board frame it happened in (Machine::frame()).
struct AchHappening {
  std::string event;   // an event name, or empty for a leaderboard value
  uint32_t board = 0;  // the leaderboard, for a value
  int32_t value = 0;
  uint64_t frame = 0;
};

class AchTracker {
 public:
  // A new board, a state loaded or a replay: what was read goes, and the credit in play (if any) is not one seen
  // from its start, so nothing that needs the whole credit or the whole stage fires for it.
  void reset(std::string_view game_id);
  // After each board frame: appends what happened in it to `out`.
  void after_frame(const ibara::Machine &m, std::vector<AchHappening> &out);

  bool known() const { return mem_ != nullptr; }
  // What was read after the last frame (for the self-test).
  struct Reading {
    int counter = 0;  // the stage counter
    int state = 0;    // player 1's state byte
    int lives = 0, bombs = 0, pieces = 0, medal = 0;
    uint32_t score = 0;
    int p2_state = 0;  // player 2's state byte
    int top = 0;       // the counter in the last stage (before the program sets it, the byte holds 0xEC)
    bool in_credit() const { return counter >= 2 && counter <= top; }
    static bool in_play(int s) { return s == 0xDC || s == 0xE0 || s == 0xA0; }
    bool playing() const { return in_credit() && in_play(state); }
    bool p2_playing() const { return in_credit() && in_play(p2_state); }
  };
  const Reading &now() const { return now_; }
  bool from_start() const { return from_start_; }  // the credit was followed from its coin
  bool counts() const;  // player 1 has played this credit and player 2 has not: what happens is fired and sent
  int continues() const { return continues_; }
  // What the game did, counting or not (for the self-test): the frame of the last boss beaten, stage ended and game
  // over, and how many.
  uint64_t boss_frame() const { return boss_frame_; }
  uint64_t stage_end_frame() const { return stage_end_frame_; }
  uint64_t game_over_frame() const { return game_over_frame_; }
  int bosses() const { return bosses_; }
  int stage_ends() const { return stage_ends_; }
  int game_overs() const { return game_overs_; }

 private:
  void read(const ibara::Machine &m, Reading &r) const;
  void fire(const char *event, uint64_t frame, std::vector<AchHappening> &out);
  void send(uint32_t board, uint32_t value, uint64_t frame, std::vector<AchHappening> &out) const;
  void stage_done(int stage, uint64_t frame, std::vector<AchHappening> &out);
  void credit_done(uint64_t frame, uint32_t score, std::vector<AchHappening> &out);  // the run without continuing ends

  const AchMemory *mem_ = nullptr;
  uint32_t player_ = 0, medal_step_ = 0;  // from the gadgets' table
  Reading now_;
  bool have_ = false;
  // The credit: followed from its coin; its continues; a miss or a bomb anywhere in it; its end sent.
  bool from_start_ = false, credit_miss_ = false, credit_bomb_ = false, credit_over_ = false, cleared_ = false;
  int continues_ = 0;
  std::vector<std::string> fired_;  // the events fired in this credit: each fires once a credit
  bool p1_seen_ = false, p2_seen_ = false;  // each player seen in play in this credit
  // The stage: followed from its start; a miss or a bomb in it.
  bool stage_seen_ = false, stage_miss_ = false, stage_bomb_ = false;
  uint64_t boss_frame_ = 0, stage_end_frame_ = 0, game_over_frame_ = 0;
  int bosses_ = 0, stage_ends_ = 0, game_overs_ = 0;
};

}  // namespace rg
