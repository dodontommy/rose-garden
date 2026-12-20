// The program's own screens before the game runs: the message screen (no ROM set yet, a ROM set that cannot be
// played, the set being read). Plain colour and type in the menus' layout (docs/spec/app.md, "Menus": before the
// ROM set is supplied the menu uses no art): the poster's crimson sky, its grey-teal band carrying the title.
#pragma once
#include <SDL3/SDL.h>

#include <string>
#include <utility>
#include <vector>

#include "draw.h"
#include "games.h"
#include "text.h"

namespace rg {

struct Message {
  std::string title;                                    // in the band
  std::string context;                                  // a small line under the band (the set's path)
  std::vector<std::pair<std::string, std::string>> rows;  // a file and what is wrong with it
  std::vector<std::string> paragraphs;
  std::vector<std::pair<std::string, std::string>> keys;  // key cap, what it does
};

// Draws the screen filling `width` x `height`, `seconds` after it appeared (it eases in over the first second).
// Below the band the words are set smaller when needed so they end above the keys, and a long path is shortened in
// the middle. Returns true if everything was drawn whole in its place (false also without the fonts).
bool draw_message(SDL_Renderer *r, Text &text, Backdrop &backdrop, int width, int height, const Message &m,
                  float seconds);

// The screens' words.
Message no_rom_set_message();
// `game`: the game the set was taken for (null: Ibara), whose MAME set the lead names.
Message bad_rom_set_message(const std::string &set_path, const std::vector<std::pair<std::string, std::string>> &rows,
                            const GameDesc *game = nullptr);
Message reading_message(const std::string &set_path);

}  // namespace rg
