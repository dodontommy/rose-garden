// The Records page's facts (records_page.cpp), from the program: the game's achievement list, what this player has
// earned and their best scores (achievements.h).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace rg {

struct RecordsView {
  bool has_list = false;   // the game has an achievement list beside the program
  bool reporting = false;  // this run reports (started from the launcher, or the library's test mode)
  // Started by the launcher for another game: that game's id (only its achievements count in this session).
  std::string only_for;
  bool no_session = false;  // started by the launcher with no game named: none count in this session
  struct Entry {
    std::string title, description;
    std::string colour;  // the icon's tile colour as the list names it ("gold" when it names none)
    int points = 0;
    bool bonus = false;
    std::string earned;  // the day, as shown, or empty
  };
  std::vector<Entry> achievements;
  struct Board {
    std::string title, description;
    long long best = -1;  // -1: none sent yet
  };
  std::vector<Board> boards;
  int earned = 0, points = 0, points_total = 0;
};

}  // namespace rg
