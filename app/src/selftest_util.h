// What the other games' self-tests share (selftest_blk.cpp, selftest_pink.cpp): keys pushed as SDL events, a data
// folder's files listed and compared, and a piece of a game's art found on a picture.
#pragma once
#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "art.h"
#include "games.h"
#include "ink_log.h"
#include "utf8.h"

namespace rg::selftest {

// The seconds a start has before it is stopped as hung, on its own clock (SelfTest::spent_ns, selftest_tick): 240, or
// four times that on SDL's software renderer (the self-test with no display at all, as packaging/linux/build.py runs
// it), which draws every 1920 x 1080 frame on the CPU, several times slower than a GPU.
inline uint64_t start_limit_seconds(SDL_Renderer *r) {
  const char *name = r ? SDL_GetRendererName(r) : nullptr;
  return name && std::string(name) == SDL_SOFTWARE_RENDERER ? 960 : 240;
}

// `seconds` of the 240 a start has, in the start's own limit (start_limit_seconds), in nanoseconds. A wait inside a
// start that gives up before the start is stopped measures SelfTest::spent_ns against it.
inline uint64_t start_share_ns(SDL_Renderer *r, uint64_t seconds) {
  return seconds * 1000000000ull * start_limit_seconds(r) / 240;
}

// What is wrong with the words drawn on one picture (`w` x `h`), as the ink log recorded them: a line off the screen,
// out of its panel or cut by its list, or over another line; each problem in words (selftest_copy_fits.cpp).
std::vector<std::string> ink_problems(const std::vector<InkBox> &boxes, int w, int h);
// A key of the keyboard named in `text` as a whole word ("Enter", "Esc", "PgUp", "F11"...), or empty: a help line that
// says it while a pad is in use speaks of keys the player may not have (the handheld group).
std::string key_named(const std::string &text);

inline void push_key(SDL_Window *window, SDL_Scancode sc, bool down) {
  SDL_Event e{};
  e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
  e.key.timestamp = SDL_GetTicksNS();
  e.key.windowID = SDL_GetWindowID(window);
  e.key.scancode = sc;
  e.key.key = SDL_GetKeyFromScancode(sc, SDL_KMOD_NONE, false);
  e.key.down = down;
  SDL_PushEvent(&e);
}

// In capitals (ASCII letters only), as the game's small face sets words.
inline std::string upper(std::string t) {
  for (char &c : t)
    if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
  return t;
}

inline std::string hex32(uint32_t v) {
  char b[16];
  std::snprintf(b, sizeof b, "%08x", v);
  return b;
}

// Every file under `dir`: its path from `dir`, its size and its last change.
using Listing = std::map<std::string, std::pair<uintmax_t, long long>>;
inline Listing listing(const std::filesystem::path &dir) {
  Listing out;
  std::error_code ec;
  if (!std::filesystem::is_directory(dir, ec)) return out;
  for (auto it = std::filesystem::recursive_directory_iterator(dir, ec); !ec && it != std::filesystem::end(it);
       it.increment(ec)) {
    if (!it->is_regular_file(ec)) continue;
    const auto t = std::filesystem::last_write_time(it->path(), ec).time_since_epoch().count();
    out[path_to_utf8(std::filesystem::relative(it->path(), dir, ec))] = {it->file_size(ec), static_cast<long long>(t)};
  }
  return out;
}

// What changed between two listings, named: "+ replays/x.toml", "~ saves/eeprom.nv", "- ...".
inline std::vector<std::string> changes(const Listing &before, const Listing &after) {
  std::vector<std::string> out;
  for (const auto &[p, v] : after) {
    const auto it = before.find(p);
    if (it == before.end())
      out.push_back("+ " + p);
    else if (it->second != v)
      out.push_back("~ " + p);
  }
  for (const auto &[p, v] : before)
    if (!after.count(p)) out.push_back("- " + p);
  return out;
}

inline std::string listed(const std::vector<std::string> &v, size_t most = 6) {
  std::string out;
  for (size_t i = 0; i < v.size() && i < most; ++i) out += (i ? ", " : "") + v[i];
  if (v.size() > most) out += " and " + std::to_string(v.size() - most) + " more";
  return out.empty() ? "nothing" : out;
}

// Where a piece of art is drawn whole on the canvas `rgb` (w x h), at a whole-number scale from `kmin` to `kmax`:
// every sampled opaque pixel of the piece found, at the centre of its block, in the colour it has (within 6 a
// channel). The share of the samples that matched at the best place.
struct Found {
  int k = 0, x = 0, y = 0;
  float match = 0;
};
inline Found find_piece(const std::vector<uint8_t> &rgb, int w, int h, const ArtImage &im, int kmin, int kmax) {
  Found best;
  std::vector<std::pair<int, int>> opaque;
  for (int y = 0; y < im.h; ++y)
    for (int x = 0; x < im.w; ++x)
      if ((im.px[static_cast<size_t>(y) * im.w + x] >> 24) == 0xff) opaque.emplace_back(x, y);
  if (opaque.size() < 50 || rgb.size() < static_cast<size_t>(w) * h * 3) return best;
  // The samples: 400 opaque pixels spread over the piece; the anchor, the first of them.
  std::vector<std::pair<int, int>> samples;
  const size_t step = std::max<size_t>(1, opaque.size() / 400);
  for (size_t i = 0; i < opaque.size(); i += step) samples.push_back(opaque[i]);
  auto colour = [&](int x, int y) { return im.px[static_cast<size_t>(y) * im.w + x]; };
  auto near = [&](int cx, int cy, uint32_t c) {
    if (cx < 0 || cy < 0 || cx >= w || cy >= h) return false;
    const uint8_t *p = &rgb[(static_cast<size_t>(cy) * w + cx) * 3];
    return std::abs(p[0] - static_cast<int>((c >> 16) & 0xff)) <= 6 &&
           std::abs(p[1] - static_cast<int>((c >> 8) & 0xff)) <= 6 && std::abs(p[2] - static_cast<int>(c & 0xff)) <= 6;
  };
  const auto [ax, ay] = samples[0];
  const uint32_t ac = colour(ax, ay);
  for (int k = kmin; k <= kmax; ++k) {
    if (im.w * k > w || im.h * k > h) break;
    for (int py = 0; py < h; ++py)
      for (int px = 0; px < w; ++px) {
        // (px, py) as the top-left of the anchor's block.
        if (!near(px, py, ac)) continue;
        const int ox = px - ax * k, oy = py - ay * k;
        auto at = [&](const std::pair<int, int> &s) {
          return near(ox + s.first * k + k / 2, oy + s.second * k + k / 2, colour(s.first, s.second));
        };
        int quick = 0;
        for (size_t i = 0; i < 24 && i < samples.size(); ++i) quick += at(samples[i * samples.size() / 24]);
        if (quick < 20) continue;
        int hit = 0;
        for (const auto &s : samples) hit += at(s);
        const float m = static_cast<float>(hit) / static_cast<float>(samples.size());
        if (m > best.match) best = {k, ox, oy, m};
      }
  }
  return best;
}

inline std::string found_note(const char *what, const Found &f) {
  char b[160];
  if (f.match <= 0)
    std::snprintf(b, sizeof b, "%s NOT found on screen", what);
  else
    std::snprintf(b, sizeof b, "%s found at %d,%d at %dx (%.0f%% of its sampled pixels exact)", what, f.x, f.y, f.k,
                  f.match * 100);
  return b;
}

// A card of the game select as the player sees it, left to right: its outer box and its words (from the ink log), and
// its picture's box, found on the picture itself: from the middle of the card's upper half outward to where whole
// lines of pixels are the card's own ground again (as it is beside them, at the card's edge). Empty when not found.
struct CardSeen {
  SDL_FRect card{};
  SDL_Rect art{};
  std::vector<InkBox> words;
};
inline std::vector<CardSeen> measure_cards(const std::vector<uint8_t> &rgb, int w, int h, const std::vector<InkBox> &boxes) {
  std::vector<CardSeen> out;
  for (const InkBox &b : boxes) {
    if (b.region != "its card") continue;
    auto it = std::find_if(out.begin(), out.end(), [&](const CardSeen &c) { return std::abs(c.card.x - b.region_rect.x) < 0.5f; });
    if (it == out.end()) it = out.insert(out.end(), CardSeen{b.region_rect, {}, {}});
    it->words.push_back(b);
  }
  std::sort(out.begin(), out.end(), [](const CardSeen &a, const CardSeen &b) { return a.card.x < b.card.x; });
  if (rgb.size() < static_cast<size_t>(w) * h * 3) return out;
  for (CardSeen &c : out) {
    const int x0 = static_cast<int>(c.card.x), x1 = x0 + static_cast<int>(c.card.w) - 1;
    const int y0 = static_cast<int>(c.card.y), y1 = y0 + static_cast<int>(c.card.h) - 1;
    if (x0 < 0 || y0 < 0 || x1 >= w || y1 >= h || x1 - x0 < 60) continue;
    const int mx = (x0 + x1) / 2, my = y0 + (y1 - y0) / 3, in = std::max(2, (x1 - x0) / 100);
    auto px = [&](int x, int y) { return &rgb[(static_cast<size_t>(y) * w + x) * 3]; };
    auto ground = [&](int x, int y) {
      const uint8_t *p = px(x, y), *q = px(x < mx ? x0 + in : x1 - in, y);
      return std::abs(p[0] - q[0]) <= 10 && std::abs(p[1] - q[1]) <= 10 && std::abs(p[2] - q[2]) <= 10;
    };
    // A line of the picture: a fifth of its pixels or more are not the card's ground.
    auto column = [&](int x) {
      int n = 0, all = 0;
      for (int y = my - (y1 - y0) / 5; y <= my + (y1 - y0) / 5; ++y, ++all) n += !ground(x, y);
      return n * 5 >= all;
    };
    auto row = [&](int y) {
      int n = 0, all = 0;
      for (int x = mx - (x1 - x0) / 3; x <= mx + (x1 - x0) / 3; ++x, ++all) n += !ground(x, y);
      return n * 5 >= all;
    };
    if (!column(mx) || !row(my)) continue;
    int l = mx, r = mx, t = my, b = my;
    while (l > x0 + in && column(l - 1)) --l;
    while (r < x1 - in && column(r + 1)) ++r;
    while (t > y0 && row(t - 1)) --t;
    while (b < y1 && row(b + 1)) ++b;
    c.art = {l, t, r - l + 1, b - t + 1};
  }
  return out;
}

// Where the lines of a card's English title stand, from its picture's foot down: their letters' ink ends on the
// baseline (none of the three titles has a letter with a tail).
inline std::vector<float> title_baselines(const CardSeen &c, const GameDesc &g) {
  std::vector<float> out;
  for (const InkBox &b : c.words)
    if (b.ink.y >= static_cast<float>(c.art.y + c.art.h) && std::string(g.title_en).find(b.text) != std::string::npos)
      out.push_back(b.ink.y + b.ink.h);
  std::sort(out.begin(), out.end());
  return out;
}

// The mean colour of each block of a grid laid over part of a picture (`at(x, y)`: its pixel as r, g, b).
constexpr int kGridX = 20, kGridY = 20;
template <typename At>
std::vector<std::array<float, 3>> grid_of(const SDL_Rect &r, const At &at) {
  std::vector<std::array<float, 3>> out(static_cast<size_t>(kGridX) * kGridY);
  for (int gy = 0; gy < kGridY; ++gy)
    for (int gx = 0; gx < kGridX; ++gx) {
      const int xa = r.x + r.w * gx / kGridX, xb = r.x + r.w * (gx + 1) / kGridX;
      const int ya = r.y + r.h * gy / kGridY, yb = r.y + r.h * (gy + 1) / kGridY;
      std::array<float, 3> sum{};
      for (int y = ya; y < yb; ++y)
        for (int x = xa; x < xb; ++x) {
          const std::array<int, 3> p = at(x, y);
          for (size_t c = 0; c < 3; ++c) sum[c] += static_cast<float>(p[c]);
        }
      const float n = static_cast<float>(std::max(1, (xb - xa) * (yb - ya)));
      for (size_t c = 0; c < 3; ++c) out[static_cast<size_t>(gy) * kGridX + gx][c] = sum[c] / n;
    }
  return out;
}
inline float grid_difference(const std::vector<std::array<float, 3>> &a, const std::vector<std::array<float, 3>> &b) {
  float sum = 0;
  for (size_t i = 0; i < a.size(); ++i)
    for (size_t c = 0; c < 3; ++c) sum += std::abs(a[i][c] - b[i][c]);
  return sum / static_cast<float>(a.size() * 3);
}
inline std::vector<std::array<float, 3>> screen_grid(const std::vector<uint8_t> &rgb, int w, const SDL_Rect &r) {
  return grid_of(r, [&](int x, int y) {
    const uint8_t *p = &rgb[(static_cast<size_t>(y) * w + x) * 3];
    return std::array<int, 3>{p[0], p[1], p[2]};
  });
}
// How far what the canvas shows in `r` is from the picture `im` drawn over all of it, and from what it shows in
// `other`: the mean difference of their colours, 0 to 255 a channel. The same at any scale.
inline float picture_difference(const std::vector<uint8_t> &rgb, int w, const SDL_Rect &r, const ArtImage &im) {
  return grid_difference(screen_grid(rgb, w, r), grid_of({0, 0, im.w, im.h}, [&](int x, int y) {
    const uint32_t p = im.px[static_cast<size_t>(y) * im.w + x];
    return std::array<int, 3>{static_cast<int>(p >> 16 & 0xff), static_cast<int>(p >> 8 & 0xff), static_cast<int>(p & 0xff)};
  }));
}
inline float screen_difference(const std::vector<uint8_t> &rgb, int w, const SDL_Rect &r, const SDL_Rect &other) {
  return grid_difference(screen_grid(rgb, w, r), screen_grid(rgb, w, other));
}

}  // namespace rg::selftest
