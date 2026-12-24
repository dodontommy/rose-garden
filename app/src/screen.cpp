#include "screen.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <vector>

#include "art.h"
#include "draw.h"

namespace rg {

ScreenLayout layout_screen(const Settings &s, int w, int h) {
  ScreenLayout l;
  l.side = s.rotation == 90 || s.rotation == 270;
  // The footprint, the picture as it lands after turning, in the game's pixels.
  const int fw0 = l.side ? GameScreen::kGameH : GameScreen::kGameW, fh0 = l.side ? GameScreen::kGameW : GameScreen::kGameH;
  const float fit = std::min(static_cast<float>(w) / static_cast<float>(fw0), static_cast<float>(h) / static_cast<float>(fh0));
  int fw = 0, fh = 0;
  switch (s.scaling) {
    case Scaling::kFit:
      fw = static_cast<int>(std::floor(static_cast<float>(fw0) * fit + 1e-3f));
      fh = static_cast<int>(std::floor(static_cast<float>(fh0) * fit + 1e-3f));
      break;
    case Scaling::kInteger: {
      // Every pixel the same whole number of screen pixels (at least one, on a screen smaller than the game).
      const int k = std::max(1, static_cast<int>(std::floor(fit + 1e-4f)));
      fw = fw0 * k;
      fh = fh0 * k;
      break;
    }
    case Scaling::kStretch:
      fw = w;
      fh = h;
      break;
  }
  // Even sizes, so the picture turned a quarter about its centre still lands on whole pixels.
  fw = std::max(2, fw & ~1);
  fh = std::max(2, fh & ~1);
  l.vw = l.side ? fh : fw;
  l.vh = l.side ? fw : fh;
  const float fx = std::floor(static_cast<float>(w - fw) / 2), fy = std::floor(static_cast<float>(h - fh) / 2);
  l.footprint = {fx, fy, static_cast<float>(fw), static_cast<float>(fh)};
  const float cx = fx + static_cast<float>(fw / 2), cy = fy + static_cast<float>(fh / 2);
  l.view = {cx - static_cast<float>(l.vw / 2), cy - static_cast<float>(l.vh / 2), static_cast<float>(l.vw),
            static_cast<float>(l.vh)};
  // On a screen taller than wide, where more room is left above and below the picture than beside it.
  l.bands = h > w && h - fh > w - fw;
  if (l.bands) {
    l.band[0] = {0, 0, static_cast<float>(w), fy};
    l.band[1] = {0, fy + static_cast<float>(fh), static_cast<float>(w), static_cast<float>(h) - (fy + static_cast<float>(fh))};
  }
  return l;
}

void GameScreen::release() {
  for (SDL_Texture **t : {&view_, &big_, &glow_, &mask_}) {
    if (*t) SDL_DestroyTexture(*t);
    *t = nullptr;
  }
  for (const Art &a : art_)
    for (SDL_Texture *t : {a.tex, a.fig})
      if (t) SDL_DestroyTexture(t);
  art_.clear();
  if (job_.valid()) job_.wait();
  job_ = {};
  mask_w_ = mask_h_ = want_l_ = want_r_ = want_h_ = 0;
  want_bands_ = false;
  shown_ = false;
  mask_strength_ = -1;
}

void GameScreen::set_art(std::shared_ptr<const ArtSet> set) {
  if (set == set_) return;
  if (job_.valid()) job_.wait();
  job_ = {};
  for (const Art &a : art_)
    for (SDL_Texture *t : {a.tex, a.fig})
      if (t) SDL_DestroyTexture(t);
  art_.clear();
  set_ = std::move(set);
}

const GameScreen::Art *GameScreen::art_for(int lw, int rw, int h, bool bands) const {
  for (const Art &a : art_)
    if (a.info.left_w == lw && a.info.right_w == rw && a.info.h == h && a.info.bands == bands) return &a;
  return nullptr;
}

bool GameScreen::art_pending() const { return set_ && want_h_ > 0 && !art_for(want_l_, want_r_, want_h_, want_bands_); }

const SidePanelArt *GameScreen::shown_art() const {
  const Art *a = shown_ ? art_for(want_l_, want_r_, want_h_, want_bands_) : nullptr;
  return a && a->tex ? &a->info : nullptr;
}

void GameScreen::collect_art(SDL_Renderer *r, bool wait) {
  if (job_.valid() && (wait || job_.wait_for(std::chrono::seconds(0)) == std::future_status::ready)) {
    Art a{job_.get(), nullptr};
    // Beside the playfield the panels side by side; above and below it the bands stacked.
    const int w = a.info.bands ? a.info.h : a.info.left_w + a.info.right_w;
    const int th = a.info.bands ? a.info.left_w + a.info.right_w : a.info.h;
    // A set without the pictures gives no art: kept as such (plain panels), so it is not asked for again.
    if (a.info.ok()) {
      a.tex = SDL_CreateTexture(r, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STATIC, w, th);
      if (a.tex) {
        SDL_UpdateTexture(a.tex, nullptr, a.info.px.data(), w * 4);
        SDL_SetTextureScaleMode(a.tex, SDL_SCALEMODE_NEAREST);
        SDL_SetTextureBlendMode(a.tex, SDL_BLENDMODE_NONE);
      }
      if (a.info.fig_w > 0 && a.info.fig_h > 0) {
        a.fig = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, a.info.fig_w, a.info.fig_h);
        if (a.fig) {
          SDL_UpdateTexture(a.fig, nullptr, a.info.fig_px.data(), a.info.fig_w * 4);
          SDL_SetTextureScaleMode(a.fig, SDL_SCALEMODE_NEAREST);
          SDL_SetTextureBlendMode(a.fig, SDL_BLENDMODE_BLEND);
        }
      }
    }
    a.info.px = {};
    a.info.fig_px = {};
    // The sizes a player moves between (orientation, scaling, a window and full screen) stay at hand.
    if (art_.size() >= 4) {
      for (SDL_Texture *t : {art_.front().tex, art_.front().fig})
        if (t) SDL_DestroyTexture(t);
      art_.erase(art_.begin());
    }
    art_.push_back(std::move(a));
  }
  if (!job_.valid() && art_pending()) {
    job_ = std::async(std::launch::async, [set = set_, l = want_l_, rr = want_r_, h = want_h_, b = want_bands_] {
      return b ? compose_band_panels(*set, l, rr, h) : compose_side_panels(*set, l, rr, h);
    });
  }
}

