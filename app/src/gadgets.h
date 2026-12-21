// Gadgets beside the playfield (docs/plans/m4-feel.toml, "gadgets"): small information panels in the space beside
// the game, as M2's ShotTriggers ports have them, set in the game's own lettering and numerals (game_type.h) and the
// menus' colours, over the side panels' art, which dims further behind them.
//
// They only read the machine: nothing here presses a button, writes memory or marks a credit casual. They are drawn
// over the screen as shown (App::render), never into the board's own picture, so the native screenshot and a
// replay's end picture never hold them. They show in play and while a replay plays.
//
// - Speed: the game's speed now, as the share of the last second's board frames in which the game's own frame
//   counter advanced (it stands still while the board repeats a picture: slowdown), a short history of it, and the
//   program's pace by the clock in frames a second beside the board's 60.02.
// - Inputs: the stick and buttons as the game received them in the last frame (Machine::input_ports), player 2's
//   too once player 2 has pressed anything.
//
// And six from the game's own memory (gadgets_play.cpp, gadgets_versus.cpp), for a game whose addresses are found and
// verified (docs/notes/findings.md, "Rank, medals, items and bombs", "Bosses: health and time on screen" and "Score
// pace"); absent, not empty, for a game without them:
// - Rank: the game's rank as a number, and a graph of it over the whole credit, compressed as the credit grows.
// - Medal: what the next medal is worth, and the chain's step.
// - Items: what the next item carrier drops, from the game's drop order, and the drops after it.
// - Bombs: whole bombs and bomb pieces.
// - Boss: a boss's or mid-boss's health and its parts', and how long it has been on screen (boss_watch.h).
// - Score pace: the score against the best credit's at the same point, and that difference over the credit
//   (score_pace.h). It alone keeps a file: the best credit's curve.
#pragma once
#include <SDL3/SDL.h>

#include <array>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "boss_watch.h"
#include "score_pace.h"
#include "screen.h"
#include "settings.h"

namespace ibara {
class Machine;
}

