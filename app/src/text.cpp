#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "text.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <iterator>

#include "utf8.h"

namespace rg {
namespace {

// Coverage to alpha: a slight lift, so light type on dark ground keeps its weight once blended.
const std::array<uint8_t, 256> &alpha_curve() {
  static const std::array<uint8_t, 256> table = [] {
    std::array<uint8_t, 256> t{};
    for (int i = 0; i < 256; ++i) t[i] = static_cast<uint8_t>(std::lround(255.0 * std::pow(i / 255.0, 0.85)));
    return t;
  }();
  return table;
}

int pixel_size(float px) { return std::max(1, static_cast<int>(std::lround(px))); }

}  // namespace

void Text::release() {
  if (atlas_) SDL_DestroyTexture(atlas_);
  atlas_ = nullptr;
  glyphs_.clear();
}

std::string Text::init(SDL_Renderer *renderer, const std::filesystem::path &dir) {
  renderer_ = renderer;
  const char *names[2] = {"NotoSansJP-Regular.otf", "NotoSansJP-Bold.otf"};
  for (int i = 0; i < 2; ++i) {
    const std::filesystem::path path = dir / names[i];
    std::ifstream in(path, std::ios::binary);
    if (!in) return "cannot open the font " + path_to_utf8(path);
    faces_[i].data.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    const unsigned char *d = faces_[i].data.data();
    if (faces_[i].data.empty() || !stbtt_InitFont(&faces_[i].info, d, stbtt_GetFontOffsetForIndex(d, 0)))
      return "cannot read the font " + path_to_utf8(path);
  }
  atlas_ = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, kAtlas, kAtlas);
  if (!atlas_) return std::string("cannot make the glyph atlas: ") + SDL_GetError();
  SDL_SetTextureBlendMode(atlas_, SDL_BLENDMODE_BLEND);
  SDL_SetTextureScaleMode(atlas_, SDL_SCALEMODE_NEAREST);
  reset_atlas();
  return {};
}

void Text::reset_atlas() {
  glyphs_.clear();
  shelf_x_ = shelf_y_ = shelf_h_ = 0;
}

float Text::scale(Weight w, int size) const {
  return stbtt_ScaleForMappingEmToPixels(&face(w).info, static_cast<float>(size));
}

const Text::Glyph &Text::glyph(Weight w, int size, char32_t cp) {
  const uint64_t key = (static_cast<uint64_t>(w == Weight::kBold) << 63) | (static_cast<uint64_t>(size) << 32) | cp;
  if (auto it = glyphs_.find(key); it != glyphs_.end()) return it->second;
  const stbtt_fontinfo &info = face(w).info;
  const float s = scale(w, size);
  Glyph g;
  int advance = 0, lsb = 0;
  stbtt_GetCodepointHMetrics(&info, static_cast<int>(cp), &advance, &lsb);
  g.advance = static_cast<float>(advance);
  int x0, y0, x1, y1;
  stbtt_GetCodepointBitmapBox(&info, static_cast<int>(cp), s, s, &x0, &y0, &x1, &y1);
  const int bw = x1 - x0, bh = y1 - y0;
  if (bw > 0 && bh > 0 && bw + 2 < kAtlas && bh + 2 < kAtlas) {
    if (shelf_x_ + bw + 2 > kAtlas) {
      shelf_x_ = 0;
      shelf_y_ += shelf_h_;
      shelf_h_ = 0;
    }
    if (shelf_y_ + bh + 2 > kAtlas) {
      reset_atlas();  // full: start again (the glyphs in use are drawn again on demand)
    }
    std::vector<unsigned char> cover(static_cast<size_t>(bw) * bh);
    stbtt_MakeCodepointBitmap(&info, cover.data(), bw, bh, bw, s, s, static_cast<int>(cp));
    std::vector<uint8_t> rgba(cover.size() * 4);
    const auto &curve = alpha_curve();
    for (size_t i = 0; i < cover.size(); ++i) {
      rgba[i * 4 + 0] = rgba[i * 4 + 1] = rgba[i * 4 + 2] = 255;
      rgba[i * 4 + 3] = curve[cover[i]];
    }
    const SDL_Rect dst{shelf_x_ + 1, shelf_y_ + 1, bw, bh};
    SDL_UpdateTexture(atlas_, &dst, rgba.data(), bw * 4);
    g.src = {static_cast<float>(dst.x), static_cast<float>(dst.y), static_cast<float>(bw), static_cast<float>(bh)};
    g.x0 = static_cast<float>(x0);
    g.y0 = static_cast<float>(y0);
    g.empty = false;
    shelf_x_ += bw + 2;
    shelf_h_ = std::max(shelf_h_, bh + 2);
  }
  return glyphs_.emplace(key, g).first->second;
}

