// What the program draws itself: the palette taken from the game's 2005 arcade poster (docs/spec/app.md, "Menus"),
// shapes, and the backdrop used before any of the game's art is available.
#pragma once
#include <SDL3/SDL.h>

#include <cstdint>
#include <vector>

#include "palette.h"

namespace rg {

// 0xRRGGBB with an alpha.
constexpr SDL_FColor rgb(uint32_t hex, float a = 1.0f) {
  return {static_cast<float>((hex >> 16) & 0xff) / 255.0f, static_cast<float>((hex >> 8) & 0xff) / 255.0f,
          static_cast<float>(hex & 0xff) / 255.0f, a};
}

// The palette's roles (palette.h), as the game being shown fills them: read when drawn, so a menu drawn after the
// game changes is in the new game's colours.
namespace palette {
inline const uint32_t &kCrimson = palette_detail::now.crimson;
inline const uint32_t &kDeepCrimson = palette_detail::now.deep_crimson;
inline const uint32_t &kNavy = palette_detail::now.navy;
inline const uint32_t &kDeepNavy = palette_detail::now.deep_navy;
inline const uint32_t &kPaleRose = palette_detail::now.pale_rose;
inline const uint32_t &kViolet = palette_detail::now.violet;
inline const uint32_t &kCream = palette_detail::now.cream;
inline const uint32_t &kGold = palette_detail::now.gold;
inline const uint32_t &kTeal = palette_detail::now.teal;  // the band: carries titles and the selected item
inline const uint32_t &kTealDark = palette_detail::now.teal_dark;
inline const uint32_t &kTealLight = palette_detail::now.teal_light;
inline const uint32_t &kTealRule = palette_detail::now.teal_rule;
inline const uint32_t &kTealShadow = palette_detail::now.teal_shadow;
inline const uint32_t &kTealInk = palette_detail::now.teal_ink;
inline const uint32_t &kNight = palette_detail::now.night;
inline const uint32_t &kBackNight = palette_detail::now.back_night;
inline const uint32_t &kStepsNight = palette_detail::now.steps_night;
inline const uint32_t &kDusk = palette_detail::now.dusk;
inline const uint32_t &kShade = palette_detail::now.shade;
inline const uint32_t &kPlate = palette_detail::now.plate;
inline const uint32_t &kPanelTop = palette_detail::now.panel_top;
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

// The ground before any of the game's art is there (no ROM set yet, or while its art is being cut): plain colour in
// the poster's terms, crimson high into navy at the foot with warm gold light low in the frame. No picture: nothing
// the program draws stands in for the game's art. Made once for each output size.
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
  Palette made_with_ = kIbaraPalette;  // made again when the palette changes
};

}  // namespace rg
