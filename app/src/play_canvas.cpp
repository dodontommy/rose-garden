#include "play_canvas.h"

#include <algorithm>
#include <cmath>

#include "ink_log.h"

namespace rg {

void PlayCanvas::release() {
  for (SDL_Texture **t : {&ground_, &side_}) {
    if (*t) SDL_DestroyTexture(*t);
    *t = nullptr;
  }
  w_ = h_ = 0;
  valid_ = false;
}

bool PlayCanvas::draw(SDL_Renderer *r, SDL_Texture *canvas, GameScreen &screen, Gadgets &gadgets, Text &text,
                      ArtTextures &art, const Settings &s, SDL_Texture *game, int w, int h, uint64_t now_ns,
                      uint64_t outer) {
  // Words measured by the self-test (ink_log.h) are measured as they are drawn: then every word is drawn.
  if (ink_log().on || w <= 0 || h <= 0) return false;
  if (w != w_ || h != h_) release();
  for (SDL_Texture **t : {&ground_, &side_}) {
    if (*t) continue;
    // As the canvas is (App::ensure_canvas): the same pixels come of the same drawing on either.
    *t = SDL_CreateTexture(r, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_TARGET, w, h);
    if (!*t) {
      release();
      return false;
    }
    SDL_SetTextureScaleMode(*t, SDL_SCALEMODE_NEAREST);
    SDL_SetTextureBlendMode(*t, SDL_BLENDMODE_NONE);
  }
  w_ = w;
  h_ = h;
  const ScreenLayout l = layout_screen(s, w, h);
  if (!screen.make_view(r, game, s, l)) {
    SDL_SetRenderTarget(r, canvas);
    return false;
  }
  const GadgetPlan plan = gadgets.plan(s, w, h);
  uint64_t key = outer;
  auto mix = [&key](uint64_t v) { key = (key ^ v) * 1099511628211ull + 0x9e3779b97f4a7c15ull; };
  mix(screen.ground_key(r, s, l, w, h));
  mix(gadgets.ground_key(plan));
  if (!valid_ || key != ground_key_) {
    SDL_SetRenderTarget(r, ground_);
    screen.draw_ground(r, s, l, w, h);
    gadgets.draw_ground(r, text, art, s, w, h);
    SDL_SetRenderTarget(r, side_);
    SDL_RenderTexture(r, ground_, nullptr, nullptr);
    drawn_.fill(false);
    valid_ = true;
    ground_key_ = key;
    ++grounds_;
  } else {
    gadgets.keep_plan(plan);
    gadgets.begin(r, text, art, plan, h);
    SDL_SetRenderTarget(r, side_);
  }
  // Each panel whose contents changed: its box put back from the ground, then drawn, inside its box.
  const auto boxes = plan.boxes();
  for (int i = 0; i < Gadgets::kPanels; ++i) {
    const SDL_FRect &b = boxes[static_cast<size_t>(i)];
    if (b.w <= 0) continue;
    const uint64_t k = gadgets.panel_key(i, plan, now_ns);
    if (drawn_[static_cast<size_t>(i)] && k == keys_[static_cast<size_t>(i)]) continue;
    const int x0 = std::clamp(static_cast<int>(std::floor(b.x)), 0, w), y0 = std::clamp(static_cast<int>(std::floor(b.y)), 0, h);
    const int x1 = std::clamp(static_cast<int>(std::ceil(b.x + b.w)), 0, w), y1 = std::clamp(static_cast<int>(std::ceil(b.y + b.h)), 0, h);
    if (x1 <= x0 || y1 <= y0) continue;
    const SDL_Rect clip{x0, y0, x1 - x0, y1 - y0};
    const SDL_FRect at{static_cast<float>(x0), static_cast<float>(y0), static_cast<float>(x1 - x0), static_cast<float>(y1 - y0)};
    SDL_RenderTexture(r, ground_, &at, &at);
    SDL_SetRenderClipRect(r, &clip);
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);  // as the frames before them leave it
    gadgets.draw_panel(i, plan, now_ns);
    SDL_SetRenderClipRect(r, nullptr);
    keys_[static_cast<size_t>(i)] = k;
    drawn_[static_cast<size_t>(i)] = true;
    ++panels_;
  }
  // The canvas: the side around the picture's place, then the picture over its place.
  SDL_SetRenderTarget(r, canvas);
  const float fx = l.footprint.x, fy = l.footprint.y, fr = l.footprint.x + l.footprint.w, fb = l.footprint.y + l.footprint.h;
  const float W = static_cast<float>(w), H = static_cast<float>(h);
  const SDL_FRect strips[4] = {{0, 0, fx, H}, {fr, 0, W - fr, H}, {fx, 0, fr - fx, fy}, {fx, fb, fr - fx, H - fb}};
  for (const SDL_FRect &st : strips)
    if (st.w > 0 && st.h > 0) SDL_RenderTexture(r, side_, &st, &st);
  screen.draw_view(r, s, l);
  return true;
}

}  // namespace rg
