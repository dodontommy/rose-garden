// The game on screen (docs/spec/app.md, "The game on screen"): the upright 240 x 320 picture turned by the rotation
// setting, scaled (fit, whole number or stretch; sharp or smoothed), filtered (the board's scanlines, or an arcade
// monitor's lines, mask and glow, with a strength), brightened, with side panels beside it on a wide screen (off,
// plain, or the game's own art from the player's ROM set: side_art.h). The game and the program's preview of it on
// the Display page both draw through here.
#pragma once
#include <SDL3/SDL.h>

#include <cstdint>
#include <future>
#include <memory>
#include <vector>

#include "settings.h"
#include "side_art.h"

namespace rg {

struct ScreenLayout {
  // The picture before it is turned: `view` is where it lies on the target (turning about its centre puts it on
  // `footprint`), `vw` x `vh` its size in pixels (240 x 320 upright pixels scaled, both whole and even).
  SDL_FRect view{};
  SDL_FRect footprint{};
  int vw = 0, vh = 0;
  bool side = false;  // turned a quarter: the picture lies on its side
};

// Where the picture goes on a `w` x `h` target with these settings.
ScreenLayout layout_screen(const Settings &s, int w, int h);

class GameScreen {
 public:
  GameScreen() = default;
  GameScreen(const GameScreen &) = delete;
  GameScreen &operator=(const GameScreen &) = delete;
  ~GameScreen() { release(); }
  void release();  // before the renderer goes

  // Draws the screen as the player sees it on the current render target (`w` x `h`): black, the side panels, and
  // `game` (the upright picture, 240 x 320, nearest-neighbour scaling) placed by layout_screen. Returns the layout.
  ScreenLayout draw(SDL_Renderer *r, SDL_Texture *game, const Settings &s, int w, int h);

  static constexpr int kGameW = 240, kGameH = 320;

  // The pictures the side panels' art is composed from (the menus' art, cut from the ROM set), or null: plain
  // panels until they are there.
  void set_art(std::shared_ptr<const ArtSet> set);
  // The side panels' art is composed on a worker thread (plain panels stand in until it is there), and the last few
  // sizes are kept. Whether the art the last draw wanted is still being made; and waiting until it is made.
  bool art_pending() const;
  void finish_art(SDL_Renderer *r);
  // How the art the last draw showed was made (its pixels left out), or null if it showed none.
  const SidePanelArt *shown_art() const;

 private:
  SDL_Texture *target(SDL_Renderer *r, SDL_Texture *&tex, int w, int h, SDL_ScaleMode mode);
  void make_mask(SDL_Renderer *r, const Settings &s, int vw, int vh);
  void draw_panels(SDL_Renderer *r, const Settings &s, const ScreenLayout &l, int w, int h);
  void collect_art(SDL_Renderer *r, bool wait);  // takes finished art, and starts the art wanted

  SDL_Texture *view_ = nullptr;  // the picture, scaled and filtered, before it is turned
  SDL_Texture *big_ = nullptr;   // the picture at a whole-number scale, then smoothed down to the view
  SDL_Texture *glow_ = nullptr;  // the picture small, for the arcade monitor's glow
  SDL_Texture *mask_ = nullptr;  // the filter, multiplied over the view
  int mask_w_ = 0, mask_h_ = 0, mask_strength_ = -1;
  Filter mask_filter_ = Filter::kOff;
  // The side panels' art, both panels side by side: made, by size, newest last; and being made.
  struct Art {
    SidePanelArt info;  // its pixels are in the texture
    SDL_Texture *tex;
  };
  const Art *art_for(int lw, int rw, int h) const;
  std::shared_ptr<const ArtSet> set_;
  std::vector<Art> art_;
  int want_l_ = 0, want_r_ = 0, want_h_ = 0;
  bool shown_ = false;  // the last draw showed art
  std::future<SidePanelArt> job_;
};

}  // namespace rg
