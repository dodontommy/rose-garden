// Keyboard and gamepads to the board's buttons (docs/spec/app.md, "Controls"), with the default bindings.
//
// Keyboard, player 1: arrows, Z / X / C / V for buttons 1-4 (also Left Ctrl, Space, Left Shift for 1, 3, 4 as in
// MAME; not Left Alt, which Alt+Tab and Alt+Enter would press), 1 start, 5 coin. Player 2: R F D G for up, down, left, right, A / S / Q / W for buttons 1-4, 2 start,
// 6 coin. 9 is the service coin and F2 the test switch.
// Gamepads: the first one plugged in is player 1, the second player 2. D-pad or left stick, south / east / west /
// north face buttons for buttons 1-4 (A B X Y on an Xbox pad), Start for start, Back (View, Select, Share, Minus)
// for a coin; left stick click is the service coin. The guide button and right stick click open the menu (app.cpp),
// as Esc does on the keyboard; the test switch is F2, or Settings > Game > Operator menu.
#pragma once
#include <SDL3/SDL.h>

#include <array>
#include <string>
#include <vector>

#include "machine.h"

namespace rg {

class Input {
 public:
  Input() = default;
  Input(const Input &) = delete;
  Input &operator=(const Input &) = delete;
  ~Input() { close(); }
  void close();  // before SDL quits

  // Takes the events it cares about: keys, and pads coming and going. Returns true if it used the event.
  bool handle(const SDL_Event &e);
  // Lets go of every key, as when the window loses focus.
  void release_keys() { keys_.fill(false); }

  // The board's buttons as the bindings give them now.
  std::array<bool, static_cast<size_t>(ibara::Button::count)> buttons() const;
  // Sets the board's buttons: the player's when `live` (the game is on screen), else none; buttons the program
  // presses itself (press()) either way.
  void apply(ibara::Machine &m, bool live) const;
  // The program presses a button itself (starting a credit for the player, opening the test menu).
  void press(ibara::Button b, bool down) { forced_[static_cast<size_t>(b)] = down; }
  void release_forced() { forced_.fill(false); }

  // The first pad's name, or empty.
  std::string pad_name() const;

  // Pads in use, in player order (null for a free slot).
  SDL_Gamepad *pad(int player) const { return players_[player].pad; }

  // Only virtual pads (the self-test's) are taken from now on, so the PC's own pads cannot change the run.
  void virtual_pads_only() { virtual_only_ = true; }

  // The key or pad button presses one of the board's buttons, or opens the menu, in play.
  static bool key_in_use(SDL_Scancode sc);
  static bool pad_in_use(SDL_GamepadButton b);

 private:
  struct Slot {
    SDL_JoystickID id = 0;
    SDL_Gamepad *pad = nullptr;
  };
  void add_pad(SDL_JoystickID id);
  void remove_pad(SDL_JoystickID id);

  std::array<bool, SDL_SCANCODE_COUNT> keys_{};
  std::array<bool, static_cast<size_t>(ibara::Button::count)> forced_{};
  std::array<Slot, 2> players_{};
  std::vector<SDL_Gamepad *> extra_;  // a third pad and more: opened, not bound
  bool virtual_only_ = false;
};

}  // namespace rg
