// What the program draws itself: the palette taken from the game's 2005 arcade poster (docs/spec/app.md, "Menus"),
// shapes, and the backdrop used before any of the game's art is available.
#pragma once
#include <SDL3/SDL.h>

#include <cstdint>
#include <vector>

namespace rg {

// 0xRRGGBB with an alpha.
constexpr SDL_FColor rgb(uint32_t hex, float a = 1.0f) {
  return {static_cast<float>((hex >> 16) & 0xff) / 255.0f, static_cast<float>((hex >> 8) & 0xff) / 255.0f,
          static_cast<float>(hex & 0xff) / 255.0f, a};
}

namespace palette {
constexpr uint32_t kCrimson = 0x9e1b32;
constexpr uint32_t kDeepCrimson = 0x4a0a18;
constexpr uint32_t kNavy = 0x141c40;
constexpr uint32_t kDeepNavy = 0x0a0e22;
constexpr uint32_t kPaleRose = 0xf3d8de;
constexpr uint32_t kViolet = 0x7d5ca3;
constexpr uint32_t kCream = 0xf4ead5;
constexpr uint32_t kGold = 0xe3b45c;
constexpr uint32_t kTeal = 0x6e8b8e;  // the poster's grey-teal band: carries titles and the selected item
constexpr uint32_t kTealDark = 0x56716f;
}  // namespace palette

void fill_rect(SDL_Renderer *r, const SDL_FRect &rect, SDL_FColor c);
void fill_gradient_v(SDL_Renderer *r, const SDL_FRect &rect, SDL_FColor top, SDL_FColor bottom);
void fill_gradient_h(SDL_Renderer *r, const SDL_FRect &rect, SDL_FColor left, SDL_FColor right);
void fill_rounded(SDL_Renderer *r, const SDL_FRect &rect, float radius, SDL_FColor c);
// The outline of a rounded rectangle, `width` wide, inside `rect`.
void stroke_rounded(SDL_Renderer *r, const SDL_FRect &rect, float radius, float width, SDL_FColor c);
void fill_circle(SDL_Renderer *r, float cx, float cy, float radius, SDL_FColor c);
// A soft round light: `c` at the centre fading to nothing at `radius`.
void fill_glow(SDL_Renderer *r, float cx, float cy, float radius, SDL_FColor c);
void thick_line(SDL_Renderer *r, float x0, float y0, float x1, float y1, float width, SDL_FColor c);
// An arc of a ring from angle a0 to a1 (radians, clockwise from +x on screen).
void stroke_arc(SDL_Renderer *r, float cx, float cy, float radius, float width, float a0, float a1, SDL_FColor c);

float ease_out_cubic(float t);

// The art of a side panel beside the playfield, drawn by the program in the poster's terms (no picture of the
// game's): a crimson sky with dark cloud, one huge pale rose shading to violet on a navy stem, the grey-teal band
// across it and navy ground with warm gold light low toward the playfield. `w` x `h` pixels, 0xXXRRGGBB, the edge
// that meets the playfield on the right.
std::vector<uint32_t> side_panel_art(int w, int h);

// The crimson sky of the poster made by the program: a crimson-to-navy gradient with dark drifting cloud, a soft
// pale-rose bloom and warm gold light low in the frame. Made once for each output size.
class Backdrop {
 public:
  Backdrop() = default;
  Backdrop(const Backdrop &) = delete;
  Backdrop &operator=(const Backdrop &) = delete;
  ~Backdrop() { release(); }
  void release();  // before the renderer goes
  void draw(SDL_Renderer *r, int width, int height, float alpha = 1.0f);

 private:
  SDL_Texture *texture_ = nullptr;
  int width_ = 0, height_ = 0;
};

}  // namespace rg
