// Keyboard and gamepads to the board's buttons (docs/spec/app.md, "Controls"), as the bindings say (controls.h).
//
// Pads: the first one plugged in is player 1's, the second player 2's (a pad a player chose takes that player's place
// whenever it is plugged in); a third waits and takes a place that comes free. Pads come and go while the program
// runs. A player's pad inputs work on that player's pad; the system's (service, test, pause, fast-forward,
// screenshot) on every pad. Esc on the keyboard and a pad's Guide button always open the menu (app.cpp).
//
// Rapid fire: while a rapid button is held its button is pressed for the first half of each 1 / rate seconds and let
// go for the second, counted in the board's frames from the moment it is pressed. Free play: Start puts a coin in
// first, then presses Start for the player.
#pragma once
#include <SDL3/SDL.h>

#include <array>
#include <map>
#include <string>
#include <vector>

#include "controls.h"
#include "machine.h"

namespace rg {

class Input {
 public:
  Input() = default;
  Input(const Input &) = delete;
  Input &operator=(const Input &) = delete;
  ~Input() { close(); }
  void close();  // before SDL quits

  // The bindings to use from now on.
  void set_controls(const Controls &c);
  const Controls &controls() const { return controls_; }

  // Takes the events it cares about: keys, pad axes, and pads coming and going. Returns true if it used the event.
  bool handle(const SDL_Event &e);
  // Lets go of every key, as when the window loses focus.
  void release_keys() { keys_.fill(false); }

  // Sets the board's buttons for the next frame: the player's when `live` (the game is on screen), else none;
  // buttons the program presses itself (press()) either way. Rapid fire and free play move on one frame.
  void apply(ibara::Machine &m, bool live);
  // The program presses a button itself (starting a credit for the player, opening the test menu).
  void press(ibara::Button b, bool down) { forced_[static_cast<size_t>(b)] = down; }
  void release_forced() { forced_.fill(false); }

  // Binding i is held now (a key, or an input on a pad it works on).
  bool held(int i) const;
  bool held(Sys s) const { return held(bind_index(s)); }
  // The event newly presses system binding `s`: a key going down, a pad button going down, an axis passing half its
  // travel. Call before handle() takes the event.
  bool presses(const SDL_Event &e, Sys s) const;
  // What the event newly presses, by name, for binding: a key (SDL's name; `pad` false) or a pad input. Empty when
  // it presses nothing. Call before handle() takes the event.
  std::string pressed_name(const SDL_Event &e, bool &pad) const;

  // Pads in use, in player order (null for a free slot).
  SDL_Gamepad *pad(int player) const {
    return player >= 0 && player < 2 ? players_[static_cast<size_t>(player)].pad : nullptr;
  }
  std::string pad_name(int player) const;
  std::string pad_guid(int player) const;
  SDL_GamepadType pad_type(int player) const;
  // The first pad's name, or empty.
  std::string pad_name() const;
  // The player whose pad has this id, or -1.
  int player_of_pad(SDL_JoystickID id) const;
  int waiting_pads() const { return static_cast<int>(extra_.size()); }
  // Player 1's pad becomes player 2's and the other way round.
  void swap_players();

  // Only virtual pads (the self-test's) are taken from now on, so the PC's own pads cannot change the run.
  void virtual_pads_only() { virtual_only_ = true; }

 private:
  struct Slot {
    SDL_JoystickID id = 0;
    SDL_Gamepad *pad = nullptr;
  };
  // A pad input resolved: a button, or an axis and the way it leans (+1, -1).
  struct PadInput {
    bool axis = false;
    int code = -1;
    int dir = 1;
  };
  void add_pad(SDL_JoystickID id);
  void remove_pad(SDL_JoystickID id);
  bool pad_input_held(SDL_Gamepad *pad, const PadInput &in) const;
  static PadInput resolve_pad(const std::string &name);
  static bool axis_on(int axis, int dir, int value);

  Controls controls_;
  std::array<std::vector<SDL_Scancode>, kBinds> keys_of_{};
  std::array<std::vector<PadInput>, kBinds> pad_of_{};

  std::array<bool, SDL_SCANCODE_COUNT> keys_{};
  std::array<bool, static_cast<size_t>(ibara::Button::count)> forced_{};
  std::array<Slot, 2> players_{};
  std::vector<SDL_Gamepad *> extra_;  // a third pad and more: opened, waiting for a place
  bool virtual_only_ = false;
  std::map<std::pair<SDL_JoystickID, int>, int> axis_;  // each pad axis's last value

  // Rapid fire: the frames each player's rapid buttons have been held. Free play: the frames since the player's
  // Start began a coin (-1: none), and whether Start was held the frame before.
  std::array<std::array<int, 4>, 2> rapid_frames_{};
  std::array<int, 2> free_play_at_{-1, -1};
  std::array<bool, 2> start_was_{};
};

}  // namespace rg
