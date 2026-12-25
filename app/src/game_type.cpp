#include "game_type.h"

#include <algorithm>
#include <cmath>

#include "art.h"
#include "ink_log.h"
#include "utf8.h"

namespace rg {

void GameType::release() {
  for (FaceData &f : faces_) {
    if (f.tex) SDL_DestroyTexture(f.tex);
    f = FaceData{};
  }
}

void GameType::make(SDL_Renderer *r, const ArtSet &set, const ArtRecipe &recipe) {
  release();
  for (const TypeFaceSpec &spec : recipe.faces) {
    const auto piece = set.pieces.find(spec.piece);
    if (piece == set.pieces.end()) continue;
    const ArtImage &im = piece->second;
    const int rows = (spec.count + spec.cols - 1) / spec.cols;
    if (spec.x < 0 || spec.y < 0 || spec.x + spec.cols * spec.cell_w > im.w || spec.y + rows * spec.cell_h > im.h)
      continue;
    FaceData &f = faces_[static_cast<size_t>(spec.face)];
    f.px = im.px;
    f.piece_w = im.w;
    f.piece_h = im.h;
    f.cell_h = std::min(spec.cell_h, 32);
    f.gap = spec.gap;
    f.space = spec.space;
    auto at = [&](int x, int y) { return im.px[static_cast<size_t>(y) * im.w + x]; };
    for (int i = 0; i < spec.count; ++i) {
      char32_t code = spec.first + static_cast<char32_t>(i);
      if (code == 0x7f) continue;  // DEL: not a character
      for (const CodeSwap &s : spec.swaps)
        if (s.code == code) code = s.shows;
      const int cx = spec.x + (i % spec.cols) * spec.cell_w, cy = spec.y + (i / spec.cols) * spec.cell_h;
      int left = spec.cell_w, right = -1;
      for (int x = 0; x < spec.cell_w; ++x)
        for (int y = 0; y < spec.cell_h; ++y)
          if (at(cx + x, cy + y) >> 24) {
            left = std::min(left, x);
            right = std::max(right, x);
          }
      Glyph g;
      if (right < 0) {
        if (code != U' ') continue;  // an empty cell is no glyph
        g.advance = spec.space;
      } else {
        g.src = {cx + left, cy, right - left + 1, f.cell_h};
        g.advance = g.src.w + spec.gap;
        g.ink = true;
        for (int y = 0; y < f.cell_h; ++y) {
          g.left[y] = g.right[y] = g.core_left[y] = g.core_right[y] = -1;
          for (int x = left; x <= right; ++x) {
            const uint32_t p = at(cx + x, cy + y);
            if (!(p >> 24)) continue;
            if (g.left[y] < 0) g.left[y] = static_cast<int8_t>(x - left);
            g.right[y] = static_cast<int8_t>(x - left);
            // Bright ink: the letter's body, not the shaded pixels along its edges (red, green and blue weighted
            // 3:6:1, above 59% of white).
            if (3 * ((p >> 16) & 0xff) + 6 * ((p >> 8) & 0xff) + (p & 0xff) > 1500) {
              if (g.core_left[y] < 0) g.core_left[y] = static_cast<int8_t>(x - left);
              g.core_right[y] = static_cast<int8_t>(x - left);
            }
          }
        }
      }
      f.glyphs[code] = g;
    }
    // Numerals in equal columns, each centred in the widest one's width, as a score is set.
    int tab = 0;
    for (char32_t d = U'0'; d <= U'9'; ++d)
      if (auto it = f.glyphs.find(d); it != f.glyphs.end()) tab = std::max(tab, it->second.src.w);
    for (char32_t d = U'0'; d <= U'9'; ++d)
      if (auto it = f.glyphs.find(d); it != f.glyphs.end()) {
        it->second.offset = (tab - it->second.src.w) / 2;
        it->second.advance = tab + spec.gap;
        it->second.numeral = true;
      }
    f.tab = tab;
    // Glyphs set lower than their cells, and how far below the cell's foot their ink then reaches.
    for (const GlyphDrop &d : spec.drops)
      if (auto it = f.glyphs.find(d.code); it != f.glyphs.end() && it->second.ink) {
        Glyph &g = it->second;
        g.drop = std::clamp(d.rows, 0, f.cell_h - 1);
        int last = -1;
        for (int y = 0; y < f.cell_h; ++y)
          if (g.left[y] >= 0) last = y;
        f.descent = std::max(f.descent, last + 1 + g.drop - f.cell_h);
      }
    // The capitals' top and foot, from H (or 0 in a face of numerals). A face with its own shadow: its black is not
    // the letter.
    const auto ref = f.glyphs.count(U'H') ? f.glyphs.find(U'H') : f.glyphs.find(U'0');
    if (ref != f.glyphs.end() && ref->second.ink) {
      const SDL_Rect &s = ref->second.src;
      int top = spec.cell_h, foot = 0;
      for (int y = 0; y < s.h; ++y)
        for (int x = 0; x < s.w; ++x) {
          const uint32_t p = at(s.x + x, s.y + y);
          if (!(p >> 24) || (spec.shadow && (p & 0xffffff) == 0)) continue;
          top = std::min(top, y);
          foot = std::max(foot, y + 1);
        }
      f.cap_top = top;
      f.baseline = foot;
    } else {
      f.baseline = spec.cell_h;
    }
    f.tex = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, im.w, im.h);
    if (!f.tex) {
      f = FaceData{};
      continue;
    }
    SDL_UpdateTexture(f.tex, nullptr, im.px.data(), im.w * 4);
    SDL_SetTextureBlendMode(f.tex, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(f.tex, SDL_SCALEMODE_NEAREST);
    f.ok = !f.glyphs.empty();
  }
}

bool GameType::ok(Face f) const { return data(f).ok; }

const GameType::Glyph *GameType::glyph(Face f, char32_t cp) const {
  const FaceData &d = data(f);
  const auto it = d.glyphs.find(cp);
  return it == d.glyphs.end() ? nullptr : &it->second;
}

bool GameType::covers(Face f, std::string_view utf8) const {
  if (!ok(f)) return false;
  for (size_t i = 0; i < utf8.size();)
    if (!glyph(f, next_code_point(utf8, i))) return false;
  return true;
}

int GameType::cell_height(Face f) const { return data(f).cell_h; }
int GameType::cap_top(Face f) const { return data(f).cap_top; }
int GameType::baseline(Face f) const { return data(f).baseline; }
int GameType::descent(Face f) const { return drops_ ? data(f).descent : 0; }

std::vector<GameType::Placed> GameType::layout(std::string_view utf8, Face f, int *width) const {
  std::vector<Placed> out;
  layout(utf8, f, width, out);
  return out;
}

namespace {
// The glyphs placed for width and draw, kept (GameType::layout).
std::vector<GameType::Placed> &kept_placed() {
  thread_local std::vector<GameType::Placed> v;
  return v;
}
}  // namespace

void GameType::layout(std::string_view utf8, Face f, int *width, std::vector<Placed> &out) const {
  const FaceData &d = data(f);
  out.clear();
  int pen = 0;         // where the next glyph may start when nothing is before it (after a space)
  int edge = 0;         // the right of the ink so far
  const Glyph *prev = nullptr;
  int prev_x = 0;
  for (size_t i = 0; i < utf8.size();) {
    const Glyph *g = glyph(f, next_code_point(utf8, i));
    if (!g) continue;
    if (!g->ink) {
      pen = std::max(pen, edge + d.gap) + g->advance;
      prev = nullptr;
      continue;
    }
    int x;
    if (!prev) {
      x = std::max(pen, edge > 0 ? edge + d.gap : 0) + g->offset;
    } else if (prev->numeral && g->numeral) {
      // Equal columns: the column after the one before, the numeral centred in it.
      x = prev_x - prev->offset + d.tab + d.gap + g->offset;
    } else {
      // As close as the ink allows, row by row, each row also kept clear of the rows beside it. Rows are compared
      // where they land on the line, so a dropped glyph's tail may tuck under the letter before it.
      int need = -1000;
      const int dg = drop_of(*g), dp = drop_of(*prev);
      if (dg == 0 && dp == 0) {
        for (int y = 0; y < d.cell_h; ++y) {
          if (g->left[y] < 0) continue;
          for (int dy = -1; dy <= 1; ++dy) {
            const int py = y + dy;
            if (py < 0 || py >= d.cell_h || prev->right[py] < 0) continue;
            need = std::max(need, prev_x + prev->right[py] + 1 + d.gap - g->left[y]);
          }
        }
      } else {
        // Beside a dropped glyph the two meet where its thin lead-in or tail faces the other's edge (a p's
        // serif against an s's top), and the rule above leaves a hole between their bodies ("Dis play"). There,
        // rows are compared on their own row only: the bright ink kept `gap` apart, the shaded edge pixels allowed
        // to meet but never to overlap. That sets such pairs one pixel closer, as evenly as the others read.
        for (int y = 0; y < d.cell_h; ++y) {
          const int py = y + dg - dp;
          if (g->left[y] < 0 || py < 0 || py >= d.cell_h || prev->right[py] < 0) continue;
          need = std::max(need, prev_x + prev->right[py] + 1 - g->left[y]);
          if (g->core_left[y] >= 0 && prev->core_right[py] >= 0)
            need = std::max(need, prev_x + prev->core_right[py] + 1 + d.gap - g->core_left[y]);
        }
      }
      // Glyphs that share no rows (a comma after a capital) still follow each other.
      x = need == -1000 ? prev_x + prev->src.w + d.gap : std::max(need, prev_x + std::max(1, prev->src.w / 3));
    }
    out.push_back({g, x});
    edge = std::max(edge, x + g->src.w);
    pen = edge;
    prev = g;
    prev_x = x;
  }
  if (width) *width = std::max(edge, pen);
}

float GameType::width(std::string_view utf8, Face f, int k) const {
  int w = 0;
  layout(utf8, f, &w, kept_placed());
  return static_cast<float>(w * k);
}

float GameType::draw(std::string_view utf8, float x, float top, Face f, int k, SDL_FColor tint) {
  const FaceData &d = data(f);
  if (!d.ok || k < 1) return x;
  SDL_SetTextureColorModFloat(d.tex, tint.r, tint.g, tint.b);
  SDL_SetTextureAlphaModFloat(d.tex, tint.a);
  SDL_Renderer *r = SDL_GetRendererFromTexture(d.tex);
  // Whole pixels: every glyph pixel lands on a k x k square of the screen.
  const float pen = std::round(x), y = std::round(top);
  int w = 0;
  float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;  // the ink drawn (for the self-test's measure)
  std::vector<Placed> &placed = kept_placed();
  layout(utf8, f, &w, placed);
  for (const Placed &p : placed) {
    const SDL_FRect src{static_cast<float>(p.g->src.x), static_cast<float>(p.g->src.y), static_cast<float>(p.g->src.w),
                        static_cast<float>(p.g->src.h)};
    const SDL_FRect dst{pen + static_cast<float>(p.x * k), y + static_cast<float>(drop_of(*p.g) * k),
                        src.w * static_cast<float>(k), src.h * static_cast<float>(k)};
    SDL_RenderTexture(r, d.tex, &src, &dst);
    if (ink_log().on && p.g->ink) {
      int top = -1, bottom = -1;
      for (int row = 0; row < static_cast<int>(p.g->left.size()) && row < p.g->src.h; ++row)
        if (p.g->left[static_cast<size_t>(row)] >= 0) {
          if (top < 0) top = row;
          bottom = row;
        }
      if (top >= 0) {
        x0 = std::min(x0, dst.x);
        x1 = std::max(x1, dst.x + dst.w);
        y0 = std::min(y0, dst.y + static_cast<float>(top * k));
        y1 = std::max(y1, dst.y + static_cast<float>((bottom + 1) * k));
      }
    }
  }
  if (ink_log().on && x1 > x0)
    ink_log().add(r, utf8, {x0, y0, x1 - x0, y1 - y0}, tint.a, static_cast<float>((baseline(f) - cap_top(f)) * k));
  SDL_SetTextureColorModFloat(d.tex, 1, 1, 1);
  SDL_SetTextureAlphaModFloat(d.tex, 1);
  return pen + static_cast<float>(w * k);
}

uint32_t GameType::source_pixel(Face f, int x, int y) const {
  const FaceData &d = data(f);
  if (x < 0 || y < 0 || x >= d.piece_w || y >= d.piece_h) return 0;
  return d.px[static_cast<size_t>(y) * d.piece_w + x];
}

}  // namespace rg
