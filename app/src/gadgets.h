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
#pragma once
#include <SDL3/SDL.h>

#include <array>
#include <cstdint>
#include <deque>
#include <string>
#include <string_view>
#include <vector>

#include "screen.h"
#include "settings.h"

namespace ibara {
class Machine;
}

namespace rg {

// The self-test's start for the gadgets (gadgets_selftest.cpp); the other starts number from 1 up.
constexpr int kGadgetSelftestPhase = 20;

class ArtTextures;
class Text;

// Where each game keeps what the gadgets read, found and verified in its program (docs/notes/findings.md, "The
// game's frame counter"). A game without a row has no gadgets that need its memory.
struct GadgetMemory {
  const char *game;        // GameDesc::id
  uint32_t frame_counter;  // work RAM: 32 bits, big-endian; +1 for each frame the game's main loop finishes
};
const GadgetMemory *gadget_memory(std::string_view game_id);
// The counter's value in `m`'s work RAM, or 0 when `mem` is null.
uint32_t read_frame_counter(const ibara::Machine &m, const GadgetMemory *mem);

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
  SDL_FRect speed{}, inputs{};  // empty (w 0) when not shown
  SDL_FRect column[2]{};        // the room beside the game, left and right
  bool shown() const { return speed.w > 0 || inputs.w > 0; }
};
// `inputs_rows`: player rows the input display holds (1, or 2 when two play).
GadgetPlan plan_gadgets(const Settings &s, int w, int h, int inputs_rows = 1);

class Gadgets {
 public:
  // A new board (power-on, a replay's board): what was read of the old one goes.
  void reset(std::string_view game_id);
  // After each board frame.
  void after_frame(const ibara::Machine &m, uint64_t now_ns);
  // Draws them over the screen as shown on the current target, `w` x `h`, beside the game as `s` places it. Returns
  // the plan drawn.
  GadgetPlan draw(SDL_Renderer *r, Text &text, ArtTextures &art, const Settings &s, int w, int h, uint64_t now_ns);

  const SpeedMeter &speed() const { return speed_; }
  bool reads_memory() const { return mem_ != nullptr; }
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
  GadgetPlan last_;
};

}  // namespace rg
