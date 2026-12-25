// The program's own screens before the game runs (no ROM set yet, a ROM set that cannot be played, the set being
// read, the file picker open), as an arcade board's self-check: a black screen, one small pixel face in capitals on a
// grid of characters (board_type.h), and the ROM check laid out as the board lays one out. The three games with how
// each one's set stands, then the set being read, each file by its socket with OK, MISSING or BAD beside it, and the
// keys along the foot. Nothing here is taken from a ROM: there is none yet.
#pragma once
#include <SDL3/SDL.h>

#include <string>
#include <utility>
#include <vector>

#include "board_type.h"
#include "games.h"
#include "romset.h"
#include "text.h"

namespace rg {

struct Message {
  struct Game {
    const GameDesc *game = nullptr;
    RomMark mark = RomMark::kMissing;  // kMissing: no set known for it
  };
  struct File {
    const RomFileSpec *spec = nullptr;
    RomMark mark = RomMark::kUnread;
    std::vector<std::string> notes;  // what was found instead
  };
  std::string title;
  bool fault = false;                                     // the title says what is wrong: in red
  std::string context;                                    // the set's path
  std::string inner;  // the zip inside it that was read as the set, in words ("Set found inside it: x.zip"), or ""
  std::vector<std::string> set_notes;                     // what is wrong with the set as a whole
  std::vector<Game> games;                                // in games()' order
  std::vector<File> files;                                // the set's, by socket; empty with no set
  std::vector<std::string> paragraphs;
  std::vector<std::pair<std::string, std::string>> keys;  // key, what it does
  std::string hint;                                       // what else can be done, under the keys

  // The files that are not right, "u24" for one, and the marks of the rest: for the log and the self-test.
  std::vector<const File *> faults() const;
};

// Draws the screen filling `width` x `height`. `waiting`: the system's file picker is open over it. Returns true if
// everything was drawn whole in its place.
bool draw_message(SDL_Renderer *r, Text &text, int width, int height, const Message &m, bool waiting);
// The grid that screen is set on: the largest scale at which everything it says stands a line to every second row;
// where even a smaller one (down to 48 rows) holds too little, that one, with lines left out and their count said.
BoardGrid message_grid(Text &text, int width, int height, const Message &m, bool waiting);
// A note for a moment (a pad come or gone) over the screen `m` is drawn as: in place of its head, across the grid's
// whole width (the head's row is the only one with no line above or below it).
void draw_board_note(SDL_Renderer *r, Text &text, int width, int height, const Message &m, bool waiting,
                     const std::string &note);

// The keys along the foot as a pad's buttons, for a pad in use: A for Enter (the zip), Y for F (a folder), X for Tab
// (the language), B for Esc (quit). App::pump_events answers them so.
void use_pad_keys(Message &m);

// The screens' words. `sets`: how each game's set stands (games()' order; none given: no set for any).
Message no_rom_set_message(const std::vector<RomMark> &sets = {});
// `game`: the game the set was taken for (null: Ibara), whose MAME set the lead names.
// `inner`: the zip inside the one given that was read as the set (RomSetResult::inner), or "".
Message bad_rom_set_message(const std::string &set_path, const std::vector<RomProblem> &problems,
                            const GameDesc *game = nullptr, const std::vector<RomMark> &sets = {},
                            const std::string &inner = {});
// `game` null: which game's set it is is not known yet.
Message reading_message(const std::string &set_path, const GameDesc *game = nullptr, const RomMarks &files = {},
                        const std::vector<RomMark> &sets = {}, const std::string &inner = {});

}  // namespace rg