namespace rg {

// The self-test's start for the gadgets (gadgets_selftest.cpp); the other starts number from 1 up.
constexpr int kGadgetSelftestPhase = 20;
constexpr int kPlayGadgetSelftestPhase = 21;  // the play gadgets' (gadgets_play_selftest.cpp)

class ArtTextures;
class Text;

// Where each game keeps what the gadgets read, found and verified in its program (docs/notes/findings.md, "The
// game's frame counter" and "Rank, medals, items and bombs"). A game without a row has no gadgets that need its
// memory; a row whose `rank` is 0 has no rank, medal, item or bomb gadget. Work RAM, big-endian.
struct GadgetMemory {
  const char *game;        // GameDesc::id
  uint32_t frame_counter;  // 32 bits; +1 for each frame the game's main loop finishes
  uint32_t rank = 0;       // 32 bits: the rank, LOWER is harder; play takes from it, a life lost adds to it
  uint32_t player = 0;     // player 1's block: +0x000 state (top byte), +0x253 lives, +0x256 bombs, +0x257 pieces,
                           // +0x270 score (32 bits)
  uint32_t medal_step = 0;   // byte: the chain's step, 0 to 18; the next medal is worth the step's score
  uint32_t item_scores = 0;  // 32 bits per item kind, 8 apart: where its steps are, 16 bytes each, +4 the score
  uint32_t item_pool = 0;    // the items in the air: kItemSlots of kItemSize bytes, +0 flags, +4 kind, +8 step
  uint32_t drop_order = 0;   // bytes: the carriers' drop codes, 0xFF after the last
  uint32_t drop_place = 0;   // byte per stage: where in the order the next carrier's code is
  uint32_t stage = 0;        // byte: the stage, from 0
  uint32_t enemies = 0;      // the enemy slots (boss_watch.h, EnemySlot)
  uint32_t stage_counter = 0;  // byte: 0 no credit, 1 the ship select, 2 the first stage and up
  static constexpr uint32_t kItemSlots = 0x140, kItemSize = 0x54;
  static constexpr uint32_t kPlayerSize = 0x280;  // player 2's block follows player 1's
  bool plays() const { return rank != 0; }
};
const GadgetMemory *gadget_memory(std::string_view game_id);
// Whether `game_id` has the gadgets read from play: rank, medal, items, bombs, boss and score pace.
bool gadget_play_known(std::string_view game_id);
// The counter's value in `m`'s work RAM, or 0 when `mem` is null.
uint32_t read_frame_counter(const ibara::Machine &m, const GadgetMemory *mem);

// What an item carrier's drop code gives (the game's item spawn, findings.md): the item's kind and its step or
// type, which a carrier picks by chance for one code (`sub_known` false).
struct GadgetDrop {
  int kind = 0;  // 0 shot, 1 option, 2 bomb piece, 3 medal, 4 shot level, 5 bomb, 6 extend, 7 bonus
  int sub = 0;
  bool sub_known = true;
};
GadgetDrop gadget_drop(uint8_t code, int medal_step);
// Its name as the gadget shows it, in capitals.
const char *gadget_item_name(int kind);

// What the play gadgets read after a board frame.
struct PlayReading {
  bool known = false;    // the game has the addresses
  bool in_play = false;  // player 1 is in a credit: on, hit or coming back
  bool out = false;      // player 1 is out: the state is 0
  bool p2_in_play = false;
  int stage_counter = 0;
  uint32_t rank_raw = 0;
  int rank = 0;  // as shown: (0x1000000 - raw) / 256, so it rises as the game gets harder
  int lives = 0, bombs = 0, pieces = 0;
  uint32_t score = 0;
  int medal_step = 0;        // 0 to 18
  uint32_t medal_value = 0;  // the next medal's score; 0 when not read
  int medals_out = 0;        // medals in the air
  int stage = 0, drop_place = 0;
  std::vector<uint8_t> next_codes;  // the next carriers' codes, the next first (up to 6)
  std::vector<int> items_out;       // each slot of the item pool: its kind while in the air, else -1
  std::vector<int> items_sub;       // and its step or type
};
PlayReading read_play(const ibara::Machine &m, const GadgetMemory *mem);
constexpr int kRankShift = 8;
constexpr int rank_shown(uint32_t raw) {
  return raw >= 0x1000000u ? 0 : static_cast<int>((0x1000000u - raw) >> kRankShift);
}

// The speed meter's model: fed once after every board frame.
class SpeedMeter {
 public:
  static constexpr int kWindow = 60;        // board frames: the last second
  static constexpr int kSampleEvery = 15;   // board frames between two points of the history
  static constexpr int kHistory = 48;       // points kept: twelve seconds
  void reset();
  // After a board frame: the game's frame counter as it stands now, and the clock (ns).
  void frame(uint32_t counter, uint64_t now_ns);
  // After a board frame of a game whose counter is not known: the clock alone (pace, no percentage).
  void clock(uint64_t now_ns);
  // Board frames in the window, and those in which the counter advanced.
  int frames() const { return static_cast<int>(advanced_.size()); }
  int advances() const;
  // The game's speed: advances over board frames, as a whole percentage (100 before any frame).
  int percent() const;
  // The speed at each history point, oldest first (0..100).
  const std::deque<uint8_t> &history() const { return history_; }
  // Board frames a second by the clock over the last two seconds; < 0 while not known (fewer than half a second of
  // frames, or the board stopped).
  double pace(uint64_t now_ns) const;

 private:
  std::deque<uint8_t> advanced_;
  std::deque<uint64_t> times_;
  std::deque<uint8_t> history_;
  uint32_t last_ = 0;
  bool have_last_ = false;
  int since_sample_ = 0;
};

// Where the gadgets go on a `w` x `h` screen with these settings, and why not when they do not.
struct GadgetPlan {
  enum class Off { kNone, kLayout, kAllOff, kRotated, kNoRoom };
  Off off = Off::kNone;
  GadgetLayout layout = GadgetLayout::kOff;  // as drawn: Compact when Full has no room
  bool fell_back = false;
  bool crowded = false;  // too many on one side: some there are not placed
  SDL_FRect speed{}, inputs{};  // empty (w 0) when not shown
  SDL_FRect rank{}, medal{}, items{}, bombs{}, boss{}, pace{};
  SDL_FRect column[2]{};        // the room beside the game, left and right
  bool shown() const {
    for (const SDL_FRect &b : boxes())
      if (b.w > 0) return true;
    return false;
  }
  // Every panel, shown or not, in the order they stack.
  std::array<SDL_FRect, 8> boxes() const { return {speed, inputs, rank, medal, items, bombs, boss, pace}; }
};
// `inputs_rows`: player rows the input display holds (1, or 2 when two play). `play_known`: the game has the rank,
// medal, item, bomb, boss and score pace gadgets (gadget_play_known); without them those are not placed.
GadgetPlan plan_gadgets(const Settings &s, int w, int h, int inputs_rows = 1, bool play_known = true);

class Gadgets {
 public:
  // A new board (power-on, a replay's board, a state loaded): what was read of the old one goes. The best credit's
  // curve is the one in `data`; `mark` is what the state loaded kept (mark()).
  void reset(std::string_view game_id, const std::filesystem::path &data, std::string_view mark = {});
  // After each board frame. `plain`: the credit may be kept as the best one (played, and not casual).
  void after_frame(const ibara::Machine &m, uint64_t now_ns, bool plain);
  // The player leaves the credit (the board goes): its score stands.
  void leave_credit() { pace_.leave(); }
  // What a save state keeps for them: where the stage and the boss on screen began by the game's frame counter.
  std::string mark() const;
  // An error with the best credit's curve, once.
  std::string take_problem() { return pace_.take_problem(); }
  // Draws them over the screen as shown on the current target, `w` x `h`, beside the game as `s` places it. Returns
  // the plan drawn.
  GadgetPlan draw(SDL_Renderer *r, Text &text, ArtTextures &art, const Settings &s, int w, int h, uint64_t now_ns);

