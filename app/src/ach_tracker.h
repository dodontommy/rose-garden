// The achievement tracker: watches the board after each frame and turns the game's state into the list's events and
// leaderboard values, each at the frame the thing happens (docs/notes/findings.md, "Achievements and leaderboards" and
// "Achievements for Black Label and Pink Sweets").
//
// It only reads work RAM. Player 1's block, the stage, the medal chain, the shield, the items and the enemies are where
// the gadgets read them (gadget_memory, gadgets.h: each game's own row, found and verified in its program); what only
// the achievements need is in AchMemory, a row a game, with the events that game has. A game without a row fires
// nothing.
//
// Whether a frame counts (a plain credit, not a replay, a state loaded or slow motion) is the caller's business
// (achievements.h); the tracker reports what the game did.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "boss_watch.h"

namespace ibara {
class Machine;
}

namespace rg {

// What the achievements need of a game beside the gadgets' table: work RAM, big-endian, each found in the game's
// program and verified by behaviour (findings.md). An address or offset left 0 is one the game has not.
struct AchMemory {
  const char *game;                      // GameDesc::id
  int stages;                            // the last stage: its boss beaten ends the game
  const char *const *events = nullptr;   // the events of the game's own, beside each stage's clear (stage_N_clear)
  size_t event_count = 0;
  bool boss_events = false;              // and an event for each stage's boss (boss_N), not only the first's
  uint32_t boss_bonus = 0;               // a boss beaten adds this to the score in one frame; 0: told by its health
  uint32_t last_worth = 0;               // then: what the last boss's last form is worth in its slot
  int one_credit_mid = 3;                // the stage in the middle that has a one-credit achievement
  int bomb_top = 0;                      // whole bombs held at most
  int medal_1000 = 0, medal_top = 0;     // the chain's steps whose medals are worth 1,000 and the most (10,000)
  int power_top = 0;                     // the shot's highest level
  int endless_stock = 0;                 // so many ships in stock never go down: one lost there is not taken
  uint32_t score_marks[2] = {0, 0};      // the scores of score_1 and score_2's events (named by `score_events`)
  const char *score_events[2] = {"", ""};
  // Which of the game's modes the credit plays (a byte): 0 the ordinary one. The modes up to `mode_last` play the same
  // way and count, but only the ordinary one's scores are sent; a credit in any other counts for nothing.
  uint32_t mode = 0;
  int mode_last = 0;
  uint32_t rank = 0;    // Black Label's rank gauge, 32 bits: 0xFFFFFF empty, 0 full
  uint32_t grazes = 0;  // and its chain of grazed bullets, 32 bits in the player's block: the game shows a quarter of it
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

struct GadgetMemory;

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
    int counter = 0;  // the stage counter: 0 no credit, 1 the ship select, then the stage + 1
    int state = 0;    // player 1's state byte
    int lives = 0, bombs = 0, pieces = 0, medal = 0, power = 0;
    int charge = 0, speed = 0;  // Pink Sweets' shield (0 to 0x80) and the ship's speed (0 to 3)
    uint32_t score = 0;
    int p2_state = 0;  // player 2's state byte
    int top = 0;       // the counter in the last stage (Ibara's byte holds 0xEC before its program sets it)
    int mode = 0;
    int gauge = 0;   // Black Label's rank gauge: 0 empty to 255, 256 full
    int grazes = 0;  // and its graze chain as the game shows it, "+N"
    uint8_t on = 0xDC;  // the state of a ship in play, this game's
    bool in_credit() const { return counter >= 2 && counter <= top; }
    bool in_play(int s) const { return s == on || s == 0xE0 || s == 0xA0; }
    bool playing() const { return in_credit() && in_play(state); }
    bool p2_playing() const { return in_credit() && in_play(p2_state); }
  };
  const Reading &now() const { return now_; }
  bool from_start() const { return from_start_; }  // the credit was followed from its coin
  // Player 1 has played this credit and player 2 has not, in a mode that counts: what happens is fired and sent.
  bool counts() const;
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
  // A rose of Black Label's in the air: what it is worth, and where.
  struct Rose {
    bool live = false;
    int worth = 0, chain = 0, size = 0;  // the size: how many times its worth has doubled
    int up = 0, across = 0;
  };

  void read(const ibara::Machine &m, Reading &r);
  void read_roses(const ibara::Machine &m, std::vector<Rose> &out) const;
  void fire(const char *event, uint64_t frame, std::vector<AchHappening> &out);
  void send(uint32_t board, uint32_t value, uint64_t frame, std::vector<AchHappening> &out) const;
  void stage_done(int stage, uint64_t frame, std::vector<AchHappening> &out);
  void credit_done(uint64_t frame, uint32_t score, std::vector<AchHappening> &out);  // the run without continuing ends
  void boss_done(uint64_t frame, std::vector<AchHappening> &out);
  void watch_boss(const EnemySlots &slots, uint64_t frame, std::vector<AchHappening> &out);
  void own_events(const ibara::Machine &m, const Reading &p, const Reading &r, uint64_t frame,
                  std::vector<AchHappening> &out);

  const AchMemory *mem_ = nullptr;
  const GadgetMemory *play_ = nullptr;
  Reading now_;
  bool have_ = false;
  // Pink Sweets' stage byte reads 0 while the ship is still taking off, until it is set up (0xFF, for a frame).
  bool launching_ = false;
  uint64_t launch_frame_ = 0;
  // The credit: followed from its coin; its continues; a miss or a bomb anywhere in it; its end sent.
  bool from_start_ = false, credit_miss_ = false, credit_bomb_ = false, credit_over_ = false, cleared_ = false;
  int continues_ = 0;
  bool free_ship_ = false;  // a ship lost was not taken (AchMemory::endless_stock): from there no one-credit run
  std::vector<std::string> fired_;  // the events fired in this credit: each fires once a credit
  bool p1_seen_ = false, p2_seen_ = false;  // each player seen in play in this credit
  // The stage: followed from its start; a miss, a bomb or a full shield let go in it.
  bool stage_seen_ = false, stage_miss_ = false, stage_bomb_ = false, stage_shield_ = false;
  int shields_ = 0;  // the full shields let go in this credit
  // The boss in the fight, where a boss is told by its health: its cores in the frame before (health of their own, or
  // a second form's still waiting for it), a miss since it came, and whether the last stage's has one form behind it.
  struct Core {
    size_t slot = 0;
    int generation = 0;
    uint32_t kind = 0, worth = 0;
  };
  std::vector<Core> cores_;
  bool boss_here_ = false, boss_miss_ = false, boss_form_ = false;
  std::vector<Rose> roses_;
  uint64_t boss_frame_ = 0, stage_end_frame_ = 0, game_over_frame_ = 0;
  int bosses_ = 0, stage_ends_ = 0, game_overs_ = 0;
};

}  // namespace rg
