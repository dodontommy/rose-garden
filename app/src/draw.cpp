#include "draw.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace rg {
namespace {

struct Col {
  float r, g, b;
};

Col col(uint32_t hex) {
  return {static_cast<float>((hex >> 16) & 0xff), static_cast<float>((hex >> 8) & 0xff),
          static_cast<float>(hex & 0xff)};
}

Col mix(Col a, Col b, float t) { return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t}; }

float smoothstep(float e0, float e1, float x) {
  const float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
  return t * t * (3 - 2 * t);
}

uint32_t hash(int x, int y, uint32_t seed) {
  uint32_t h = static_cast<uint32_t>(x) * 0x8da6b343u ^ static_cast<uint32_t>(y) * 0xd8163841u ^ seed * 0xcb1ab31fu;
  h ^= h >> 13;
  h *= 0x5bd1e995u;
  h ^= h >> 15;
  return h;
}

float lattice(int x, int y, uint32_t seed) { return static_cast<float>(hash(x, y, seed) & 0xffff) / 65535.0f; }

float value_noise(float x, float y, uint32_t seed) {
  const int xi = static_cast<int>(std::floor(x)), yi = static_cast<int>(std::floor(y));
  float fx = x - static_cast<float>(xi), fy = y - static_cast<float>(yi);
  fx = fx * fx * (3 - 2 * fx);
  fy = fy * fy * (3 - 2 * fy);
  const float a = lattice(xi, yi, seed), b = lattice(xi + 1, yi, seed);
  const float c = lattice(xi, yi + 1, seed), d = lattice(xi + 1, yi + 1, seed);
  return (a + (b - a) * fx) + ((c + (d - c) * fx) - (a + (b - a) * fx)) * fy;
}

float fbm(float x, float y) {
  float sum = 0, amp = 0.5f, norm = 0;
  for (uint32_t o = 0; o < 5; ++o) {
    sum += amp * value_noise(x, y, o + 7);
    norm += amp;
    x = x * 2.03f + 1.7f;
    y = y * 2.03f - 0.9f;
    amp *= 0.5f;
  }
  return sum / norm;
}

void vertex(std::vector<SDL_Vertex> &v, float x, float y, SDL_FColor c) { v.push_back({{x, y}, c, {0, 0}}); }

}  // namespace

void fill_rect(SDL_Renderer *r, const SDL_FRect &rect, SDL_FColor c) {
  SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
  SDL_SetRenderDrawColorFloat(r, c.r, c.g, c.b, c.a);
  SDL_RenderFillRect(r, &rect);
}

void fill_gradient_v(SDL_Renderer *r, const SDL_FRect &rect, SDL_FColor top, SDL_FColor bottom) {
  const SDL_Vertex v[4] = {{{rect.x, rect.y}, top, {0, 0}},
                           {{rect.x + rect.w, rect.y}, top, {0, 0}},
                           {{rect.x + rect.w, rect.y + rect.h}, bottom, {0, 0}},
                           {{rect.x, rect.y + rect.h}, bottom, {0, 0}}};
  const int idx[6] = {0, 1, 2, 0, 2, 3};
  SDL_RenderGeometry(r, nullptr, v, 4, idx, 6);
}

void fill_gradient_h(SDL_Renderer *r, const SDL_FRect &rect, SDL_FColor left, SDL_FColor right) {
  const SDL_Vertex v[4] = {{{rect.x, rect.y}, left, {0, 0}},
                           {{rect.x + rect.w, rect.y}, right, {0, 0}},
                           {{rect.x + rect.w, rect.y + rect.h}, right, {0, 0}},
                           {{rect.x, rect.y + rect.h}, left, {0, 0}}};
  const int idx[6] = {0, 1, 2, 0, 2, 3};
  SDL_RenderGeometry(r, nullptr, v, 4, idx, 6);
}