void GameScreen::finish_art(SDL_Renderer *r) {
  while (art_pending() || job_.valid()) collect_art(r, true);
}

SDL_Texture *GameScreen::target(SDL_Renderer *r, SDL_Texture *&tex, int w, int h, SDL_ScaleMode mode) {
  float tw = 0, th = 0;
  if (tex && SDL_GetTextureSize(tex, &tw, &th) && static_cast<int>(tw) == w && static_cast<int>(th) == h) return tex;
  if (tex) SDL_DestroyTexture(tex);
  tex = SDL_CreateTexture(r, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_TARGET, w, h);
  if (tex) SDL_SetTextureScaleMode(tex, mode);
  return tex;
}

void GameScreen::make_mask(SDL_Renderer *r, const Settings &s, int vw, int vh) {
  if (mask_ && mask_w_ == vw && mask_h_ == vh && mask_filter_ == s.filter && mask_strength_ == s.filter_strength)
    return;
  if (mask_) SDL_DestroyTexture(mask_);
  mask_ = SDL_CreateTexture(r, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STATIC, vw, vh);
  mask_w_ = vw;
  mask_h_ = vh;
  mask_filter_ = s.filter;
  mask_strength_ = s.filter_strength;
  if (!mask_) return;
  SDL_SetTextureScaleMode(mask_, SDL_SCALEMODE_NEAREST);
  const float strength = static_cast<float>(s.filter_strength) / 100.0f;
  const bool crt = s.filter == Filter::kCrt;
  // The board's lines are its rows of 320 pixels; the upright picture's columns. Each is drawn by the beam bright
  // down its middle and dark between, so the lines run up the picture as they did on the cabinet's turned monitor
  // (turned with the picture for a turned screen). Each screen column is the beam's profile averaged over it.
  const float line = static_cast<float>(vw) / static_cast<float>(kGameW);
  const float depth = (crt ? 0.85f : 0.75f) * strength;
  std::vector<float> across(static_cast<size_t>(vw));
  for (int x = 0; x < vw; ++x) {
    float sum = 0;
    for (int k = 0; k < 8; ++k) {
      const float pos = (static_cast<float>(x) + (static_cast<float>(k) + 0.5f) / 8) / line;
      const float t = pos - std::floor(pos) - 0.5f;
      sum += std::exp(-t * t / (2 * 0.21f * 0.21f));
    }
    across[static_cast<size_t>(x)] = 1.0f - depth * (1.0f - sum / 8);
  }
  std::vector<uint32_t> px(static_cast<size_t>(vw) * vh);
  // The arcade monitor: its aperture grille's red, green and blue stripes along each line, and its corners darker.
  const float grille = 1.0f - 0.42f * strength;
  for (int y = 0; y < vh; ++y) {
    const float ny = static_cast<float>(y) / static_cast<float>(vh) * 2 - 1;
    for (int x = 0; x < vw; ++x) {
      const float a = across[static_cast<size_t>(x)];
      float ch[3] = {a, a, a};
      if (crt) {
        const float nx = static_cast<float>(x) / static_cast<float>(vw) * 2 - 1;
        const float corner = (1.0f - 0.22f * strength * nx * nx * nx * nx) * (1.0f - 0.22f * strength * ny * ny * ny * ny);
        for (int c = 0; c < 3; ++c) ch[c] *= (y % 3 == c ? 1.0f : grille) * corner;
      }
      auto byte = [](float v) { return static_cast<uint32_t>(std::clamp(v * 255.0f + 0.5f, 0.0f, 255.0f)); };
      px[static_cast<size_t>(y) * vw + x] = (byte(ch[0]) << 16) | (byte(ch[1]) << 8) | byte(ch[2]);
    }
  }
  SDL_UpdateTexture(mask_, nullptr, px.data(), vw * 4);
  SDL_SetTextureBlendMode(mask_, SDL_BLENDMODE_MOD);
}

