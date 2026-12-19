// settings.toml in the data folder: every setting is read from it at start and written to it when it changes
// (docs/spec/app.md, "--data"). Global, with a [game.<id>] table for what a game keeps of its own.
#pragma once
#include <filesystem>
#include <string>

#include "strings.h"

namespace rg {

// How the picture is scaled to the screen (docs/spec/app.md, "The game on screen").
enum class Scaling { kFit, kInteger, kStretch };
// The monitor filter: none, the board's scanlines, or an arcade monitor's lines, mask and glow.
enum class Filter { kOff, kScanlines, kCrt };
enum class WindowMode { kWindowed, kBorderless, kExclusive };
// What fills the screen beside the playfield.
enum class SidePanels { kOff, kPlain, kArt };

struct Settings {
  // [general]
  Lang language = Lang::kEn;
  bool first_run_done = false;  // the first-start guide is shown once
  std::string last_game = "ibara";
  // [display]
  int rotation = 0;  // 0, 90, 180, 270: how far the picture is turned clockwise for a turned monitor
  Scaling scaling = Scaling::kFit;
  bool smoothing = false;  // sharp pixels by default
  Filter filter = Filter::kOff;
  int filter_strength = 60;  // percent, 10 to 100 in tens
  int brightness = 100;      // percent, 50 to 150 in fives
  WindowMode window = WindowMode::kBorderless;
  bool vsync = true;
  SidePanels side_panels = SidePanels::kArt;
  // [sound]
  int master_volume = 80;  // percent
  int latency_ms = 50;     // the sound kept queued: 30, 50, 80 or 120
  bool interface_sounds = true;
  // [controls]: the screenshot button, by SDL's names (SDL_GetScancodeName, SDL_GetGamepadStringForButton); an
  // empty name is no binding.
  std::string screenshot_key = "F12";
  std::string screenshot_pad = "misc1";  // the pad's Share or Capture button
  // [menu]: where the player was
  int title_index = 0;
  int settings_tab = 1;

  bool fullscreen() const { return window != WindowMode::kWindowed; }

  static constexpr int kLatencies[4] = {30, 50, 80, 120};
};

std::filesystem::path settings_path(const std::filesystem::path &data_dir);

// Reads settings.toml. A missing file gives the defaults; an unreadable line is skipped and named in `warning`.
Settings load_settings(const std::filesystem::path &data_dir, std::string &warning);

// Writes it whole, through a temporary file. Returns an error text, or an empty string.
std::string save_settings(const std::filesystem::path &data_dir, const Settings &s);

}  // namespace rg