  const SpeedMeter &speed() const { return speed_; }
  bool reads_memory() const { return mem_ != nullptr; }
  bool reads_play() const { return mem_ && mem_->plays(); }
  // The play gadgets' reading after the last frame, and the credit's rank.
  const PlayReading &play() const { return play_; }
  const RankHistory &rank_history() const { return history_; }
  // The self-test's: the play gadgets show `p` until the next board frame is read.
  void show_for_test(const PlayReading &p) { play_ = p; }
  BossWatch &boss() { return boss_; }
  // Where the last draw put the boss's own bar.
  const SDL_FRect &boss_bar() const { return boss_bar_; }
  ScorePace &pace() { return pace_; }
  uint32_t counter() const { return counter_; }
  // The ports as the game received them in the last frame: C, D (player 1), L (player 2), active low.
  const std::array<uint8_t, 3> &ports() const { return ports_; }
  bool two_players() const { return two_; }
  // What the last draw planned, and where it drew player `p`'s button `b` (0-3): its centre and radius.
  const GadgetPlan &last_plan() const { return last_; }
  bool button_at(int p, int b, float &x, float &y, float &radius) const;

 private:
  void draw_speed(const SDL_FRect &box, bool full, uint64_t now_ns);
  void draw_inputs(const SDL_FRect &box, bool full);
  // gadgets_play.cpp
  void draw_rank(const SDL_FRect &box, bool full);
  void draw_medal(const SDL_FRect &box, bool full);
  void draw_items(const SDL_FRect &box, bool full);
  void draw_bombs(const SDL_FRect &box, bool full);
  // gadgets_versus.cpp
  void draw_boss(const SDL_FRect &box, bool full);
  void draw_pace(const SDL_FRect &box, bool full);
  // A small word at the right end of the title band, on the title's foot.
  void band_right(const SDL_FRect &box, std::string_view s, bool full, SDL_FColor c);
  // The largest whole-number scale up to `k` at which `s` is no wider than `room`.
  int fit_k(std::string_view s, int face, int k, float room) const;
  // "--" in the numerals' place while no credit is in play.
  void waiting(const SDL_FRect &box, float top, int k);
  // The game's lettering at whole-number scale `k` (1080p; scaled with the screen), its cell's top at `top`; the
  // shipped face where the game's cannot set it. Returns the x after it.
  float type(std::string_view s, float x, float top, int face, int k, SDL_FColor c);
  float type_w(std::string_view s, int face, int k) const;
  float type_h(int face, int k) const;
  void header(const SDL_FRect &box, std::string_view title, float h);

  SDL_Renderer *r_ = nullptr;
  Text *text_ = nullptr;
  ArtTextures *art_ = nullptr;
  float u_ = 1;
  const GadgetMemory *mem_ = nullptr;
  SpeedMeter speed_;
  uint32_t counter_ = 0;
  std::array<uint8_t, 3> ports_{0xff, 0xff, 0xff};
  bool two_ = false;
  PlayReading play_;
  RankHistory history_;
  BossWatch boss_;
  SDL_FRect boss_bar_{};
  ScorePace pace_;
  bool was_in_play_ = false;
  GadgetPlan last_;
};

}  // namespace rg