void fill_rounded(SDL_Renderer *r, const SDL_FRect &rect, float radius, SDL_FColor c) {
  radius = std::min({radius, rect.w / 2, rect.h / 2});
  std::vector<SDL_Vertex> v;
  vertex(v, rect.x + rect.w / 2, rect.y + rect.h / 2, c);
  constexpr int kSteps = 10;
  const float cx[4] = {rect.x + rect.w - radius, rect.x + radius, rect.x + radius, rect.x + rect.w - radius};
  const float cy[4] = {rect.y + radius, rect.y + radius, rect.y + rect.h - radius, rect.y + rect.h - radius};
  for (int corner = 0; corner < 4; ++corner)
    for (int s = 0; s <= kSteps; ++s) {
      const float a = (static_cast<float>(corner) + static_cast<float>(s) / kSteps) * 1.5707963f;
      vertex(v, cx[corner] + radius * std::cos(a), cy[corner] - radius * std::sin(a), c);
    }
  std::vector<int> idx;
  const int n = static_cast<int>(v.size()) - 1;
  for (int i = 0; i < n; ++i) {
    idx.push_back(0);
    idx.push_back(1 + i);
    idx.push_back(1 + (i + 1) % n);
  }
  SDL_RenderGeometry(r, nullptr, v.data(), static_cast<int>(v.size()), idx.data(), static_cast<int>(idx.size()));
}

void stroke_rounded(SDL_Renderer *r, const SDL_FRect &rect, float radius, float width, SDL_FColor c) {
  radius = std::min({radius, rect.w / 2, rect.h / 2});
  const float inner = std::max(0.0f, radius - width);
  constexpr int kSteps = 10;
  const float cx[4] = {rect.x + rect.w - radius, rect.x + radius, rect.x + radius, rect.x + rect.w - radius};
  const float cy[4] = {rect.y + radius, rect.y + radius, rect.y + rect.h - radius, rect.y + rect.h - radius};
  std::vector<SDL_Vertex> v;
  for (int corner = 0; corner < 4; ++corner)
    for (int s = 0; s <= kSteps; ++s) {
      const float a = (static_cast<float>(corner) + static_cast<float>(s) / kSteps) * 1.5707963f;
      const float ca = std::cos(a), sa = std::sin(a);
      vertex(v, cx[corner] + radius * ca, cy[corner] - radius * sa, c);
      vertex(v, cx[corner] + inner * ca, cy[corner] - inner * sa, c);
    }
  std::vector<int> idx;
  const int n = static_cast<int>(v.size()) / 2;
  for (int i = 0; i < n; ++i) {
    const int a = 2 * i, b = 2 * ((i + 1) % n);
    idx.insert(idx.end(), {a, a + 1, b, b, a + 1, b + 1});
  }
  SDL_RenderGeometry(r, nullptr, v.data(), static_cast<int>(v.size()), idx.data(), static_cast<int>(idx.size()));
}

void fill_circle(SDL_Renderer *r, float cx, float cy, float radius, SDL_FColor c) {
  fill_rounded(r, {cx - radius, cy - radius, 2 * radius, 2 * radius}, radius, c);
}

void fill_glow(SDL_Renderer *r, float cx, float cy, float radius, SDL_FColor c) {
  // Rings at falling alpha (a smooth fall, close to a Gaussian), as one mesh.
  constexpr int kRings = 12, kSegs = 64;
  std::vector<SDL_Vertex> v;
  std::vector<int> idx;
  vertex(v, cx, cy, c);
  for (int ring = 1; ring <= kRings; ++ring) {
    const float f = static_cast<float>(ring) / kRings;
    const float a = c.a * std::exp(-f * f * 3.2f) * (1 - f * f * f);
    for (int s = 0; s < kSegs; ++s) {
      const float ang = static_cast<float>(s) / kSegs * 6.2831853f;
      vertex(v, cx + radius * f * std::cos(ang), cy + radius * f * std::sin(ang), {c.r, c.g, c.b, a});
    }
  }
  for (int s = 0; s < kSegs; ++s) idx.insert(idx.end(), {0, 1 + s, 1 + (s + 1) % kSegs});
  for (int ring = 1; ring < kRings; ++ring) {
    const int a0 = 1 + (ring - 1) * kSegs, b0 = 1 + ring * kSegs;
    for (int s = 0; s < kSegs; ++s) {
      const int s1 = (s + 1) % kSegs;
      idx.insert(idx.end(), {a0 + s, b0 + s, a0 + s1, a0 + s1, b0 + s, b0 + s1});
    }
  }
  SDL_RenderGeometry(r, nullptr, v.data(), static_cast<int>(v.size()), idx.data(), static_cast<int>(idx.size()));
}

