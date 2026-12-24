// The gadgets' own screen (Settings > Gadgets > Gadget screen): with two or more screens connected, the gadgets can
// leave the game's side for a second window that fills another screen, borderless, with the game's art behind them
// and every gadget the player has switched on, larger and spread out (plan_dashboard, gadgets.h): a dashboard read at
// a glance from the corner of the eye. The game's own screen then shows its side art alone.
//
// The game comes first. The window never takes the keyboard or the focus (it cannot be focused or activated), is a
// utility window (not in the task bar as a second program), lies on its own screen so it covers nothing of the game,
// and is closed with the program. It has a renderer of its own with no vertical sync, so presenting it never waits for
// its screen; the program draws it at most once a board frame, and only when what it shows changed
// (App::update_gadget_screen). Under --selftest the screens are made up and no such window is made: the dashboard is
// drawn into a texture of the main renderer at the made-up screen's size instead, and read back from there.
#pragma once
#include <SDL3/SDL.h>

#include <filesystem>
#include <memory>
#include <string>

#include "art.h"
#include "displays.h"
#include "text.h"

namespace rg {

// What the gadgets' screen shows: the game's art and logo quietly (in the menus, nothing that needs reading), or the
// gadgets over the art (in play, and paused: as they stand).
enum class DashScene { kMenu, kGadgets };

// The dashboard's ground on the current target of `r`, `w` x `h`: the game's sky (smoothed, at a whole-number scale
// that covers the screen, never stretched) dimmed into the night of the menus, or plain night before the art is
// there; in kMenu the game's logo over it, large and quiet.
void draw_dashboard_ground(SDL_Renderer *r, const ArtTextures &art, int w, int h, DashScene scene);

// The second window on a real screen, its renderer, and the type and art drawn with that renderer.
class GadgetWindow {
 public:
  GadgetWindow() = default;
  GadgetWindow(const GadgetWindow &) = delete;
  GadgetWindow &operator=(const GadgetWindow &) = delete;
  ~GadgetWindow() { close(); }

  // Opens it on `s` (or moves it there), filling the screen. `fonts`: the type's folder. `shown`: show it (the
  // self-test's measuring keeps it hidden). Returns an error text, or an empty string.
  std::string open(const ScreenInfo &s, const std::filesystem::path &fonts, bool shown);
  void close();
  bool is_open() const { return window_ != nullptr; }
  SDL_WindowID id() const { return window_ ? SDL_GetWindowID(window_) : 0; }
  SDL_DisplayID on() const { return on_; }
  SDL_Renderer *renderer() const { return renderer_; }
  Text &text() { return text_; }
  ArtTextures &art() { return art_; }
  // The art for its renderer, made again when the set changes (null: none, plain night).
  void use_art(const std::shared_ptr<const ArtSet> &set, const ArtRecipe *recipe);
  // Its size in pixels now.
  bool size(int &w, int &h) const;

 private:
  SDL_Window *window_ = nullptr;
  SDL_Renderer *renderer_ = nullptr;
  Text text_;
  ArtTextures art_;
  std::shared_ptr<const ArtSet> art_set_;
  SDL_DisplayID on_ = 0;
};

}  // namespace rg