float Text::width(std::string_view utf8, Weight w, float px, float tracking) const {
  const int size = pixel_size(px);
  const stbtt_fontinfo &info = face(w).info;
  const float s = scale(w, size);
  float x = 0;
  char32_t prev = 0;
  for (size_t i = 0; i < utf8.size();) {
    const char32_t cp = next_code_point(utf8, i);
    int advance = 0, lsb = 0;
    stbtt_GetCodepointHMetrics(&info, static_cast<int>(cp), &advance, &lsb);
    if (prev) x += s * static_cast<float>(stbtt_GetCodepointKernAdvance(&info, static_cast<int>(prev),
                                                                        static_cast<int>(cp)));
    x += s * static_cast<float>(advance) + tracking * static_cast<float>(size);
    prev = cp;
  }
  return utf8.empty() ? 0 : x - tracking * static_cast<float>(size);
}

float Text::draw(std::string_view utf8, float x, float y, Weight w, float px, SDL_FColor color, float tracking) {
  if (!atlas_) return x;
  const int size = pixel_size(px);
  const stbtt_fontinfo &info = face(w).info;
  const float s = scale(w, size);
  SDL_SetTextureColorModFloat(atlas_, color.r, color.g, color.b);
  SDL_SetTextureAlphaModFloat(atlas_, color.a);
  char32_t prev = 0;
  const float baseline = std::round(y);
  for (size_t i = 0; i < utf8.size();) {
    const char32_t cp = next_code_point(utf8, i);
    if (prev) x += s * static_cast<float>(stbtt_GetCodepointKernAdvance(&info, static_cast<int>(prev),
                                                                        static_cast<int>(cp)));
    const Glyph &g = glyph(w, size, cp);
    if (!g.empty) {
      const SDL_FRect dst{std::round(x) + g.x0, baseline + g.y0, g.src.w, g.src.h};
      SDL_RenderTexture(renderer_, atlas_, &g.src, &dst);
    }
    x += s * g.advance + tracking * static_cast<float>(size);
    prev = cp;
  }
  return x;
}

float Text::ascent(Weight w, float px) const {
  int a = 0, d = 0, gap = 0;
  stbtt_GetFontVMetrics(&face(w).info, &a, &d, &gap);
  return static_cast<float>(a) * scale(w, pixel_size(px));
}

float Text::descent(Weight w, float px) const {
  int a = 0, d = 0, gap = 0;
  stbtt_GetFontVMetrics(&face(w).info, &a, &d, &gap);
  return -static_cast<float>(d) * scale(w, pixel_size(px));
}

std::vector<std::string> Text::wrap(std::string_view utf8, Weight w, float px, float max_width) const {
  std::vector<std::string> lines;
  std::string line;
  size_t i = 0;
  while (i < utf8.size()) {
    size_t j = utf8.find(' ', i);
    if (j == std::string_view::npos) j = utf8.size();
    const std::string word(utf8.substr(i, j - i));
    const std::string trial = line.empty() ? word : line + " " + word;
    if (!line.empty() && width(trial, w, px) > max_width) {
      lines.push_back(line);
      line = word;
    } else {
      line = trial;
    }
    i = j + 1;
  }
  if (!line.empty()) lines.push_back(line);
  return lines;
}

}  // namespace rg
