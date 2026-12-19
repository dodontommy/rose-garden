// What the program draws itself: the palette taken from the game's 2005 arcade poster (docs/spec/app.md, "Menus"),
// shapes, and the backdrop used before any of the game's art is available.
#pragma once
#include <SDL3/SDL.h>

#include <cstdint>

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

float ease_out_cubic(float t);

// The crimson sky of the poster made by the program: a crimson-to-navy gradient with dark drifting cloud, a soft
// pale-rose bloom and warm gold light low in the frame. Made once for each output size.
class Backdrop {
 public:
  Backdrop() = default;
  Backdrop(const Backdrop &) = delete;
  Backdrop &operator=(const Backdrop &) = delete;
  ~Backdrop() { release(); }
  void release();  // before the renderer goes
  void draw(SDL_Renderer *r, int width, int height);

 private:
  SDL_Texture *texture_ = nullptr;
  int width_ = 0, height_ = 0;
};

}  // namespace rg
