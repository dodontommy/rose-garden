// The screen in play, drawn again only where it changed (the light-frame task; findings.md, "The program around the
// board"). What GameScreen::draw and Gadgets::draw put on the canvas, the same pixels, in fewer calls:
//   - the ground: black, the side panels (their art), the gadgets' columns dimmed and each panel's shadow, ground and
//     frame. Kept in a texture of the canvas's size, drawn again only when what it is made of changes (its keys:
//     GameScreen::ground_key, Gadgets::ground_key and the caller's);
//   - the side: the ground with each panel's contents on it. A panel is drawn again only when its key changes
//     (Gadgets::panel_key: every value it shows): its box is first put back from the ground, then its contents drawn,
//     held inside the box;
//   - the canvas: the side around the picture's place, then the picture (GameScreen::make_view, draw_view), which
//     covers its place whole.
// That is the same as drawing it all each frame as long as a panel draws only inside its box and the gadgets draw
// nothing over the picture: the self-test's light-frame step holds the two pixel for pixel over a played stretch.
#pragma once
#include <SDL3/SDL.h>

#include <array>
#include <cstdint>

#include "gadgets.h"
#include "screen.h"

namespace rg {

class ArtTextures;
class Text;

class PlayCanvas {
 public:
  PlayCanvas() = default;
  PlayCanvas(const PlayCanvas &) = delete;
  PlayCanvas &operator=(const PlayCanvas &) = delete;
  ~PlayCanvas() { release(); }
  void release();  // before the renderer goes
  // Everything drawn again at the next draw (the language, the palette or the art changed under it).
  void forget() { valid_ = false; }

  // Draws the screen in play onto `canvas` (`w` x `h`), which is left the render target: as screen.draw(game) then
  // gadgets.draw would. `outer`: whatever else the ground depends on (the palette). Returns false, having drawn
  // nothing, where it cannot keep its textures: the caller then draws it the plain way.
  bool draw(SDL_Renderer *r, SDL_Texture *canvas, GameScreen &screen, Gadgets &gadgets, Text &text, ArtTextures &art,
            const Settings &s, SDL_Texture *game, int w, int h, uint64_t now_ns, uint64_t outer);

  // Counts since the start, for the self-test: grounds drawn, panels drawn.
  uint64_t grounds() const { return grounds_; }
  uint64_t panels() const { return panels_; }

 private:
  SDL_Texture *ground_ = nullptr, *side_ = nullptr;
  int w_ = 0, h_ = 0;
  bool valid_ = false;
  uint64_t ground_key_ = 0;
  std::array<uint64_t, Gadgets::kPanels> keys_{};
  std::array<bool, Gadgets::kPanels> drawn_{};
  uint64_t grounds_ = 0, panels_ = 0;
};

}  // namespace rg
