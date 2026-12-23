// What the self-test's own steps share (app_selftest.cpp and the files of the first starts' steps): the first
// start's frames, the settle of a page, and small helpers for pictures, keys and files.
#pragma once
#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "app.h"
#include "miniz.h"

namespace rg::selftest_parts {

// The game part follows scenarios/coin-start.toml: power on, wait out the loading screen, coin, start, fire.
constexpr uint64_t kBootShotFrom = 700, kBootShotTo = 1150;  // the loading screen (drawn from frame 538)
constexpr uint64_t kCoinFrame = 1500;
constexpr uint64_t kStartFrame = 1560;
constexpr uint64_t kSoundCheckFrame = 1800;
constexpr uint64_t kPlayShotFrame = 2400;
constexpr int kSettle = 48;  // loops (menu frames) for a page's motion to settle before its picture

inline std::string json_text(std::string_view s) {
  std::string out = "\"";
  for (const char c : s) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (static_cast<unsigned char>(c) < 0x20) {
          char b[8];
          std::snprintf(b, sizeof b, "\\u%04x", c);
          out += b;
        } else {
          out += c;
        }
    }
  }
  return out + "\"";
}

inline size_t distinct_colours(const uint32_t *px, size_t n, size_t stop_at) {
  std::set<uint32_t> seen;
  for (size_t i = 0; i < n && seen.size() < stop_at; ++i) seen.insert(px[i] & 0xffffff);
  return seen.size();
}

inline void push_key(SDL_Window *window, SDL_Scancode sc, bool down, SDL_Keymod mod = SDL_KMOD_NONE) {
  SDL_Event e{};
  e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
  e.key.timestamp = SDL_GetTicksNS();
  e.key.windowID = SDL_GetWindowID(window);
  e.key.scancode = sc;
  e.key.key = SDL_GetKeyFromScancode(sc, SDL_KMOD_NONE, false);
  e.key.mod = mod;
  e.key.down = down;
  SDL_PushEvent(&e);
}

// A coarse picture (cells x cells blocks, averaged), to compare a picture as drawn with what it should show.
inline std::vector<float> blocks(const std::vector<uint8_t> &rgb, int stride_w, int x0, int y0, int w, int h, int bx,
                                 int by) {
  std::vector<float> out(static_cast<size_t>(bx) * by * 3, 0.0f);
  std::vector<int> count(static_cast<size_t>(bx) * by, 0);
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      const size_t cell = static_cast<size_t>(y * by / h) * bx + static_cast<size_t>(x * bx / w);
      const uint8_t *p = &rgb[(static_cast<size_t>(y0 + y) * stride_w + (x0 + x)) * 3];
      for (int c = 0; c < 3; ++c) out[cell * 3 + c] += p[c];
      ++count[cell];
    }
  for (size_t i = 0; i < count.size(); ++i)
    for (int c = 0; c < 3; ++c) out[i * 3 + c] /= static_cast<float>(std::max(1, count[i]));
  return out;
}

inline float mean_abs_diff(const std::vector<float> &a, const std::vector<float> &b) {
  double sum = 0;
  for (size_t i = 0; i < a.size(); ++i) sum += std::abs(a[i] - b[i]);
  return static_cast<float>(sum / static_cast<double>(a.size()));
}

// The screenshot's first key, by SDL's name, or empty.
inline std::string shot_key(const Settings &s) {
  const Binding &b = s.controls.bind[bind_index(Sys::kScreenshot)];
  return b.keys.empty() ? std::string() : b.keys[0];
}

// The settings file as the next start reads it.
inline Settings settings_on_disk(const std::filesystem::path &data) {
  std::string warning;
  return load_settings(data, warning);
}