void thick_line(SDL_Renderer *r, float x0, float y0, float x1, float y1, float width, SDL_FColor c) {
  const float dx = x1 - x0, dy = y1 - y0, len = std::max(1e-4f, std::sqrt(dx * dx + dy * dy));
  const float nx = -dy / len * width / 2, ny = dx / len * width / 2;
  const SDL_Vertex v[4] = {{{x0 + nx, y0 + ny}, c, {0, 0}},
                           {{x1 + nx, y1 + ny}, c, {0, 0}},
                           {{x1 - nx, y1 - ny}, c, {0, 0}},
                           {{x0 - nx, y0 - ny}, c, {0, 0}}};
  const int idx[6] = {0, 1, 2, 0, 2, 3};
  SDL_RenderGeometry(r, nullptr, v, 4, idx, 6);
}

void stroke_arc(SDL_Renderer *r, float cx, float cy, float radius, float width, float a0, float a1, SDL_FColor c) {
  constexpr int kSegs = 32;
  std::vector<SDL_Vertex> v;
  std::vector<int> idx;
  for (int s = 0; s <= kSegs; ++s) {
    const float a = a0 + (a1 - a0) * static_cast<float>(s) / kSegs;
    vertex(v, cx + (radius + width / 2) * std::cos(a), cy + (radius + width / 2) * std::sin(a), c);
    vertex(v, cx + (radius - width / 2) * std::cos(a), cy + (radius - width / 2) * std::sin(a), c);
  }
  for (int s = 0; s < kSegs; ++s) {
    const int a = 2 * s, b = 2 * s + 2;
    idx.insert(idx.end(), {a, a + 1, b, b, a + 1, b + 1});
  }
  SDL_RenderGeometry(r, nullptr, v.data(), static_cast<int>(v.size()), idx.data(), static_cast<int>(idx.size()));
}

float ease_out_cubic(float t) {
  t = std::clamp(t, 0.0f, 1.0f);
  const float u = 1 - t;
  return 1 - u * u * u;
}

void Backdrop::release() {
  if (texture_) SDL_DestroyTexture(texture_);
  texture_ = nullptr;
  width_ = height_ = 0;
}

void Backdrop::draw(SDL_Renderer *r, int width, int height, float alpha) {
  if (width <= 0 || height <= 0) return;
  if (!texture_ || width != width_ || height != height_) {
    if (texture_) SDL_DestroyTexture(texture_);
    texture_ = SDL_CreateTexture(r, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STATIC, width, height);
    width_ = width;
    height_ = height;
    if (!texture_) return;
    std::vector<uint32_t> px(static_cast<size_t>(width) * height);
    const Col crimson = col(palette::kCrimson), deep = col(palette::kDeepCrimson), navy = col(palette::kNavy);
    const Col smoke = col(0x0c0814), rose = col(palette::kPaleRose), violet = col(palette::kViolet);
    const Col gold = col(palette::kGold);
    const float h = static_cast<float>(height), aspect = static_cast<float>(width) / h;
    for (int y = 0; y < height; ++y) {
      const float v = static_cast<float>(y) / h;
      // The sky: crimson high, deepening, into navy at the foot.
      const Col sky = v < 0.55f ? mix(crimson, deep, smoothstep(0.0f, 0.55f, v))
                                : mix(deep, navy, smoothstep(0.55f, 1.0f, v));
      for (int x = 0; x < width; ++x) {
        const float u = static_cast<float>(x) / h;  // in heights, so shapes stay round on any screen
        Col c = sky;
        // Dark smoke-like cloud, heavier in the upper sky.
        const float n = fbm(u * 2.4f, v * 2.4f + 0.3f * fbm(u * 1.2f + 4.0f, v * 1.2f));
        c = mix(c, smoke, smoothstep(0.42f, 0.78f, n) * (0.62f - 0.35f * v));
        // A huge pale rose bloom to the right, shading to violet at its rim.
        const float dx = u - aspect * 0.76f, dy = v - 0.40f;
        const float d = std::sqrt(dx * dx + dy * dy) / 0.36f;
        c = mix(c, violet, 0.20f * std::exp(-(d - 0.95f) * (d - 0.95f) / 0.05f));
        c = mix(c, rose, 0.30f * std::exp(-d * d * 2.4f));
        // Warm gold light low in the frame.
        const float gx = u - aspect * 0.30f, gy = v - 1.10f;
        const float g = std::exp(-(gx * gx + gy * gy) / (0.55f * 0.55f) * 2.2f);
        c = {c.r + gold.r * 0.45f * g, c.g + gold.g * 0.45f * g, c.b + gold.b * 0.45f * g};
        // Vignette, and a little noise so the dark gradients do not band.
        const float vx = u / aspect - 0.5f, vy = v - 0.5f;
        const float k = 1.0f - 0.42f * (vx * vx + vy * vy) * 2.0f;
        const float grain = (static_cast<float>(hash(x, y, 99) & 0xff) / 255.0f - 0.5f) * 1.6f;
        auto chan = [&](float ch) { return static_cast<uint32_t>(std::clamp(ch * k + grain, 0.0f, 255.0f)); };
        px[static_cast<size_t>(y) * width + x] = (chan(c.r) << 16) | (chan(c.g) << 8) | chan(c.b);
      }
    }
    SDL_UpdateTexture(texture_, nullptr, px.data(), width * 4);
  }
  SDL_SetTextureBlendMode(texture_, alpha < 1.0f ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE);
  SDL_SetTextureAlphaModFloat(texture_, alpha);
  SDL_RenderTexture(r, texture_, nullptr, nullptr);
}