void GameScreen::draw_panels(SDL_Renderer *r, const Settings &s, const ScreenLayout &l, int w, int h) {
  using namespace palette;
  const float left = l.footprint.x, right = static_cast<float>(w) - (l.footprint.x + l.footprint.w);
  const float H = static_cast<float>(h), u = H / 1080.0f;
  shown_ = figures_shown_ = false;
  if (l.bands) {
    draw_bands(r, s, l, w, h);
    return;
  }
  if (s.side_panels == SidePanels::kOff || std::max(left, right) < 8) return;
  const float x1 = l.footprint.x + l.footprint.w;
  SDL_Texture *art = nullptr;
  const int lw = std::max(0, static_cast<int>(std::lround(left))), rw = std::max(0, static_cast<int>(std::lround(right)));
  if (s.side_panels == SidePanels::kArt && set_) {
    want_l_ = lw;
    want_r_ = rw;
    want_h_ = h;
    want_bands_ = false;
    collect_art(r, false);
    if (const Art *a = art_for(lw, rw, h, false)) art = a->tex;
  }
  shown_ = art != nullptr;
  if (art) {
    // One picture split by the playfield: its left part in the left panel, the rest in the right one.
    const SDL_FRect ls{0, 0, static_cast<float>(lw), H}, ld{0, 0, static_cast<float>(lw), H};
    if (lw >= 1) SDL_RenderTexture(r, art, &ls, &ld);
    const SDL_FRect rs{static_cast<float>(lw), 0, static_cast<float>(rw), H}, rd{x1, 0, static_cast<float>(rw), H};
    if (rw >= 1) SDL_RenderTexture(r, art, &rs, &rd);
  } else {
    // Plain: deep navy, a little lighter high up (and so while the art for this size is being drawn).
    fill_gradient_v(r, {0, 0, left, H}, rgb(kPanelTop), rgb(kDeepNavy));
    fill_gradient_v(r, {x1, 0, right, H}, rgb(kPanelTop), rgb(kDeepNavy));
  }
  // Where a panel meets the playfield: a soft shadow over the panel, and a crimson rule.
  const float rule = std::max(1.0f, std::round(3 * u)), shadow = std::min(60 * u, std::max(left, right));
  if (left >= 1) {
    fill_gradient_h(r, {left - shadow, 0, shadow, H}, rgb(0x000000, 0), rgb(0x000000, 0.45f));
    fill_rect(r, {left - rule, 0, rule, H}, rgb(kCrimson, 0.9f));
  }
  if (right >= 1) {
    fill_gradient_h(r, {x1, 0, shadow, H}, rgb(0x000000, 0.45f), rgb(0x000000, 0));
    fill_rect(r, {x1, 0, rule, H}, rgb(kCrimson, 0.9f));
  }
}

