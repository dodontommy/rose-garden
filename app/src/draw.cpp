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

}  // namespace rg
