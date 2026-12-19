// What the self-test keeps while it drives the program (app_selftest.cpp).
#pragma once
#include <SDL3/SDL.h>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "app.h"

namespace rg {

struct App::SelfTest {
  struct Step {
    std::string name;
    bool ok = false;
    std::string shot;  // file name in OUT, or empty
    std::string note;
  };
  std::filesystem::path out;
  std::vector<Step> steps;

  SDL_JoystickID pad_id = 0;  // the virtual pad that presses fire
  SDL_Joystick *pad = nullptr;

  bool blank_at_start = false;
  // Sound: before the coin, and in the 300 frames after it.
  uint64_t loud_before_coin = 0, samples_after_coin = 0, loud_after_coin = 0;
  int peak_after_coin = 0;
  bool push_failed = false;

  std::optional<Eeprom> saved_at_exit;
  std::string save_error;

  ~SelfTest() {
    if (pad) SDL_CloseJoystick(pad);
    if (pad_id) SDL_DetachVirtualJoystick(pad_id);
  }
};

}  // namespace rg