void GameScreen::draw_bands(SDL_Renderer *r, const Settings &s, const ScreenLayout &l, int w, int h) {
  using namespace palette;
  const float W = static_cast<float>(w), top = l.band[0].h, bottom = l.band[1].h, y1 = l.band[1].y;
  const float u = std::min(W / 1080.0f, static_cast<float>(h) / 1920.0f);
  if (s.side_panels == SidePanels::kOff || std::max(top, bottom) < 8) return;
  SDL_Texture *art = nullptr;
  const Art *made = nullptr;
  const int th = std::max(0, static_cast<int>(std::lround(top))), bh = std::max(0, static_cast<int>(std::lround(bottom)));
  if (s.side_panels == SidePanels::kArt && set_) {
    want_l_ = th;
    want_r_ = bh;
    want_h_ = w;
    want_bands_ = true;
    collect_art(r, false);
    if ((made = art_for(th, bh, w, true))) art = made->tex;
  }
  shown_ = art != nullptr;
  if (art) {
    // One picture split by the playfield: its upper part in the band above, the rest in the band below.
    const SDL_FRect ts{0, 0, W, static_cast<float>(th)}, td{0, 0, W, static_cast<float>(th)};
    if (th >= 1) SDL_RenderTexture(r, art, &ts, &td);
    const SDL_FRect bs{0, static_cast<float>(th), W, static_cast<float>(bh)}, bd{0, y1, W, static_cast<float>(bh)};
    if (bh >= 1) SDL_RenderTexture(r, art, &bs, &bd);
    // The sisters on the screen's foot, while the band below is theirs.
    if (made->fig && band_figures_) {
      const SDL_FRect fd{static_cast<float>(made->info.fig_x), y1 + static_cast<float>(made->info.fig_y),
                         static_cast<float>(made->info.fig_w), static_cast<float>(made->info.fig_h)};
      SDL_RenderTexture(r, made->fig, nullptr, &fd);
      figures_shown_ = true;
    }
  } else {
    // Plain: deep navy, lighter toward the playfield above it and darker toward the foot below it.
    fill_gradient_v(r, {0, 0, W, top}, rgb(kDeepNavy), rgb(kPanelTop));
    fill_gradient_v(r, {0, y1, W, bottom}, rgb(kPanelTop), rgb(kDeepNavy));
  }
  // Where a band meets the playfield: a soft shadow over the band, and a crimson rule.
  const float rule = std::max(1.0f, std::round(3 * u)), shadow = std::min(60 * u, std::max(top, bottom));
  if (top >= 1) {
    fill_gradient_v(r, {0, top - shadow, W, shadow}, rgb(0x000000, 0), rgb(0x000000, 0.45f));
    fill_rect(r, {0, top - rule, W, rule}, rgb(kCrimson, 0.9f));
  }
  if (bottom >= 1) {
    fill_gradient_v(r, {0, y1, W, shadow}, rgb(0x000000, 0.45f), rgb(0x000000, 0));
    fill_rect(r, {0, y1, W, rule}, rgb(kCrimson, 0.9f));
  }
}

