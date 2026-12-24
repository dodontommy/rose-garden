// The Practice page (docs/plans/m5, `practice-screen`): what the menus are told of practice and what the player chose
// there. The engine is practice.h; the program's side app_practice.cpp; the page ui_practice.cpp.
#pragma once
#include <SDL3/SDL.h>

#include <cstdint>
#include <string>
#include <vector>

#include "practice.h"

namespace rg {

// replay_seek.h's (not included here: the menus see only this).
enum class MomentKind : uint8_t;

// What the player chose on the page, remembered for each game ({data}/<game id>/practice.txt). The values of a
// stage's start are set whole: the page shows numbers, and the board holds those numbers when the credit begins.
struct PracticeChoice {
  int tab = 0;    // 0 from a stage or boss, 1 from your own run
  int entry = 0;  // the stage's start or boss: (stage - 1) * 2, + 1 for its boss
  int ship = 0, custom = 0;
  int lives = 0, bombs = 0, power = 0, options = 0, option_type = 0, medal = 0, shield = 0;
  uint32_t rank = 0;  // raw, as the game holds it (lower is harder)
  bool set = false;   // the values above were chosen for `entry` (else they are the usual ones, made when shown)
  std::string replay;  // the replay last taken over from, by its file's name
  uint64_t moment = 0;  // and the frame of its moment
};

// One stage's start or one boss, as the page shows it.
struct PracticeEntryView {
  int stage = 1;
  bool boss = false;
  SDL_Texture *picture = nullptr;  // upright 240 x 320, once made (null until then)
  bool picture_failed = false;     // it could not be made
  RankOffer offer;                 // the rank to offer there (practice.h)
  // The usual values there, which a fair try begins with: the game's own at a credit's start, the most of what a
  // player who got there has (shot power, options) further on.
  int lives = 0, bombs = 0, power = 0, options = 0, medal = 0, shield = 0;
};

// One moment of a replay (replay_seek.h), as the page lists it.
struct PracticeMomentView {
  uint64_t frame = 0;
  MomentKind kind{};
  int value = 0;
  int stage = 0;      // the stage it falls in (0: before the first)
  std::string label;  // "Stage 3 boss", "Life lost"
  std::string time;   // "3:12", where it falls in the replay
};

// One replay that can be taken over (practice replays are not listed: their start was chosen, not played).
struct PracticeReplayView {
  std::string name;  // its file's name
  std::string date, clock, length, stage;
  long long score = -1;
  bool casual = false;
};

struct PracticeView {
  bool known = false;  // practice knows the game running
  std::string game;
  int stages = 0, ships = 1, customs = 0, option_types = 0;
  int most_lives = 0, most_bombs = 0, most_power = 0, most_options = 0, most_medal = 0, most_shield = 0;
  bool has_bombs = false, has_power = false, has_options = false, has_medal = false, has_shield = false;
  bool power_by_items = false;  // Pink Sweets: the shot's power is raised by the game's own items (never lowered)
  // The rank's gauge: empty at `rank_top` (the easiest a credit begins with), full at 0. `own_gauge`: Black Label's,
  // which the game draws itself (blue to green to red); the others' as the gadgets draw it.
  uint32_t rank_top = 0xFFFFFF;
  bool own_gauge = false;
  std::vector<PracticeEntryView> entries;  // stage 1, its boss, stage 2, its boss...
  int pictures_made = 0;                   // of the entries
  bool ranks_reading = false;              // the player's replays are being read for their ranks
  int rank_replays = 0;                    // replays whose ranks are known
  // From your own run.
  std::vector<PracticeReplayView> replays;  // newest first
  int replay_open = -1;                     // the replay whose moments are listed (index into replays), or -1
  std::vector<PracticeMomentView> moments;
  bool moments_complete = false;
  float reached = 0;                // how far into the replay its moments are known, 0..1
  SDL_Texture *moment_picture = nullptr;  // the moment selected, as the board shows it there
  uint64_t moment_picture_for = 0;        // the frame it shows
  SDL_Texture *replay_picture = nullptr;  // the replay selected: the picture it ended on
  std::string run_problem;                // the replay cannot be opened, or empty
  // A start being made (a stage run on to its boss takes a while).
  bool preparing = false;
  float preparing_seconds = 0;
  std::string preparing_what;
  std::string problem;  // the last start could not be made: why
  // In practice.
  bool active = false;
  std::string what;    // "Stage 3 boss", "Take over at 2:14"
  int tries = 0;
  long long best = -1;  // the best score of this sitting's tries
  float prompt = 0;     // after a life lost: the moment's choice to start again, 1 down to 0 (0: none)
  std::string again_key;  // the Start again binding, as shown
};

// An entry's words: "Stage 3", "Stage 3 boss" (in the language shown).
std::string entry_label(int stage, bool boss);

}  // namespace rg
