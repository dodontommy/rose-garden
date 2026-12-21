// The boss gadget's model (gadgets.h): which enemy is a boss or mid-boss, its health and its parts', and how long it
// has been on screen, all from the game's enemy slots, with no table per boss (docs/notes/findings.md, "Bosses:
// health and time on screen").
//
// The game keeps no time-out counter that could be shown (each boss's handler has a clock and limits of its own), so
// this counts up: the game's own frames since the boss came, which stand still in slowdown and while the board does.
#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ibara {
class Machine;
}

namespace rg {

struct GadgetMemory;

// One of the game's enemy slots as it stands after a frame.
struct EnemySlot {
  static constexpr uint32_t kSlots = 192;  // in all three games; how a slot is laid out: gadgets.h, EnemyLayout
  uint32_t flags = 0;  // 0: the slot is free
  uint32_t kind = 0;   // which death handler: the enemies of one boss share it
  uint32_t score = 0;  // what it is worth
  int health = 0;
  int generation = 0;  // which enemy the slot has held; changes when it is used again
  int up = 0, across = 0;  // its place, from the playfield's foot and with 512 at the middle
  bool opened = false, body = false;  // as the game's own flags for them say (open, big)

  bool live() const { return (flags & 0x80000000u) != 0; }
  // Its damage goes to the enemy it is fixed to: its health is not its own.
  bool linked() const { return (flags & 0x4000u) != 0; }
  // A big one's body: what the ship's options hold on to. Ibara's and Black Label's bosses' cores all have it; Pink
  // Sweets' mid-boss's has not, so there any will do.
  bool big() const { return body; }
  // In the fight: drawn before the ground and met by shots (before it, a boss may pass under the scenery).
  bool fights() const { return (flags & 0x100u) != 0; }
  // A shot can hit it now.
  bool open() const { return opened; }
  bool in_field() const { return up >= 0 && up < 320 && across >= 392 && across < 632; }
  bool own() const { return live() && !linked() && health > 0; }
};
using EnemySlots = std::array<EnemySlot, EnemySlot::kSlots>;
// All free for a game whose slots are not known.
EnemySlots read_enemies(const ibara::Machine &m, const GadgetMemory *mem);

class BossWatch {
 public:
  // GUESS: what a boss's core and a part worth a bar score at least. In the credit played through all six stages
  // (findings.md) every boss's and mid-boss's core scores 50,000 or more and no other big enemy more than 40,000; the same
  // line parts those seen in Black Label's and Pink Sweets' first stages.
  static constexpr uint32_t kCoreScore = 50000, kPartScore = 10000;
  static constexpr int kFramesPerSecond = 60;

  enum class State {
    kNone,    // no boss yet in this credit
    kHere,    // one is on screen
    kBeaten,  // the last one's health reached zero
    kGone,    // the last one left with health to spare
  };
  struct Part {
    int slot = -1, generation = 0;
    uint32_t kind = 0, score = 0;
    int health = 0, top = 0;  // now, and the most it has had
  };

  void reset() { *this = BossWatch{}; }
  // After a board frame in a credit: the slots, and the game's frame counter.
  void frame(const EnemySlots &slots, uint32_t counter);

  State state() const { return state_; }
  const Part &core() const { return core_; }
  // Its parts that score on their own and can be hit now, in the slots' order.
  const std::vector<Part> &parts() const { return parts_; }
  // The game's frames since it came, held where they were once it is beaten or gone. Not known (`timed` false) when
  // the watch began with the boss already there.
  bool timed() const { return timed_; }
  uint32_t elapsed() const { return elapsed_; }

  // What a save state keeps, so that the clock and the bars go on after a load; `resume` before the first frame.
  std::string mark() const;
  void resume(std::string_view mark);

  // The self-test's: a boss as given.
  void show_for_test(State s, const Part &core, std::vector<Part> parts, uint32_t elapsed);

 private:
  void note_tops(const EnemySlots &slots);
  void take_parts(const EnemySlots &slots);

  struct Top {
    int generation = -1, top = 0;
    uint32_t kind = 0;
  };
  std::array<Top, EnemySlot::kSlots> tops_{};
  State state_ = State::kNone;
  Part core_;
  std::vector<Part> parts_;
  uint32_t from_ = 0, elapsed_ = 0;
  bool timed_ = false;
  bool have_ = false;                  // a frame has been read
  bool ended_ = false;                 // a boss's parts may outlive it: its kind makes no new one until they are gone
  uint32_t ended_kind_ = 0;
};

}  // namespace rg
