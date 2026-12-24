#include "gadget_screen.h"

#include <algorithm>
#include <cmath>

#include "draw.h"
#include "run_log.h"

namespace rg {

using namespace palette;

void draw_dashboard_ground(SDL_Renderer *r, const ArtTextures &art, int w, int h, DashScene scene) {
  const float W = static_cast<float>(w), H = static_cast<float>(h);
  const float u = std::min(W, H) / 1080.0f;
  SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
  fill_rect(r, {0, 0, W, H}, rgb(kBackNight));
  const bool menu = scene == DashScene::kMenu;
  if (SDL_Texture *sky = art.sky_soft()) {
    // The title's sky, the huge pale rose in the crimson sky, at the whole-number scale that covers the screen both
    // ways: a wide screen shows its band across the rose, an upright one the rose whole with the sky's sides cut.
    const int k = std::max(1, static_cast<int>(std::ceil(std::max(W, H) / 240.0f)));
    const float side = 240.0f * static_cast<float>(k);
    const float x0 = std::round((W - side) / 2), y0 = std::round((H - side) * (W > H ? 0.38f : 0.5f));
    const SDL_FRect dst{x0, y0, side, side};
    SDL_RenderTexture(r, sky, nullptr, &dst);
  }
  // The menus' night over it: in play deep, so the panels read at a glance and the screen stays calm beside the game;
  // in the menus lighter, the picture itself. The head and the foot darker still, as the menus' backdrop.
  fill_rect(r, {0, 0, W, H}, rgb(kNight, menu ? 0.58f : 0.70f));
  fill_gradient_v(r, {0, H * 0.62f, W, H * 0.38f}, rgb(kDusk, 0), rgb(kDusk, menu ? 0.70f : 0.80f));
  fill_gradient_v(r, {0, 0, W, H * 0.16f}, rgb(kShade, 0.45f), rgb(kShade, 0));
  if (!menu) return;
  // The logo, at the largest whole-number scale that keeps it within half the screen's width and a fifth of its
  // height, a little above the middle, with a soft shadow; nothing else, nothing to read.
  int lw = 0, lh = 0;
  SDL_Texture *logo = art.get("logo", &lw, &lh);
  if (!logo || lw <= 0 || lh <= 0) return;
  const int k = std::max(1, static_cast<int>(std::floor(std::min(W * 0.5f / static_cast<float>(lw),
                                                                 H * 0.2f / static_cast<float>(lh)))));
  const float dw = static_cast<float>(lw * k), dh = static_cast<float>(lh * k);
  const SDL_FRect dst{std::round((W - dw) / 2), std::round(H * 0.44f - dh / 2), dw, dh};
  // The poster's grey-teal band behind it, deep and faint across the whole screen, a thin light along its edges.
  const float band = std::round(dh + 72 * u), by = std::round(dst.y + dh / 2 - band / 2);
  const float rule = std::max(1.0f, std::round(2 * u));
  fill_gradient_v(r, {0, by, W, band}, rgb(kTealDark, 0.34f), rgb(kTealShadow, 0.42f));
  fill_rect(r, {0, by, W, rule}, rgb(kTealRule, 0.22f));
  fill_rect(r, {0, by + band - rule, W, rule}, rgb(kTealShadow, 0.6f));
  SDL_SetTextureColorModFloat(logo, 0, 0, 0);
  for (int i = 0; i < 8; ++i) {
    const float a = static_cast<float>(i) / 8 * 6.2831853f;
    SDL_SetTextureAlphaModFloat(logo, 0.06f);
    const SDL_FRect d{dst.x + std::cos(a) * 9 * u + 6 * u, dst.y + std::sin(a) * 9 * u + 14 * u, dw, dh};
    SDL_RenderTexture(r, logo, nullptr, &d);
  }
  SDL_SetTextureColorModFloat(logo, 1, 1, 1);
  SDL_SetTextureAlphaModFloat(logo, 0.92f);
  SDL_RenderTexture(r, logo, nullptr, &dst);
  SDL_SetTextureAlphaModFloat(logo, 1);
}

std::string GadgetWindow::open(const ScreenInfo &s, const std::filesystem::path &fonts, bool shown) {
  if (window_) {
    // Already open: onto the new screen, at its size.
    SDL_SetWindowPosition(window_, s.bounds.x, s.bounds.y);
    SDL_SetWindowSize(window_, s.bounds.w, s.bounds.h);
    SDL_SyncWindow(window_);
    on_ = s.id;
    return {};
  }
  // Borderless, a utility window (no task bar entry of its own), never focused or activated: the game keeps the
  // keyboard, the pads and the front. Placed on the screen's bounds as a plain window, not full screen, so nothing
  // the system does for a full-screen window (its own space, minimising when another is focused) touches it.
  const SDL_WindowFlags flags = SDL_WINDOW_BORDERLESS | SDL_WINDOW_UTILITY | SDL_WINDOW_NOT_FOCUSABLE |
                                SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN;
  const SDL_PropertiesID p = SDL_CreateProperties();
  SDL_SetStringProperty(p, SDL_PROP_WINDOW_CREATE_TITLE_STRING, "Rose Garden gadgets");
  SDL_SetNumberProperty(p, SDL_PROP_WINDOW_CREATE_X_NUMBER, s.bounds.x);
  SDL_SetNumberProperty(p, SDL_PROP_WINDOW_CREATE_Y_NUMBER, s.bounds.y);
  SDL_SetNumberProperty(p, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, std::max(1, s.bounds.w));
  SDL_SetNumberProperty(p, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, std::max(1, s.bounds.h));
  SDL_SetNumberProperty(p, SDL_PROP_WINDOW_CREATE_FLAGS_NUMBER, static_cast<Sint64>(flags));
  SDL_SetBooleanProperty(p, SDL_PROP_WINDOW_CREATE_FOCUSABLE_BOOLEAN, false);
  window_ = SDL_CreateWindowWithProperties(p);
  SDL_DestroyProperties(p);
  if (!window_) return std::string("cannot open the gadgets' window: ") + SDL_GetError();
  renderer_ = SDL_CreateRenderer(window_, nullptr);
  if (!renderer_) {
    const std::string e = std::string("cannot draw in the gadgets' window: ") + SDL_GetError();
    close();
    return e;
  }
  // Never waits for its screen's refresh: the game's loop goes on at the game's screen's pace alone.
  SDL_SetRenderVSync(renderer_, 0);
  if (std::string e = text_.init(renderer_, fonts); !e.empty()) runlog::warn(e + " (the gadgets' window)");
  on_ = s.id;
  if (shown) {
    // Shown without being activated: the game's window stays the one with the focus.
    const char *before = SDL_GetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN);
    const std::string keep = before ? before : "";
    SDL_SetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN, "0");
    SDL_ShowWindow(window_);
    if (before)
      SDL_SetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN, keep.c_str());
    else
      SDL_ResetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN);
  }
  return {};
}

void GadgetWindow::close() {
  art_.release();
  text_.release();
  art_set_.reset();
  if (renderer_) SDL_DestroyRenderer(renderer_);
  renderer_ = nullptr;
  if (window_) SDL_DestroyWindow(window_);
  window_ = nullptr;
  on_ = 0;
}

void GadgetWindow::use_art(const std::shared_ptr<const ArtSet> &set, const ArtRecipe *recipe) {
  if (!renderer_ || set == art_set_) return;
  art_set_ = set;
  if (set && recipe)
    art_.make(renderer_, *set, *recipe);
  else
    art_.release();
}

bool GadgetWindow::size(int &w, int &h) const {
  w = h = 0;
  return renderer_ && SDL_GetCurrentRenderOutputSize(renderer_, &w, &h) && w > 0 && h > 0;
}

}  // namespace rg
