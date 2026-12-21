// A game's achievements and leaderboards: the list RecompLauncher hosts (Recomp Achievements' format version 1,
// docs/SPEC.md in github.com/elripalda/RecompAchievements), kept in the repository as packaging/achievements/<game>.json
// and copied beside the program (assets/achievements/<game>.json), where the Records page reads its titles. The
// program only fires the list's events and sends its leaderboards' values; the launcher does the rest.
#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "json.h"

namespace rg {

struct AchDef {
  uint32_t id = 0;
  std::string title, description, type, event, icon;  // icon: a built-in name, with ":colour" or not
  int points = 0;
  bool bonus = false;
};

struct BoardDef {
  uint32_t id = 0;
  std::string title, description, format;
  bool lower_is_better = false;
};

struct AchList {
  std::string game;  // the list's "game": the id the launcher knows the game by
  std::string versions;
  std::vector<AchDef> achievements;
  std::vector<BoardDef> boards;
  std::string problem;  // why it could not be read, or empty

  const AchDef *by_event(const std::string &event) const;
  const BoardDef *board(uint32_t id) const;
  int total_points() const;
};

// The file beside the program: <exe>/assets/achievements/<game id>.json.
std::filesystem::path ach_list_file(const std::string &game_id);

// Reads a list. A file that is not there or not JSON gives an empty list with `problem` set; one that breaks the
// format is read as far as it goes (ach_list_problems says how).
AchList load_ach_list(const std::filesystem::path &file);

// Every way `doc` breaks the hosted list's format: the fields each part must and may have, ids and events unique,
// points of the allowed values, a built-in icon, at least one `win`. Empty when it is a valid list.
std::vector<std::string> ach_list_problems(const json::Value &doc);

// The built-in icons and tile colours the format names.
const std::vector<std::string> &ach_icon_names();
const std::vector<std::string> &ach_icon_colours();

}  // namespace rg