inline std::string bytes_of(const std::filesystem::path &p) {
  std::ifstream in(p, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

inline uint32_t be32(const std::string &s, size_t at) {
  return (static_cast<uint32_t>(static_cast<uint8_t>(s[at])) << 24) |
         (static_cast<uint32_t>(static_cast<uint8_t>(s[at + 1])) << 16) |
         (static_cast<uint32_t>(static_cast<uint8_t>(s[at + 2])) << 8) | static_cast<uint8_t>(s[at + 3]);
}

// A PNG read back: its size from IHDR, and its pixels when it is 8-bit RGB with every row unfiltered (as miniz
// writes them). Returns an empty string, or what is wrong with it.
inline std::string read_png(const std::filesystem::path &p, int &w, int &h, std::vector<uint8_t> *rgb) {
  const std::string b = bytes_of(p);
  if (b.size() < 33 || b.compare(0, 8, "\x89PNG\r\n\x1a\n") != 0) return "not a PNG";
  std::string idat;
  bool rgb8 = false;
  for (size_t at = 8; at + 12 <= b.size();) {
    const uint32_t len = be32(b, at);
    const std::string type = b.substr(at + 4, 4);
    if (at + 12 + len > b.size()) return "a chunk runs past the end";
    if (type == "IHDR") {
      w = static_cast<int>(be32(b, at + 8));
      h = static_cast<int>(be32(b, at + 12));
      rgb8 = b[at + 16] == 8 && b[at + 17] == 2;
    } else if (type == "IDAT") {
      idat += b.substr(at + 8, len);
    }
    at += 12 + len;
  }
  if (!rgb) return {};
  if (!rgb8) return "not 8-bit RGB";
  size_t out_len = 0;
  void *raw = tinfl_decompress_mem_to_heap(idat.data(), idat.size(), &out_len, TINFL_FLAG_PARSE_ZLIB_HEADER);
  if (!raw) return "its picture data does not inflate";
  const size_t stride = static_cast<size_t>(w) * 3 + 1;
  std::string why;
  if (out_len != stride * static_cast<size_t>(h)) why = "its picture data is the wrong size";
  rgb->assign(static_cast<size_t>(w) * h * 3, 0);
  const auto *src = static_cast<const uint8_t *>(raw);
  for (int y = 0; y < h && why.empty(); ++y) {
    if (src[y * stride] != 0) why = "a row is filtered";
    std::copy_n(src + y * stride + 1, static_cast<size_t>(w) * 3, rgb->data() + static_cast<size_t>(y) * w * 3);
  }
  mz_free(raw);
  return why;
}

// The upright picture turned clockwise by `rot` degrees (as SDL turns it on screen), as RGB, `ow` x `oh`.
inline std::vector<uint8_t> turned_rgb(const std::vector<uint32_t> &up, int w, int h, int rot, int &ow, int &oh) {
  const bool side = rot == 90 || rot == 270;
  ow = side ? h : w;
  oh = side ? w : h;
  std::vector<uint8_t> out(static_cast<size_t>(ow) * oh * 3);
  for (int y = 0; y < oh; ++y)
    for (int x = 0; x < ow; ++x) {
      int sx = x, sy = y;
      if (rot == 90) sx = y, sy = h - 1 - x;
      if (rot == 180) sx = w - 1 - x, sy = h - 1 - y;
      if (rot == 270) sx = w - 1 - y, sy = x;
      const uint32_t p = up[static_cast<size_t>(sy) * w + sx];
      uint8_t *o = &out[(static_cast<size_t>(y) * ow + x) * 3];
      o[0] = static_cast<uint8_t>(p >> 16);
      o[1] = static_cast<uint8_t>(p >> 8);
      o[2] = static_cast<uint8_t>(p);
    }
  return out;
}

inline std::string num(float v) {
  char b[32];
  std::snprintf(b, sizeof b, "%.1f", v);
  return b;
}

inline std::string rect_text(const SDL_FRect &r) {
  return std::to_string(static_cast<int>(r.w)) + "x" + std::to_string(static_cast<int>(r.h)) + " at " +
         std::to_string(static_cast<int>(r.x)) + "," + std::to_string(static_cast<int>(r.y));
}

}  // namespace rg::selftest_parts