ScreenLayout GameScreen::draw(SDL_Renderer *r, SDL_Texture *game, const Settings &s, int w, int h) {
  const ScreenLayout l = layout_screen(s, w, h);
  SDL_Texture *out = SDL_GetRenderTarget(r);
  const bool have_view = make_view(r, game, s, l);
  SDL_SetRenderTarget(r, out);
  draw_ground(r, s, l, w, h);
  if (have_view) draw_view(r, s, l);
  return l;
}

void GameScreen::draw_ground(SDL_Renderer *r, const Settings &s, const ScreenLayout &l, int w, int h) {
  SDL_SetRenderDrawColor(r, 0, 0, 0, 255);
  SDL_RenderClear(r);
  draw_panels(r, s, l, w, h);
}

void GameScreen::draw_view(SDL_Renderer *r, const Settings &s, const ScreenLayout &l) {
  SDL_SetTextureBlendMode(view_, SDL_BLENDMODE_NONE);
  SDL_RenderTextureRotated(r, view_, nullptr, &l.view, static_cast<double>(s.rotation), nullptr, SDL_FLIP_NONE);
}

uint64_t GameScreen::ground_key(SDL_Renderer *r, const Settings &s, const ScreenLayout &l, int w, int h) {
  // What draw_panels reads: the layout, the setting, and the art it would take for this size (asked for here as
  // draw_panels asks, so art that is ready now is taken now).
  uint64_t k = 1469598103934665603ull;
  auto add = [&k](uint64_t v) { k = (k ^ v) * 1099511628211ull; };
  auto addf = [&add](float v) {
    uint32_t u = 0;
    std::memcpy(&u, &v, sizeof u);
    add(u);
  };
  add(static_cast<uint64_t>(w));
  add(static_cast<uint64_t>(h));
  for (const SDL_FRect &f : {l.view, l.footprint, l.band[0], l.band[1]}) addf(f.x), addf(f.y), addf(f.w), addf(f.h);
  add(l.bands);
  add(static_cast<uint64_t>(s.side_panels));
  add(band_figures_);
  add(reinterpret_cast<uintptr_t>(set_.get()));
  const float left = l.footprint.x, right = static_cast<float>(w) - (l.footprint.x + l.footprint.w);
  const bool room = l.bands ? std::max(l.band[0].h, l.band[1].h) >= 8 : std::max(left, right) >= 8;
  if (s.side_panels == SidePanels::kArt && set_ && room) {
    if (l.bands) {
      want_l_ = std::max(0, static_cast<int>(std::lround(l.band[0].h)));
      want_r_ = std::max(0, static_cast<int>(std::lround(l.band[1].h)));
      want_h_ = w;
      want_bands_ = true;
    } else {
      want_l_ = std::max(0, static_cast<int>(std::lround(left)));
      want_r_ = std::max(0, static_cast<int>(std::lround(right)));
      want_h_ = h;
      want_bands_ = false;
    }
    collect_art(r, false);
    if (const Art *a = art_for(want_l_, want_r_, want_h_, want_bands_)) {
      add(reinterpret_cast<uintptr_t>(a->tex));
      add(reinterpret_cast<uintptr_t>(a->fig));
    }
  }
  return k;
}

