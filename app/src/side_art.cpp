#include "side_art.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "art.h"

namespace rg {
namespace {

float smoothstep(float e0, float e1, float x) {
  const float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
  return t * t * (3 - 2 * t);
}

// The pictures a backdrop can be made from, first choice first, and the point of each that the window centres on
// (as shares of its width and height): the rose.
struct BaseChoice {
  const char *piece;
  float fx, fy;
};
constexpr BaseChoice kBases[] = {
    {"sky", 0.42f, 0.30f},         // the title screen's sky: the pale rose high and left of the middle
    {"metal_rose", 0.49f, 0.47f},  // a stage's silver rose, in the middle
};

// A cubic B-spline's four weights at `t` (0..1) between the second and third samples: smooth, with no ringing, so the
// low-resolution picture is softened as it is scaled up, as a backdrop is.
std::array<float, 4> bspline(float t) {
  const float t2 = t * t, t3 = t2 * t, s = 1 - t;
  return {s * s * s / 6, (3 * t3 - 6 * t2 + 4) / 6, (-3 * t3 + 3 * t2 + 3 * t + 1) / 6, t3 / 6};
}

struct Taps {
  std::array<int, 4> at;
  std::array<float, 4> w;
};

// Where each output pixel along an axis samples a picture `n` pixels long scaled by `scale`, from `offset`.
std::vector<Taps> taps(int count, float offset, float scale, int n) {
  std::vector<Taps> out(static_cast<size_t>(count));
  for (int i = 0; i < count; ++i) {
    const float src = (static_cast<float>(i) + offset + 0.5f) / scale - 0.5f;
    const float f = std::floor(src);
    Taps &t = out[static_cast<size_t>(i)];
    t.w = bspline(src - f);
    for (int k = 0; k < 4; ++k) t.at[static_cast<size_t>(k)] = std::clamp(static_cast<int>(f) - 1 + k, 0, n - 1);
  }
  return out;
}

}  // namespace

float side_panel_dim(const SidePanelArt &a, int x, int y) {
  if (a.bands) {
    // From the band's outer edge (the screen's top or foot, 0) to the playfield (1), darker toward the screen's edge;
    // a little darker toward the screen's sides, and the band below darker toward the foot, where the silhouettes stand.
    const bool top = y < a.left_w;
    const float depth = static_cast<float>(std::max(1, top ? a.left_w : a.right_w));
    const float in = (top ? static_cast<float>(y) : static_cast<float>(a.left_w + a.right_w - 1 - y)) / depth;
    const float edge = 0.60f + 0.40f * smoothstep(0.0f, 0.75f, in);
    const float along = static_cast<float>(x) / static_cast<float>(std::max(1, a.h));
    const float sides = 1.0f - 0.18f * (1.0f - smoothstep(0.0f, 0.10f, std::min(along, 1.0f - along)));
    const float foot = top ? 1.0f : 1.0f - 0.30f * (1.0f - smoothstep(0.0f, 0.6f, in));
    return a.dim * edge * sides * foot;
  }
  const bool left = x < a.left_w;
  const float pw = static_cast<float>(std::max(1, left ? a.left_w : a.right_w));
  // From the panel's outer edge (0) to the playfield (1): darker toward the screen's edge, as a vignette.
  const float in = (left ? static_cast<float>(x) : static_cast<float>(a.left_w + a.right_w - 1 - x)) / pw;
  const float v = static_cast<float>(y) / static_cast<float>(std::max(1, a.h));
  const float edge = 0.60f + 0.40f * smoothstep(0.0f, 0.75f, in);
  // Darker toward the foot, where the silhouettes stand, and a little at the very top.
  const float foot = 1.0f - 0.55f * smoothstep(0.45f, 1.0f, v);
  const float top = 1.0f - 0.18f * (1.0f - smoothstep(0.0f, 0.12f, v));
  return a.dim * edge * foot * top;
}

SidePanelArt compose_side_panels(const ArtSet &set, int left_w, int right_w, int h) {
  SidePanelArt a;
  a.left_w = std::max(0, left_w);
  a.right_w = std::max(0, right_w);
  a.h = h;
  const int T = a.left_w + a.right_w;
  if (T <= 0 || h <= 0) return a;
  const ArtImage *base = nullptr;
  const BaseChoice *choice = nullptr;
  for (const BaseChoice &c : kBases)
    if (const auto it = set.pieces.find(c.piece); it != set.pieces.end() && it->second.w > 0 && it->second.h > 0) {
      base = &it->second;
      choice = &c;
      break;
    }
  if (!base) return a;
  a.base = choice->piece;
  // One scale both ways: the picture covers the two panels side by side and the screen's height.
  const float bw = static_cast<float>(base->w), bh = static_cast<float>(base->h);
  a.scale = std::max(static_cast<float>(T) / bw, static_cast<float>(h) / bh);
  const float sw = bw * a.scale, sh = bh * a.scale;
  // The window: the rose as near the middle across as the picture allows, and high in the frame.
  a.ox = std::clamp(choice->fx * sw - static_cast<float>(T) / 2, 0.0f, sw - static_cast<float>(T));
  a.oy = std::clamp(choice->fy * sh - 0.36f * static_cast<float>(h), 0.0f, sh - static_cast<float>(h));
  a.dim = 0.42f;
  a.px.assign(static_cast<size_t>(T) * h, 0);
  const std::vector<Taps> tx = taps(T, a.ox, a.scale, base->w), ty = taps(h, a.oy, a.scale, base->h);
  std::vector<float> row(static_cast<size_t>(base->w) * 3);
  for (int y = 0; y < h; ++y) {
    // The picture's row at this height, blended from four of its rows.
    std::fill(row.begin(), row.end(), 0.0f);
    const Taps &vy = ty[static_cast<size_t>(y)];
    for (int k = 0; k < 4; ++k) {
      const uint32_t *src = &base->px[static_cast<size_t>(vy.at[static_cast<size_t>(k)]) * base->w];
      const float w = vy.w[static_cast<size_t>(k)];
      for (int x = 0; x < base->w; ++x) {
        row[static_cast<size_t>(x) * 3 + 0] += w * static_cast<float>((src[x] >> 16) & 0xff);
        row[static_cast<size_t>(x) * 3 + 1] += w * static_cast<float>((src[x] >> 8) & 0xff);
        row[static_cast<size_t>(x) * 3 + 2] += w * static_cast<float>(src[x] & 0xff);
      }
    }
    for (int x = 0; x < T; ++x) {
      const Taps &vx = tx[static_cast<size_t>(x)];
      float c[3] = {0, 0, 0};
      for (int k = 0; k < 4; ++k) {
        const size_t i = static_cast<size_t>(vx.at[static_cast<size_t>(k)]) * 3;
        const float w = vx.w[static_cast<size_t>(k)];
        c[0] += w * row[i];
        c[1] += w * row[i + 1];
        c[2] += w * row[i + 2];
      }
      const float d = side_panel_dim(a, x, y);
      auto ch = [&](float v) { return static_cast<uint32_t>(std::clamp(v * d + 0.5f, 0.0f, 255.0f)); };
      a.px[static_cast<size_t>(y) * T + x] = (ch(c[0]) << 16) | (ch(c[1]) << 8) | ch(c[2]);
    }
  }

  // The six sisters' silhouettes, three to a panel, standing on the screen's foot: the piece split at the clear
  // column nearest its middle.
  const auto fig = set.pieces.find("silhouettes");
  if (fig == set.pieces.end() || fig->second.w < 4 || a.left_w < 1 || a.right_w < 1) return a;
  const ArtImage &s = fig->second;
  std::vector<int> ink(static_cast<size_t>(s.w), 0);
  for (int y = 0; y < s.h; ++y)
    for (int x = 0; x < s.w; ++x) ink[static_cast<size_t>(x)] += (s.px[static_cast<size_t>(y) * s.w + x] >> 24) ? 1 : 0;
  // The column with the least ink in the middle 40% of the piece (the figures' outlines may touch), the one nearest
  // the middle where several have as little.
  int split = s.w / 2;
  for (int d = 0; d <= s.w / 5; ++d)
    for (const int x : {s.w / 2 - d, s.w / 2 + d})
      if (x > 0 && x < s.w && ink[static_cast<size_t>(x)] < ink[static_cast<size_t>(split)]) split = x;
  // Which group a pixel of the piece belongs to: left of the split column the first, right of it the second. The
  // split column's own ink (where two outlines touch) goes to the figure it adjoins, the side with more ink beside it
  // in the rows around it, so neither group carries a stray sliver of the other's outline nor loses its own.
  auto on = [&](int x, int y) {
    return x >= 0 && y >= 0 && x < s.w && y < s.h && (s.px[static_cast<size_t>(y) * s.w + x] >> 24) != 0;
  };
  auto owner = [&](int x, int y) {
    if (x != split) return x < split ? 0 : 1;
    int l = 0, r = 0;
    for (int dy = -1; dy <= 1; ++dy)
      for (int dx = 1; dx <= 2; ++dx) {
        l += on(split - dx, y + dy);
        r += on(split + dx, y + dy);
      }
    return r > l ? 1 : 0;
  };
  struct Group {
    int x0, x1, y0, y1;  // the ink's bounds in the piece, [x0, x1) x [y0, y1)
  };
  Group groups[2] = {{s.w, 0, s.h, 0}, {s.w, 0, s.h, 0}};
  for (int y = 0; y < s.h; ++y)
    for (int x = 0; x < s.w; ++x)
      if (on(x, y)) {
        Group &g = groups[owner(x, y)];
        g.x0 = std::min(g.x0, x);
        g.x1 = std::max(g.x1, x + 1);
        g.y0 = std::min(g.y0, y);
        g.y1 = std::max(g.y1, y + 1);
      }
  if (groups[0].x1 <= groups[0].x0 || groups[1].x1 <= groups[1].x0) return a;
  // One whole-number scale for both: about a quarter of the screen's height, and room to spare in each panel.
  int k = static_cast<int>(std::floor(0.25f * static_cast<float>(h) / static_cast<float>(s.h)));
  for (int i = 0; i < 2; ++i) {
    const int pw = i == 0 ? a.left_w : a.right_w;
    k = std::min(k, static_cast<int>(std::floor(0.86f * static_cast<float>(pw) /
                                                static_cast<float>(groups[i].x1 - groups[i].x0))));
  }
  if (k < 1) return a;
  a.figures_k = k;
  constexpr float kFigures = 0.66f;  // the silhouettes' brightness: a little above the sky's, still well below play
  for (int i = 0; i < 2; ++i) {
    const Group &g = groups[i];
    const int pw = i == 0 ? a.left_w : a.right_w, panel_x = i == 0 ? 0 : a.left_w;
    const int gw = (g.x1 - g.x0) * k, gh = (g.y1 - g.y0) * k;
    const int left = panel_x + (pw - gw) / 2, top = h - gh;
    for (int y = std::max(0, top); y < h; ++y)
      for (int x = std::max(panel_x, left); x < std::min(panel_x + pw, left + gw); ++x) {
        const int sx = g.x0 + (x - left) / k, sy = g.y0 + (y - top) / k;
        const uint32_t p = s.px[static_cast<size_t>(sy) * s.w + sx];
        if (!(p >> 24) || owner(sx, sy) != i) continue;
        auto ch = [&](int sh) {
          return static_cast<uint32_t>(std::lround(static_cast<float>((p >> sh) & 0xff) * kFigures)) << sh;
        };
        a.px[static_cast<size_t>(y) * T + x] = ch(16) | ch(8) | ch(0);
      }
  }
  return a;
}

SidePanelArt compose_band_panels(const ArtSet &set, int top_h, int bottom_h, int w) {
  SidePanelArt a;
  a.bands = true;
  a.left_w = std::max(0, top_h);
  a.right_w = std::max(0, bottom_h);
  a.h = w;
  const int T = a.left_w + a.right_w;
  if (T <= 0 || w <= 0) return a;
  const ArtImage *base = nullptr;
  const BaseChoice *choice = nullptr;
  for (const BaseChoice &c : kBases)
    if (const auto it = set.pieces.find(c.piece); it != set.pieces.end() && it->second.w > 0 && it->second.h > 0) {
      base = &it->second;
      choice = &c;
      break;
    }
  if (!base) return a;
  a.base = choice->piece;
  // One scale both ways: the picture covers the screen's width and the two bands stacked, the playfield standing in
  // front of it where they meet, the rose behind the playfield as near its middle as the picture allows.
  const float bw = static_cast<float>(base->w), bh = static_cast<float>(base->h);
  a.scale = std::max(static_cast<float>(w) / bw, static_cast<float>(T) / bh);
  const float sw = bw * a.scale, sh = bh * a.scale;
  a.ox = std::clamp(choice->fx * sw - static_cast<float>(w) / 2, 0.0f, sw - static_cast<float>(w));
  a.oy = std::clamp(choice->fy * sh - static_cast<float>(a.left_w), 0.0f, sh - static_cast<float>(T));
  a.dim = 0.42f;
  a.px.assign(static_cast<size_t>(w) * T, 0);
  const std::vector<Taps> tx = taps(w, a.ox, a.scale, base->w), ty = taps(T, a.oy, a.scale, base->h);
  std::vector<float> row(static_cast<size_t>(base->w) * 3);
  for (int y = 0; y < T; ++y) {
    std::fill(row.begin(), row.end(), 0.0f);
    const Taps &vy = ty[static_cast<size_t>(y)];
    for (int k = 0; k < 4; ++k) {
      const uint32_t *src = &base->px[static_cast<size_t>(vy.at[static_cast<size_t>(k)]) * base->w];
      const float wt = vy.w[static_cast<size_t>(k)];
      for (int x = 0; x < base->w; ++x) {
        row[static_cast<size_t>(x) * 3 + 0] += wt * static_cast<float>((src[x] >> 16) & 0xff);
        row[static_cast<size_t>(x) * 3 + 1] += wt * static_cast<float>((src[x] >> 8) & 0xff);
        row[static_cast<size_t>(x) * 3 + 2] += wt * static_cast<float>(src[x] & 0xff);
      }
    }
    for (int x = 0; x < w; ++x) {
      const Taps &vx = tx[static_cast<size_t>(x)];
      float c[3] = {0, 0, 0};
      for (int k = 0; k < 4; ++k) {
        const size_t i = static_cast<size_t>(vx.at[static_cast<size_t>(k)]) * 3;
        const float wt = vx.w[static_cast<size_t>(k)];
        c[0] += wt * row[i];
        c[1] += wt * row[i + 1];
        c[2] += wt * row[i + 2];
      }
      const float d = side_panel_dim(a, x, y);
      auto ch = [&](float v) { return static_cast<uint32_t>(std::clamp(v * d + 0.5f, 0.0f, 255.0f)); };
      a.px[static_cast<size_t>(y) * w + x] = (ch(c[0]) << 16) | (ch(c[1]) << 8) | ch(c[2]);
    }
  }

  // The six sisters' silhouettes together, standing on the screen's foot in the middle of the band below, at a
  // whole-number scale with sharp pixels: as deep as most of the band, and well inside the screen's width. Apart from
  // the sky: the gadgets' rows fill that band when they are there, and the figures then stay out of it.
  const auto fig = set.pieces.find("silhouettes");
  if (fig == set.pieces.end() || fig->second.w < 4 || a.right_w < 1) return a;
  const ArtImage &s = fig->second;
  int x0 = s.w, x1 = 0, y0 = s.h, y1 = 0;
  for (int y = 0; y < s.h; ++y)
    for (int x = 0; x < s.w; ++x)
      if (s.px[static_cast<size_t>(y) * s.w + x] >> 24) {
        x0 = std::min(x0, x);
        x1 = std::max(x1, x + 1);
        y0 = std::min(y0, y);
        y1 = std::max(y1, y + 1);
      }
  if (x1 <= x0 || y1 <= y0) return a;
  const int k = std::min(static_cast<int>(std::floor(0.80f * static_cast<float>(a.right_w) / static_cast<float>(y1 - y0))),
                         static_cast<int>(std::floor(0.70f * static_cast<float>(w) / static_cast<float>(x1 - x0))));
  if (k < 1) return a;
  a.figures_k = k;
  constexpr float kFigures = 0.66f;  // as beside the playfield
  const int gw = (x1 - x0) * k, gh = (y1 - y0) * k;
  const int left = (w - gw) / 2, top = T - gh;
  const int fy0 = std::max(a.left_w, top), fx0 = std::max(0, left), fx1 = std::min(w, left + gw);
  a.fig_x = fx0;
  a.fig_y = fy0 - a.left_w;
  a.fig_w = std::max(0, fx1 - fx0);
  a.fig_h = std::max(0, T - fy0);
  a.fig_px.assign(static_cast<size_t>(a.fig_w) * a.fig_h, 0);
  for (int y = fy0; y < T; ++y)
    for (int x = fx0; x < fx1; ++x) {
      const uint32_t p = s.px[static_cast<size_t>(y0 + (y - top) / k) * s.w + (x0 + (x - left) / k)];
      if (!(p >> 24)) continue;
      auto ch = [&](int sh) {
        return static_cast<uint32_t>(std::lround(static_cast<float>((p >> sh) & 0xff) * kFigures)) << sh;
      };
      a.fig_px[static_cast<size_t>(y - fy0) * a.fig_w + (x - fx0)] = 0xff000000u | ch(16) | ch(8) | ch(0);
    }
  return a;
}

}  // namespace rg
