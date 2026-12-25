// What text was drawn where: for the self-test's copy-fits step, which measures every page's words for clipping and
// overlap. Off unless the self-test turns it on; the menus never read it.
#pragma once
#include <SDL3/SDL.h>

#include <string>
#include <string_view>
#include <vector>

namespace rg {

struct InkBox {
  std::string text;
  SDL_FRect ink{};   // the glyphs' ink, in the render target's pixels
  bool clip = false;  // drawn with a clip rectangle on
  SDL_FRect clip_rect{};
  std::string region;  // the box it was set in (InkLog::Region), or empty
  SDL_FRect region_rect{};
  float cap = 0;  // the height of the face's capitals as drawn, in pixels (0: not known)
};

struct InkLog {
  bool on = false;
  int mute = 0;  // > 0: decoration (a glyph set as a picture) or a page drawn dimmed under another; not recorded
  std::vector<InkBox> boxes;
  // The box words are set in now (a dialog, a panel), most recent last.
  std::vector<std::pair<std::string, SDL_FRect>> regions;

  // Records text drawn with its ink in `ink` (nothing when off, muted, invisible or empty).
  // `cap`: the height of the face's capitals at the size drawn (an H's ink), in pixels; 0 where it is not known.
  void add(SDL_Renderer *r, std::string_view text, const SDL_FRect &ink, float alpha, float cap = 0) {
    if (!on || mute > 0 || alpha < 0.05f || ink.w <= 0 || ink.h <= 0) return;
    InkBox b;
    b.text = std::string(text);
    b.ink = ink;
    b.cap = cap;
    SDL_Rect c{};
    if (r && SDL_RenderClipEnabled(r) && SDL_GetRenderClipRect(r, &c)) {
      b.clip = true;
      b.clip_rect = {static_cast<float>(c.x), static_cast<float>(c.y), static_cast<float>(c.w), static_cast<float>(c.h)};
    }
    if (!regions.empty()) {
      b.region = regions.back().first;
      b.region_rect = regions.back().second;
    }
    boxes.push_back(std::move(b));
  }

  // Words drawn while one lives are meant to lie inside `rect`.
  struct Region {
    // The name is copied only while the log is on: a panel in play sets one each time it is drawn.
    Region(InkLog &log, std::string_view name, const SDL_FRect &rect) : log_(log) {
      if (log_.on) log_.regions.emplace_back(std::string(name), rect);
      pushed_ = log_.on;
    }
    ~Region() {
      if (pushed_ && !log_.regions.empty()) log_.regions.pop_back();
    }
    Region(const Region &) = delete;
    Region &operator=(const Region &) = delete;

   private:
    InkLog &log_;
    bool pushed_ = false;
  };
  struct Mute {
    explicit Mute(InkLog &log) : log_(log) { ++log_.mute; }
    ~Mute() { --log_.mute; }
    Mute(const Mute &) = delete;
    Mute &operator=(const Mute &) = delete;

   private:
    InkLog &log_;
  };
};

InkLog &ink_log();

}  // namespace rg