bool GameScreen::make_view(SDL_Renderer *r, SDL_Texture *game, const Settings &s, const ScreenLayout &l) {
  const bool have_view = target(r, view_, l.vw, l.vh, SDL_SCALEMODE_NEAREST) != nullptr;
  if (have_view && game) {
    SDL_SetRenderTarget(r, view_);
    SDL_SetRenderDrawColor(r, 0, 0, 0, 255);
    SDL_RenderClear(r);
    // The picture at the view's size: sharp (whole-number steps, smoothed only for the last fraction, so every pixel
    // keeps the same size), or smoothed all the way.
    SDL_Texture *src = game;
    SDL_SetTextureBlendMode(game, SDL_BLENDMODE_NONE);
    const bool exact = l.vw % kGameW == 0 && l.vh % kGameH == 0 && l.vw / kGameW == l.vh / kGameH;
    if (s.smoothing) {
      SDL_SetTextureScaleMode(game, SDL_SCALEMODE_LINEAR);
    } else if (!exact) {
      const int k = std::max(1, static_cast<int>(std::ceil(std::max(static_cast<float>(l.vw) / kGameW,
                                                                    static_cast<float>(l.vh) / kGameH) - 1e-4f)));
      if (target(r, big_, kGameW * k, kGameH * k, SDL_SCALEMODE_LINEAR)) {
        SDL_SetRenderTarget(r, big_);
        SDL_RenderTexture(r, game, nullptr, nullptr);
        SDL_SetRenderTarget(r, view_);
        src = big_;
      }
    }
    auto picture = [&](SDL_BlendMode mode, float a) {
      SDL_SetTextureBlendMode(src, mode);
      SDL_SetTextureAlphaModFloat(src, a);
      SDL_RenderTexture(r, src, nullptr, nullptr);
      SDL_SetTextureBlendMode(src, SDL_BLENDMODE_NONE);
      SDL_SetTextureAlphaModFloat(src, 1);
    };
    picture(SDL_BLENDMODE_NONE, 1);
    const float strength = static_cast<float>(s.filter_strength) / 100.0f;
    // Brightness: above 100% the picture is added to itself; below, darkened.
    float gain = static_cast<float>(s.brightness) / 100.0f;
    // The filters darken between the lines: the light they take is given back, as a monitor is turned up.
    if (s.filter == Filter::kScanlines) gain += 0.25f * strength;
    if (s.filter == Filter::kCrt) gain += 0.30f * strength;
    for (float add = gain - 1; add > 0.001f; add -= 1) picture(SDL_BLENDMODE_ADD, std::min(1.0f, add));
    if (gain < 1) {
      SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
      SDL_SetRenderDrawColorFloat(r, 0, 0, 0, 1 - gain);
      SDL_RenderFillRect(r, nullptr);
    }
    if (s.filter == Filter::kCrt && target(r, glow_, kGameW / 4, kGameH / 4, SDL_SCALEMODE_LINEAR)) {
      // The tube's glow: the picture small and soft, added over itself.
      SDL_SetRenderTarget(r, glow_);
      SDL_SetTextureScaleMode(game, SDL_SCALEMODE_LINEAR);
      SDL_RenderTexture(r, game, nullptr, nullptr);
      SDL_SetRenderTarget(r, view_);
      SDL_SetTextureBlendMode(glow_, SDL_BLENDMODE_ADD);
      SDL_SetTextureAlphaModFloat(glow_, 0.30f * strength);
      SDL_RenderTexture(r, glow_, nullptr, nullptr);
    }
    if (s.filter != Filter::kOff) {
      make_mask(r, s, l.vw, l.vh);
      if (mask_) SDL_RenderTexture(r, mask_, nullptr, nullptr);
    }
    SDL_SetTextureScaleMode(game, SDL_SCALEMODE_NEAREST);
  }
  return have_view;
}

}  // namespace rg
