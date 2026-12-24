#include "draw.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace rg {
namespace {

void vertex(std::vector<SDL_Vertex> &v, float x, float y, SDL_FColor c) { v.push_back({{x, y}, c, {0, 0}}); }

// The meshes' vertices and indices, kept from one shape to the next (each drawing thread its own): drawing takes no
// memory once they have grown to the largest shape.
std::vector<SDL_Vertex> &mesh_vertices() {
  thread_local std::vector<SDL_Vertex> v;
  v.clear();
  return v;
}
std::vector<int> &mesh_indices() {
  thread_local std::vector<int> i;
  i.clear();
  return i;
}

}  // namespace

void fill_rect(SDL_Renderer *r, const SDL_FRect &rect, SDL_FColor c) {
  SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
  SDL_SetRenderDrawColorFloat(r, c.r, c.g, c.b, c.a);
  SDL_RenderFillRect(r, &rect);
}

void fill_polygon(SDL_Renderer *r, const std::vector<SDL_FPoint> &points, SDL_FColor c) {
  if (points.size() < 3) return;
  std::vector<SDL_Vertex> v;
  std::vector<int> idx;
  for (const SDL_FPoint &p : points) vertex(v, p.x, p.y, c);
  for (int i = 1; i + 1 < static_cast<int>(points.size()); ++i) idx.insert(idx.end(), {0, i, i + 1});
  SDL_RenderGeometry(r, nullptr, v.data(), static_cast<int>(v.size()), idx.data(), static_cast<int>(idx.size()));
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
  std::vector<SDL_Vertex> &v = mesh_vertices();
  vertex(v, rect.x + rect.w / 2, rect.y + rect.h / 2, c);
  constexpr int kSteps = 10;
  const float cx[4] = {rect.x + rect.w - radius, rect.x + radius, rect.x + radius, rect.x + rect.w - radius};
  const float cy[4] = {rect.y + radius, rect.y + radius, rect.y + rect.h - radius, rect.y + rect.h - radius};
  for (int corner = 0; corner < 4; ++corner)
    for (int s = 0; s <= kSteps; ++s) {
      const float a = (static_cast<float>(corner) + static_cast<float>(s) / kSteps) * 1.5707963f;
      vertex(v, cx[corner] + radius * std::cos(a), cy[corner] - radius * std::sin(a), c);
    }
  std::vector<int> &idx = mesh_indices();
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
  std::vector<SDL_Vertex> &v = mesh_vertices();
  for (int corner = 0; corner < 4; ++corner)
    for (int s = 0; s <= kSteps; ++s) {
      const float a = (static_cast<float>(corner) + static_cast<float>(s) / kSteps) * 1.5707963f;
      const float ca = std::cos(a), sa = std::sin(a);
      vertex(v, cx[corner] + radius * ca, cy[corner] - radius * sa, c);
      vertex(v, cx[corner] + inner * ca, cy[corner] - inner * sa, c);
    }
  std::vector<int> &idx = mesh_indices();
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
  std::vector<SDL_Vertex> &v = mesh_vertices();
  std::vector<int> &idx = mesh_indices();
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
  std::vector<SDL_Vertex> &v = mesh_vertices();
  std::vector<int> &idx = mesh_indices();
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

}  // namespace rg
