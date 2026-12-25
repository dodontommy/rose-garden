// Type: Noto Sans JP (regular and bold; Latin and Japanese) for the words, and Noto Serif JP SemiBold as the display
// face for titles (a high-contrast serif with Japanese, in keeping with the logo's brushed kanji and italic Latin),
// drawn with stb_truetype. Glyphs are rendered at the exact pixel size asked for and kept in one atlas texture, so
// text is crisp at any resolution.
#pragma once
#include <SDL3/SDL.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "stb_truetype.h"

namespace rg {

enum class Weight { kRegular, kBold, kDisplay };

// Text::wrap for any type: `width` measures a line.
std::vector<std::string> wrap_text(std::string_view utf8, const std::function<float(std::string_view)> &width,
                                   float max_width);

class Text {
 public:
  Text() = default;
  Text(const Text &) = delete;
  Text &operator=(const Text &) = delete;
  ~Text() { release(); }
  // Frees the atlas (before the renderer goes).
  void release();

  // Loads the fonts from `dir`. Returns an error text, or an empty string.
  std::string init(SDL_Renderer *renderer, const std::filesystem::path &dir);
  bool ok() const { return atlas_ != nullptr; }

  // `px` is the em size in pixels; `tracking` extra space after each character, in ems.
  float width(std::string_view utf8, Weight w, float px, float tracking = 0) const;
  // Draws with the baseline at `y`, starting at `x`. Returns the x after the text.
  float draw(std::string_view utf8, float x, float y, Weight w, float px, SDL_FColor color, float tracking = 0);
  // The code points of `utf8` the face has no glyph for (spaces and line breaks aside), as UTF-8; empty when it
  // covers them all.
  std::string missing_glyphs(std::string_view utf8, Weight w) const;
  float ascent(Weight w, float px) const;
  float descent(Weight w, float px) const;  // positive, below the baseline
  // The height of the face's capitals (an H's ink) at the size `px` is drawn at, in pixels.
  float cap_height(Weight w, float px) const;
  // The least size, in pixels, at which the face's capitals stand `cap` pixels high.
  float size_for_cap(Weight w, float cap) const;
  // Every size asked for is drawn and measured at the least at the one whose capitals stand `cap` pixels high (0: as
  // asked). The menus set it on a small screen (Ui::draw), so their smallest words stay readable there.
  void set_least_cap(float cap);
  float least_cap() const { return least_cap_; }
  // The size in pixels `px` is drawn at: as asked, or the least one.
  float shown_px(Weight w, float px) const { return static_cast<float>(size_of(w, px)); }

  // Breaks `utf8` into lines no wider than `max_width`: at spaces, and between Japanese characters (not before
  // closing punctuation or after opening punctuation).
  std::vector<std::string> wrap(std::string_view utf8, Weight w, float px, float max_width) const;

  // The character as dots, on or off, for the check screens' grid (board_type.h): a square of `em` x `em`, row by
  // row, one byte a dot. Null when the face has no glyph for it, or without the fonts.
  const std::vector<uint8_t> *cell_glyph(char32_t c, Weight w, int em);

 private:
  struct Face {
    std::vector<unsigned char> data;
    stbtt_fontinfo info{};
  };
  struct Glyph {
    SDL_FRect src{};
    float x0 = 0, y0 = 0;  // bitmap offset from the pen, pixels
    float advance = 0;     // unscaled units
    bool empty = true;
  };
  const Glyph &glyph(Weight w, int size, char32_t cp);
  const Face &face(Weight w) const { return faces_[static_cast<int>(w)]; }
  float scale(Weight w, int size) const;
  int size_of(Weight w, float px) const;  // the whole pixel size drawn for `px`, the least one given
  void reset_atlas();
  // The face's kerning for a pair and a character's advance, unscaled, each looked up once (they are read for every
  // character drawn or measured).
  int kern(Weight w, char32_t prev, char32_t cp) const;
  int advance(Weight w, char32_t cp) const;
  mutable std::unordered_map<uint64_t, int> kerns_, advances_;

  SDL_Renderer *renderer_ = nullptr;
  SDL_Texture *atlas_ = nullptr;
  Face faces_[3];
  std::unordered_map<uint64_t, Glyph> glyphs_;
  std::unordered_map<uint64_t, std::vector<uint8_t>> cells_;  // cell_glyph's; empty for a character not in the face
  int shelf_x_ = 0, shelf_y_ = 0, shelf_h_ = 0;
  float least_cap_ = 0;
  int least_size_[3] = {1, 1, 1};  // by weight: the size whose capitals stand least_cap_ high
  static constexpr int kAtlas = 2048;
};

}  // namespace rg
