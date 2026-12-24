// The game's own lettering, set by the program (docs/spec/app.md, "Menus"; what was found, in docs/notes/findings.md,
// "The game's lettering"). The alphabets are cut from the player's ROM set with the rest of the menu's art (art.h);
// each glyph is drawn as the game drew it, at a whole-number scale with sharp pixels, tinted like the game tints its
// text. The faces lean, so letters are spaced row by row: each one is set as close to the one before as their ink
// allows, `gap` pixels apart at the nearest rows (allowing for the rows above and below); numerals that follow
// numerals stand in equal columns, as a score is set. A glyph the face's spec drops (games.h, GlyphDrop) is set that
// many rows below its cell, so the large face's p, q, g, y and j hang below the line; a line of such a face is
// `cell_height + descent` rows deep.
#pragma once
#include <SDL3/SDL.h>

#include <array>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "games.h"

namespace rg {

struct ArtImage;
struct ArtSet;

class GameType {
 public:
  struct Glyph {
    SDL_Rect src{};    // in the piece (upright): the cell's columns that hold ink, the whole cell's height
    int offset = 0;    // pixels (scale 1) from the pen to the left of `src`
    int advance = 0;   // pixels (scale 1)
    bool ink = false;  // false for a space
    bool numeral = false;
    int drop = 0;      // rows (scale 1) the glyph is set below its cell's place
    // Each row's first and last ink column, relative to src.x (-1: no ink in that row).
    std::array<int8_t, 32> left{}, right{};
    // The same for the glyph's bright ink only (its shaded edge pixels left out).
    std::array<int8_t, 32> core_left{}, core_right{};
  };

  GameType() = default;
  GameType(const GameType &) = delete;
  GameType &operator=(const GameType &) = delete;
  ~GameType() { release(); }
  void release();
  // Builds the faces `recipe` describes from the pieces cut into `set`. A face whose piece is missing is left out.
  void make(SDL_Renderer *r, const ArtSet &set, const ArtRecipe &recipe);

  bool ok(Face f) const;
  // Every code point of `utf8` has a glyph in `f` (a space counts as one).
  bool covers(Face f, std::string_view utf8) const;
  const Glyph *glyph(Face f, char32_t cp) const;
  int cell_height(Face f) const;
  // Rows from the cell's top to the capitals' top and to their foot (the baseline), at scale 1.
  int cap_top(Face f) const;
  int baseline(Face f) const;
  // Rows at scale 1 that a dropped glyph's ink reaches below the cell's foot (0 for a face with none).
  int descent(Face f) const;
  // Whether dropped glyphs are set lower (the default) or where the game keeps them, for the self-test's comparison.
  void use_drops(bool on) { drops_ = on; }
  bool drops() const { return drops_; }

  float width(std::string_view utf8, Face f, int k) const;
  // Draws `utf8` with the cell's top at `top`, starting at `x`, at the whole-number scale `k`, tinted by `tint`
  // (alpha included). Returns the x after the text. Characters `f` has no glyph for are skipped.
  float draw(std::string_view utf8, float x, float top, Face f, int k, SDL_FColor tint);
  // Where each glyph of `utf8` goes: its ink's left edge in pixels at scale 1 from the pen; and the whole width.
  struct Placed {
    const Glyph *g;
    int x;
  };
  std::vector<Placed> layout(std::string_view utf8, Face f, int *width = nullptr) const;
  // The same into `out` (emptied first), which keeps its room: width and draw lay out into one kept a thread, so
  // drawing words takes no memory once it has it.
  void layout(std::string_view utf8, Face f, int *width, std::vector<Placed> &out) const;

  // The piece's pixel (upright, 0xAARRGGBB) the faces were built from, for the self-test's check of what was drawn.
  uint32_t source_pixel(Face f, int x, int y) const;

 private:
  struct FaceData {
    bool ok = false;
    std::vector<uint32_t> px;  // the piece
    int piece_w = 0, piece_h = 0;
    SDL_Texture *tex = nullptr;
    int cell_h = 0, cap_top = 0, baseline = 0, gap = 0, space = 0, tab = 0, descent = 0;
    std::unordered_map<char32_t, Glyph> glyphs;
  };
  const FaceData &data(Face f) const { return faces_[static_cast<size_t>(f)]; }
  int drop_of(const Glyph &g) const { return drops_ ? g.drop : 0; }
  std::array<FaceData, 3> faces_;
  bool drops_ = true;
};

}  // namespace rg
