// What the other games' self-tests share (selftest_blk.cpp, selftest_pink.cpp): keys pushed as SDL events, a data
// folder's files listed and compared, and a piece of a game's art found on a picture.
#pragma once
#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "art.h"
#include "utf8.h"

namespace rg::selftest {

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
// channel). The share of the samples that matched at the best place. With `rows`, only the piece's first rows are
// sampled (a card's foot fades under a title that rises into it).
struct Found {
  int k = 0, x = 0, y = 0;
  float match = 0;
};
inline Found find_piece(const std::vector<uint8_t> &rgb, int w, int h, const ArtImage &im, int kmin, int kmax,
                        int rows = -1) {
  Found best;
  std::vector<std::pair<int, int>> opaque;
  for (int y = 0; y < (rows < 0 ? im.h : std::min(rows, im.h)); ++y)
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

}  // namespace rg::selftest
