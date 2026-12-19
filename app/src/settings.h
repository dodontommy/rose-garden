// settings.toml in the data folder: every setting is read from it at start and written to it when it changes
// (docs/spec/app.md, "--data"). Global, with a [game.<id>] table for what a game keeps of its own.
#pragma once
#include <filesystem>
#include <string>

#include "strings.h"

namespace rg {

struct Settings {
  // [general]
  Lang language = Lang::kEn;
  bool first_run_done = false;  // the first-start guide is shown once
  std::string last_game = "ibara";
  // [display]
  int rotation = 0;  // 0, 90, 180, 270: how far the picture is turned clockwise for a turned monitor
  bool fullscreen = true;
  // [sound]
  int master_volume = 80;  // percent
  int latency_ms = 50;     // the sound kept queued: 30, 50, 80 or 120
  bool interface_sounds = true;
  // [menu]: where the player was
  int title_index = 0;
  int settings_tab = 1;

  static constexpr int kLatencies[4] = {30, 50, 80, 120};
};

std::filesystem::path settings_path(const std::filesystem::path &data_dir);

// Reads settings.toml. A missing file gives the defaults; an unreadable line is skipped and named in `warning`.
Settings load_settings(const std::filesystem::path &data_dir, std::string &warning);

// Writes it whole, through a temporary file. Returns an error text, or an empty string.
std::string save_settings(const std::filesystem::path &data_dir, const Settings &s);

}  // namespace rg
