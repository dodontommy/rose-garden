// What the self-test keeps while it drives one start of the program (app_selftest.cpp).
#pragma once
#include <SDL3/SDL.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "app.h"

namespace rg {

struct App::SelfTest {
  SelftestLog *log = nullptr;
  std::filesystem::path out;

  // The script: one stage at a time; a stage returns true when it is done.
  std::vector<std::function<bool()>> script;
  size_t stage = 0;
  uint64_t started_ns = 0;
  bool timed_out = false;
  uint64_t stage_frames = 0;  // loops spent in this stage
  bool waiting_for_art = true;
  bool hold_machine() const { return waiting_for_art; }

  SDL_JoystickID pad_id = 0;  // the virtual pad that presses fire and walks the menus
  SDL_Joystick *pad = nullptr;

  bool blank_at_start = false;
  bool boot_shot = false;
  // Sound: before the coin, and in the 300 frames after it.
  uint64_t loud_before_coin = 0, samples_after_coin = 0, loud_after_coin = 0;
  int peak_after_coin = 0;
  bool push_failed = false;

  std::optional<Eeprom> eeprom_at_start;  // what the machine started from
  std::optional<Eeprom> saved_at_exit;
  std::string save_error, settings_error;

  size_t art_pieces = 0;
  bool art_from_cache = false;
  std::string art_problem;
  ArtSet art_set;

  std::vector<uint8_t> title_rgb;  // the English title menu's picture, to compare the Japanese one with
  int title_w = 0, title_h = 0;
  uint64_t paused_frame = 0;
  // The last screenshot: the files written, and the board's picture it was taken of.
  std::filesystem::path shot_native, shot_shown;
  std::vector<uint32_t> shot_upright;
  // The display steps: the picture before a setting changed, to compare with after.
  std::vector<uint8_t> plain_rgb;
  // The screenshot button's rebinding, as seen at each stage.
  bool rebind_waiting = false, rebind_fits = false, rebind_refused = false, rebind_shot = false;
  int nav_selection = -1;
  bool entered_settings = false;

  ~SelfTest() {
    if (pad) SDL_CloseJoystick(pad);
    if (pad_id) SDL_DetachVirtualJoystick(pad_id);
  }
};

}  // namespace rg