namespace {

// The rose: layers of scalloped petals from the rim in, each turned a little from the one outside it, so they wind
// in to the heart. At (dx, dy) from the centre, in radii: whether it is on the rose, and where on its petal (0 deep
// in the petal's fold, 1 at its rim) and which layer (0 the outermost).
bool rose_petal(float dx, float dy, float &t, int &layer) {
  if (dx * dx + dy * dy >= 1.3f) return false;
  constexpr int kLayers = 9;
  // Each layer about a centre of its own, wandering round as the layers go in, so the petals wind to a heart set
  // off the middle; five broad petals outside, fewer and tighter toward the heart, each lobe a little different.
  float dist[kLayers], edge[kLayers + 1];
  for (int i = 0; i < kLayers; ++i) {
    const float fi = static_cast<float>(i);
    const float ox = 0.016f * fi * std::cos(0.9f * fi + 0.4f), oy = 0.014f * fi * std::sin(0.9f * fi + 0.4f) - 0.010f * fi;
    const float x = dx - ox, y = (dy - oy) * 1.08f;
    const float th = std::atan2(y, x);
    dist[i] = std::sqrt(x * x + y * y);
    const float ri = 1.0f - 0.104f * fi;
    const float lobes = i < 3 ? 2.5f : i < 6 ? 2.0f : 1.5f;
    const float scallop = std::sqrt(std::abs(std::cos(lobes * (th - 0.83f * fi))));
    const float wobble = 1.0f + 0.05f * std::sin(3.0f * th + 1.7f * fi) + 0.03f * std::sin(7.0f * th - fi);
    edge[i] = ri * (0.80f + 0.20f * scallop) * wobble;
  }
  edge[kLayers] = 0;
  layer = -1;
  for (int i = 0; i < kLayers; ++i)
    if (dist[i] < edge[i]) layer = i;
  if (layer < 0) return false;
  // Where in the layer: 0 against the edge of the layer inside it (in its shadow), 1 at the petal's own rim.
  const float d = dist[layer];
  const float inner = layer + 1 < kLayers ? edge[layer + 1] * d / std::max(1e-3f, dist[layer + 1]) : 0.0f;
  t = std::clamp((d - inner) / std::max(1e-3f, edge[layer] - inner), 0.0f, 1.0f);
  return true;
}

// The distance from (x, y) to the segment a-b, and where along it (0..1) the nearest point is.
float segment_distance(float x, float y, float ax, float ay, float bx, float by, float &along) {
  const float vx = bx - ax, vy = by - ay, wx = x - ax, wy = y - ay;
  along = std::clamp((wx * vx + wy * vy) / std::max(1e-6f, vx * vx + vy * vy), 0.0f, 1.0f);
  const float px = ax + vx * along - x, py = ay + vy * along - y;
  return std::sqrt(px * px + py * py);
}

}  // namespace

