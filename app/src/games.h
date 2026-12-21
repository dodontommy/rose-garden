// The games Rose Garden holds, one descriptor each (docs/spec/app.md, "The bar, and what is coming"): everything that
// tells one CV1000 game from another lives here, so adding a game adds a row, not code. Ibara is playable in this
// release, and Ibara Kuro Black Label and Pink Sweets with it: three cards on the game-select level.
#pragma once
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

#include "machine.h"
#include "palette.h"

namespace rg {

struct RomFileSpec {
  const char *name;  // as MAME names it
  size_t size;
  uint32_t crc;
};

// How the program takes a game's art from the player's own ROM set (docs/notes/findings.md, "The menu's art"): a
// private copy of the machine is run from power-on with a factory-fresh EEPROM, a fixed clock and these inputs, and
// at `capture_frame` each piece is cut out of the blitter's video RAM. The video RAM holds the board's pictures as
// the board draws them, on their side; a piece is turned upright (the 270 degree turn the screen gets) as it is cut.
struct ArtInput {
  uint32_t frame;
  ibara::Button button;
  uint32_t hold;
};

struct ArtPieceSpec {
  const char *name;
  int x, y, w, h;      // in video RAM, board orientation
  uint32_t filler;     // an opaque colour the game fills unused texture space with, dropped (0: none)
  float min_opaque;    // the share of opaque pixels a good cut has at least (a check that the art is there)
  int fade = 0;        // upright pixels over which a picture cut square at its left, right and top edges fades out
};

// The game's own lettering (docs/notes/findings.md, "The game's lettering"): an alphabet is a grid of equal cells in
// one of the art pieces (upright), one character code a cell, row by row, as the game itself keeps it.
enum class Face { kSmall, kLarge, kNumerals };

struct CodeSwap {
  char32_t code;   // the character code whose cell it is
  char32_t shows;  // what the game drew in that cell instead
};

// A glyph the program sets lower than its cell (docs/notes/findings.md, "The game's lettering"): the score table's
// face draws its p, q, g, y and j whole inside a 16-pixel cell, so as the game keeps them they stand on the line like
// capitals. Set `rows` lower (the pixels are not touched), their bodies meet the small letters' height and their tails
// hang below the line.
struct GlyphDrop {
  char32_t code;
  int rows;  // pixels at scale 1
};

struct TypeFaceSpec {
  Face face;
  const char *piece;
  int x, y;             // the first cell's top-left, upright, in the piece
  int cell_w, cell_h;
  int cols;             // cells a row
  char32_t first;       // the first cell's code
  int count;            // cells
  int space;            // a space's advance, pixels at scale 1
  int gap;              // pixels between two glyphs' ink, at scale 1
  bool shadow;          // the face carries its own black drop shadow (drawn as the game draws it)
  std::span<const CodeSwap> swaps;
  std::span<const GlyphDrop> drops = {};
};

// A game's picture on the game select (docs/notes/findings.md, "The game select's cards"): some of its own pieces laid
// one over the other in one frame, the same for every game, so the cards are even whatever shapes a game keeps its
// art in. The first layer covers the frame.
constexpr int kCardPictureW = 230, kCardPictureH = 224;
struct CardLayer {
  const char *piece;
  int x, y;  // the piece's top-left in the frame, upright pixels; what falls outside the frame is cut off
};

struct ArtRecipe {
  std::span<const ArtInput> inputs;
  uint32_t capture_frame = 0;
  std::span<const ArtPieceSpec> pieces;
  uint32_t version = 0;  // part of the cache's name: a change of recipe makes it again
  std::span<const TypeFaceSpec> faces;
  std::span<const CardLayer> card;
};

struct GameDesc {
  const char *id;         // the data folder's name for it, and settings' key
  const char *mame_set;   // MAME's set name
  const char *title_en;
  const char *title_ja;
  const char *subtitle_en;  // maker and year, as shown on its card
  const char *subtitle_ja;
  RomFileSpec files[4];   // in the order the machine takes them: program, NAND, sound low, sound high
  bool playable;          // false: recognised, played in a later release
  // What differs in the machine: MAME's idle-loop speedup (cv1k.cpp, init_ibara / init_pinkswts). The runner models
  // Ibara's (runner/cv1k_bus.cpp); a later game needs its own values passed in.
  uint32_t speedup_ram, speedup_pc;
  // The frame the board accepts a coin by, from power-on with a fresh EEPROM (the scenarios coin at 1500).
  uint32_t coin_ready_frame;
  // The amplifier's gain for its sound (audio.h), measured so that every game plays at the same loudness, as loud as
  // the loudest play in the scenarios allows (docs/notes/findings.md, "The sound's level").
  float sound_gain;
  ArtRecipe art;
  // The card's colours: accent (the selected item, rules) and the deep ground under its art.
  uint32_t accent, ground;
  // The menus' colours while this game is shown (palette.h); null: Ibara's.
  const Palette *palette = nullptr;
};

// The palette the menus take for `game` (Ibara's for none).
const Palette &palette_of(const GameDesc *game);

// Every game, playable first.
std::span<const GameDesc> games();
const GameDesc *game_by_id(std::string_view id);
const GameDesc &default_game();  // Ibara

}  // namespace rg
