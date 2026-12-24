// The gadgets' own screen (gadget_screen.h): the second window put where Settings > Gadgets > Gadget screen says, on
// a screen that is connected and is not the game's, and drawn only when what it shows changed.
#include <algorithm>

#include "app.h"
#include "app_parts.h"
#include "run_log.h"

namespace rg {

using namespace app_parts;

SDL_DisplayID App::gadget_target() const {
  if (settings_.gadget_screen.automatic) return 0;
  if (!game_ || !machine_ || mode_ == Mode::kMessage) return 0;  // before a ROM set it is not shown
  const int i = find_screen(settings_.gadget_screen, screens_);
  if (i < 0) return 0;
  const SDL_DisplayID id = screens_[static_cast<size_t>(i)].id;
  if (id == window_display()) return 0;  // the game's own screen: With the game
  return id;
}

SDL_Point App::gadget_screen_size() const {
  const int i = screen_index(gadget_on_);
  if (i < 0) return {0, 0};
  const ScreenInfo &s = screens_[static_cast<size_t>(i)];
  return {s.pixel_w(), s.pixel_h()};
}

DashScene App::gadget_scene() const {
  // In play, and paused (the gadgets as they stand); in the menus, the game's art alone.
  const bool play = mode_ == Mode::kGame || (mode_ == Mode::kMenu && ui_ && ui_->covers_game());
  return play ? DashScene::kGadgets : DashScene::kMenu;
}

void App::draw_gadget_screen(SDL_Renderer *r, Text &text, ArtTextures &art, int w, int h) {
  use_palette(palette_of(game_));
  const DashScene scene = gadget_scene();
  draw_dashboard_ground(r, art, w, h, scene);
  if (scene == DashScene::kGadgets) gadgets_.draw_dashboard(r, text, art, settings_, w, h, SDL_GetTicksNS());
}

void App::update_gadget_screen() {
  SDL_DisplayID target = gadget_target();
  // A window that could not be made there is not tried again each loop: only once the target changes.
  if (target != gadget_failed_) gadget_failed_ = 0;
  if (target && target == gadget_failed_) target = 0;
  if (target != gadget_on_) {
    const int i = screen_index(target);
    if (target && i >= 0) {
      const ScreenInfo &s = screens_[static_cast<size_t>(i)];
      if (!selftest_mode() || gadget_measure_) {
        const std::string e = gadget_window_.open(s, program_dir() / "assets" / "fonts", !selftest_mode());
        if (!e.empty()) {
          // No second window: they stay beside the game.
          warn(e);
          gadget_window_.close();
          gadget_failed_ = target;
          return;
        }
      }
      runlog::line("gadgets: on their own screen, " + screen_log(i + 1, s) +
                   (selftest_mode() && !gadget_measure_ ? " (made up: drawn, never shown)" : ""));
    } else {
      // Back beside the game: chosen so, the game moved onto their screen, or their screen gone.
      const bool gone = !settings_.gadget_screen.automatic && find_screen(settings_.gadget_screen, screens_) < 0;
      gadget_window_.close();
      runlog::line(std::string("gadgets: beside the game") +
                   (settings_.gadget_screen.automatic ? "" : gone ? " (their screen is not connected)" : ""));
      if (gone && gadget_on_ && game_) {
        show_note(tr(S::kGadgetScreenGone));
        audio_.ui(UiSound::kBack);
      }
    }
    gadget_on_ = target;
    gadgets_.set_away(gadget_on_ != 0);
    gadget_dirty_ = true;
    gadget_key_.clear();
    poke();
  }
  if (!gadget_on_) return;
  if (gadget_dirty_ && gadget_window_.is_open()) {
    // Its screen may have changed its size or place: the window fills it again (nothing moves when it has not).
    const int i = screen_index(gadget_on_);
    if (i >= 0) {
      const ScreenInfo &s = screens_[static_cast<size_t>(i)];
      int x = 0, y = 0, w = 0, h = 0;
      SDL_Window *win = SDL_GetWindowFromID(gadget_window_.id());
      if (win && SDL_GetWindowPosition(win, &x, &y) && SDL_GetWindowSize(win, &w, &h) &&
          (x != s.bounds.x || y != s.bounds.y || w != s.bounds.w || h != s.bounds.h))
        gadget_window_.open(s, {}, true);
    }
  }
  // What it shows. Drawn again only when that changed, and in play at most once a board frame.
  const DashScene scene = gadget_scene();
  const SDL_Point size = gadget_screen_size();
  const uint64_t frame = machine_ ? machine_->frame() : 0;
  std::string key = std::string(scene == DashScene::kGadgets ? "gadgets " : "menu ") + game_id() + " " +
                    (art_set_ ? "art " : "plain ") + std::to_string(size.x) + "x" + std::to_string(size.y);
  if (scene == DashScene::kGadgets) key += " " + gadgets_.shown_key(SDL_GetTicksNS());
  if (!gadget_dirty_ && key == gadget_key_) return;
  if (!gadget_dirty_ && scene == DashScene::kGadgets && frame == gadget_frame_ && !gadget_key_.empty()) return;
  // Its time on the processor read only for the self-test's measure (on Windows the first reading calibrates for 30 ms).
  const uint64_t t0 = SDL_GetTicksNS(), cpu0 = gadget_measure_ ? thread_cpu_ns() : 0;
  if (gadget_window_.is_open()) {
    gadget_window_.use_art(art_set_, game_ ? &game_->art : nullptr);
    SDL_Renderer *r = gadget_window_.renderer();
    int w = 0, h = 0;
    if (!gadget_window_.size(w, h)) return;
    SDL_SetRenderTarget(r, nullptr);
    draw_gadget_screen(r, gadget_window_.text(), gadget_window_.art(), w, h);
    SDL_RenderPresent(r);  // no vertical sync on this renderer: it does not wait
  } else if (selftest_mode() && size.x > 0 && size.y > 0) {
    // A made-up screen: drawn on the main renderer at its size, for the self-test to read back.
    float tw = 0, th = 0;
    if (gadget_tex_ && (!SDL_GetTextureSize(gadget_tex_, &tw, &th) || static_cast<int>(tw) != size.x ||
                        static_cast<int>(th) != size.y)) {
      SDL_DestroyTexture(gadget_tex_);
      gadget_tex_ = nullptr;
    }
    if (!gadget_tex_)
      gadget_tex_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_TARGET, size.x, size.y);
    if (!gadget_tex_) return;
    SDL_SetRenderTarget(renderer_, gadget_tex_);
    draw_gadget_screen(renderer_, text_, art_, size.x, size.y);
    SDL_SetRenderTarget(renderer_, nullptr);
  } else {
    return;
  }
  gadget_draw_ns_ = SDL_GetTicksNS() - t0;
  gadget_draw_cpu_ns_ = gadget_measure_ ? thread_cpu_ns() - cpu0 : 0;
  ++gadget_draws_;
  gadget_key_ = key;
  gadget_frame_ = frame;
  gadget_dirty_ = false;
}

}  // namespace rg