std::vector<uint32_t> side_panel_art(int w, int h) {
  std::vector<uint32_t> px(static_cast<size_t>(std::max(0, w)) * std::max(0, h));
  if (w <= 0 || h <= 0) return px;
  const float W = static_cast<float>(w), H = static_cast<float>(h);
  const Col crimson = col(palette::kCrimson), deep = col(palette::kDeepCrimson), navy = col(palette::kNavy);
  const Col deep_navy = col(palette::kDeepNavy), smoke = col(0x0c0814), gold = col(palette::kGold);
  const Col pale = col(0xf8ebee), pink = col(0xdba6bf), shade = col(0x5e3f86), silhouette = col(0x0f1534);
  const Col teal_hi = col(0x7d999b), teal_lo = col(palette::kTealDark);
  // The rose stands high, nearer the outer edge, cut by it on a wide panel; the band crosses low.
  const float R = std::min(0.27f * H, 0.62f * W);
  const float cx = W - R * 1.05f - std::min(0.05f * H, 0.1f * W), cy = 0.32f * H;
  const float band0 = 0.665f * H, band1 = 0.725f * H;
  // The stem: from behind the band up to the rose's foot, bowing toward the playfield; a leaf on each side.
  struct P {
    float x, y;
  };
  std::vector<P> stem;
  {
    const P b{cx + 0.04f * R, cy + 0.80f * R};
    const P a{cx + 0.30f * R, band0 + 2}, c{cx + 0.85f * R, (b.y + band0) / 2};
    for (int i = 0; i <= 40; ++i) {
      const float s = static_cast<float>(i) / 40, q = 1 - s;
      stem.push_back({q * q * a.x + 2 * q * s * c.x + s * s * b.x, q * q * a.y + 2 * q * s * c.y + s * s * b.y});
    }
  }
  const float stem_w = std::max(2.0f, 0.0085f * H);
  struct Leaf {
    float x, y, ux, uy, len, wid;
  };
  std::vector<Leaf> leaves;
  for (const auto &[at, side] : {std::pair{12, 1.0f}, std::pair{25, -1.0f}}) {
    const P p = stem[static_cast<size_t>(at)], q = stem[static_cast<size_t>(at + 1)];
    const float tx = q.x - p.x, ty = q.y - p.y, tl = std::max(1e-4f, std::sqrt(tx * tx + ty * ty));
    // Out from the stem at 55 degrees, toward the side given.
    const float ang = std::atan2(ty / tl, tx / tl) + side * 0.96f;
    leaves.push_back({p.x, p.y, std::cos(ang), std::sin(ang), 0.10f * H, 0.022f * H});
  }
  float box_x0 = W, box_x1 = 0;
  for (const P &p : stem) box_x0 = std::min(box_x0, p.x), box_x1 = std::max(box_x1, p.x);
  for (const Leaf &l : leaves) box_x0 = std::min(box_x0, l.x - l.len), box_x1 = std::max(box_x1, l.x + l.len);
  auto on_silhouette = [&](float x, float y) {
    if (y < cy || y > band0 + 4 || x < box_x0 - stem_w || x > box_x1 + stem_w) return false;
    for (size_t i = 0; i + 1 < stem.size(); ++i) {
      float along = 0;
      const float d = segment_distance(x, y, stem[i].x, stem[i].y, stem[i + 1].x, stem[i + 1].y, along);
      if (d < stem_w * (1.0f - 0.35f * (static_cast<float>(i) + along) / static_cast<float>(stem.size()))) return true;
    }
    for (const Leaf &l : leaves) {
      const float rx = x - l.x, ry = y - l.y;
      const float a = rx * l.ux + ry * l.uy, b = -rx * l.uy + ry * l.ux;
      if (a > 0 && a < l.len && std::abs(b) < l.wid * std::sin(3.14159265f * a / l.len)) return true;
    }
    return false;
  };
  for (int y = 0; y < h; ++y) {
    const float v = static_cast<float>(y) / H;
    for (int x = 0; x < w; ++x) {
      const float u = static_cast<float>(x) / H;
      Col c;
      if (static_cast<float>(y) < band0) {
        // The sky: crimson high, deepening toward the band, with dark cloud heavier high up.
        c = mix(crimson, deep, smoothstep(0.0f, 0.66f, v));
        const float n = fbm(u * 2.6f + 11.0f, v * 2.6f + 0.3f * fbm(u * 1.3f + 4.0f, v * 1.3f));
        c = mix(c, smoke, smoothstep(0.32f, 0.66f, n) * (0.88f - 0.50f * v));
        // A pale bloom about the rose.
        const float bx = (static_cast<float>(x) - cx) / R, by = (static_cast<float>(y) - cy) / R;
        c = mix(c, pink, 0.22f * std::exp(-(bx * bx + by * by) * 0.9f));
      } else if (static_cast<float>(y) < band1) {
        // The grey-teal band, lit along its top, dark along its foot.
        c = mix(teal_hi, teal_lo, (static_cast<float>(y) - band0) / (band1 - band0));
        if (static_cast<float>(y) < band0 + std::max(1.0f, 0.002f * H)) c = col(0xb9cfcf);
        if (static_cast<float>(y) >= band1 - std::max(1.0f, 0.002f * H)) c = mix(teal_lo, deep_navy, 0.6f);
      } else {
        // Navy ground, warmed by gold light low toward the playfield.
        c = mix(navy, deep_navy, smoothstep(0.725f, 1.0f, v));
        const float gx = (static_cast<float>(x) - W) / H, gy = v - 1.08f;
        c = mix(c, gold, 0.50f * std::exp(-(gx * gx + gy * gy) / 0.16f));
      }
      // The rose and its stem, four samples a pixel for clean edges.
      Col shape{0, 0, 0};
      float cover = 0;
      for (int s = 0; s < 4; ++s) {
        const float sx = static_cast<float>(x) + 0.25f + 0.5f * static_cast<float>(s & 1);
        const float sy = static_cast<float>(y) + 0.25f + 0.5f * static_cast<float>(s >> 1);
        float t = 0;
        int layer = 0;
        if (rose_petal((sx - cx) / R, (sy - cy) / R, t, layer)) {
          // Violet in the shadow each petal casts on the one outside it, pink across the petal, pale toward its
          // rim; the outer petals cooler, the heart deeper.
          const float lt = static_cast<float>(layer);
          Col p = t < 0.22f ? mix(shade, pink, t / 0.22f) : mix(pink, pale, std::min(1.0f, (t - 0.22f) / 0.6f));
          p = mix(p, col(0x9a86c4), 0.30f * std::max(0.0f, 1.0f - lt / 3));
          if (layer >= 6) p = mix(p, shade, 0.12f * (lt - 5));
          if (t > 0.95f) p = mix(p, Col{255, 255, 255}, 0.35f);
          shape = {shape.r + p.r, shape.g + p.g, shape.b + p.b};
          cover += 1;
        } else if (on_silhouette(sx, sy)) {
          shape = {shape.r + silhouette.r, shape.g + silhouette.g, shape.b + silhouette.b};
          cover += 1;
        }
      }
      if (cover > 0) c = mix(c, {shape.r / cover, shape.g / cover, shape.b / cover}, cover / 4);
      // Darker toward the outer edge and the foot, and a little grain so the dark gradients do not band.
      const float k = 1.0f - 0.30f * (1.0f - static_cast<float>(x) / W) * (1.0f - static_cast<float>(x) / W) -
                      0.15f * smoothstep(0.85f, 1.0f, v);
      const float grain = (static_cast<float>(hash(x, y, 41) & 0xff) / 255.0f - 0.5f) * 1.6f;
      auto chan = [&](float ch) { return static_cast<uint32_t>(std::clamp(ch * k + grain, 0.0f, 255.0f)); };
      px[static_cast<size_t>(y) * w + x] = (chan(c.r) << 16) | (chan(c.g) << 8) | chan(c.b);
    }
  }
  return px;
}

}  // namespace rg
