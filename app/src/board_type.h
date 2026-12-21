// The type of the screens before a ROM set (screens.h): an arcade board's self-check screen. One small fixed-width
// pixel face in capitals, 7 x 7 dots in a cell of 8 x 8, drawn for this project (board_type.cpp holds every glyph; none
// comes from a ROM or from another font), at a whole-number scale on a grid of characters. What the face does not have
// (Japanese, accented letters in a path) comes from the shipped Noto Sans JP, one character to a cell of the same grid,
// each dot on or off. Three flat colours on black; nothing is blended.
#pragma once
#include <SDL3/SDL.h>

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "text.h"

namespace rg {

// The check screen's colours: words, a fault, a file that is right.
// GUESS: the boards' own check screens use these three at full strength (docs/notes/findings.md). The board keeps
// 5 bits a channel, so its full white is 0xf8, not 0xff.
enum class BoardInk { kWhite, kRed, kGreen };
constexpr std::array<uint32_t, 3> kBoardInk = {0xf8f8f8, 0xf80000, 0x00f800};

constexpr int kBoardCell = 8;  // a cell's side, in the face's dots

// The face's glyph for `c`: seven rows of seven, '#' a dot lit. Null when the face does not have it.
using BoardGlyph = std::array<const char *, 7>;
const BoardGlyph *board_glyph(char32_t c);

// The grid of characters over a picture of `width` x `height` at `scale` screen pixels a dot, in its middle.
struct BoardGrid {
  int scale = 1, cols = 0, rows = 0;
  int x = 0, y = 0;  // the first cell's corner
};
BoardGrid board_grid(int width, int height, int scale);

// `s` as the face sets it: capitals.
std::string board_text(std::string_view s);
// How many cells it takes: one a character.
int board_cells(std::string_view s);
// `s` broken into lines of at most `cells`, and `s` shortened in its middle to `cells`.
std::vector<std::string> board_wrap(const std::string &s, int cells);
std::string board_elide(const std::string &s, int cells);

// Puts words on the grid; draw() lays them down in flat rectangles.
class BoardPen {
 public:
  BoardPen(SDL_Renderer *r, Text &text, const BoardGrid &grid) : r_(r), text_(text), grid_(grid) {}
  // From cell `col`, `row` on. Returns the column after it.
  int put(int col, int row, const std::string &s, BoardInk ink);
  void draw();

 private:
  SDL_Renderer *r_;
  Text &text_;
  BoardGrid grid_;
  std::array<std::vector<SDL_FRect>, 3> dots_;  // by colour
};

}  // namespace rg
