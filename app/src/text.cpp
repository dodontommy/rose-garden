#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "text.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <iterator>

#include "ink_log.h"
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
  kerns_.clear();
  advances_.clear();
}

int Text::kern(Weight w, char32_t prev, char32_t cp) const {
  // The face's kerning tables are searched for each pair (a long search in these OpenType faces): each pair once.
  const uint64_t key = (static_cast<uint64_t>(w) << 62) | (static_cast<uint64_t>(prev & 0x1fffff) << 21) | (cp & 0x1fffff);
  if (const auto it = kerns_.find(key); it != kerns_.end()) return it->second;
  const int k = stbtt_GetCodepointKernAdvance(&face(w).info, static_cast<int>(prev), static_cast<int>(cp));
  kerns_.emplace(key, k);
  return k;
}

int Text::advance(Weight w, char32_t cp) const {
  const uint64_t key = (static_cast<uint64_t>(w) << 62) | cp;
  if (const auto it = advances_.find(key); it != advances_.end()) return it->second;
  int a = 0, lsb = 0;
  stbtt_GetCodepointHMetrics(&face(w).info, static_cast<int>(cp), &a, &lsb);
  advances_.emplace(key, a);
  return a;
}

std::string Text::init(SDL_Renderer *renderer, const std::filesystem::path &dir) {
  renderer_ = renderer;
  const char *names[3] = {"NotoSansJP-Regular.otf", "NotoSansJP-Bold.otf", "NotoSerifJP-SemiBold.otf"};
  for (int i = 0; i < 3; ++i) {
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
  const uint64_t key = (static_cast<uint64_t>(w) << 62) | (static_cast<uint64_t>(size) << 32) | cp;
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

int Text::size_of(Weight w, float px) const {
  return std::max(pixel_size(px), least_size_[static_cast<int>(w)]);
}

float Text::cap_height(Weight w, float px) const {
  if (face(w).data.empty()) return 0;
  int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
  if (!stbtt_GetCodepointBox(&face(w).info, 'H', &x0, &y0, &x1, &y1)) return 0;
  return static_cast<float>(y1) * scale(w, size_of(w, px));
}

float Text::size_for_cap(Weight w, float cap) const {
  if (face(w).data.empty() || cap <= 0) return 1;
  int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
  if (!stbtt_GetCodepointBox(&face(w).info, 'H', &x0, &y0, &x1, &y1) || y1 <= 0) return 1;
  int size = 1;
  while (size < 400 && static_cast<float>(y1) * scale(w, size) < cap - 0.01f) ++size;
  return static_cast<float>(size);
}

void Text::set_least_cap(float cap) {
  if (cap == least_cap_) return;
  least_cap_ = cap;
  for (int i = 0; i < 3; ++i)
    least_size_[i] = cap > 0 ? static_cast<int>(size_for_cap(static_cast<Weight>(i), cap)) : 1;
}

float Text::width(std::string_view utf8, Weight w, float px, float tracking) const {
  const int size = size_of(w, px);
  const float s = scale(w, size);
  float x = 0;
  char32_t prev = 0;
  for (size_t i = 0; i < utf8.size();) {
    const char32_t cp = next_code_point(utf8, i);
    if (prev) x += s * static_cast<float>(kern(w, prev, cp));
    x += s * static_cast<float>(advance(w, cp)) + tracking * static_cast<float>(size);
    prev = cp;
  }
  return utf8.empty() ? 0 : x - tracking * static_cast<float>(size);
}

InkLog &ink_log() {
  static InkLog log;
  return log;
}

float Text::draw(std::string_view utf8, float x, float y, Weight w, float px, SDL_FColor color, float tracking) {
  if (!atlas_) return x;
  const int size = size_of(w, px);
  const float s = scale(w, size);
  SDL_SetTextureColorModFloat(atlas_, color.r, color.g, color.b);
  SDL_SetTextureAlphaModFloat(atlas_, color.a);
  char32_t prev = 0;
  const float baseline = std::round(y);
  float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;  // the ink drawn
  for (size_t i = 0; i < utf8.size();) {
    const char32_t cp = next_code_point(utf8, i);
    if (prev) x += s * static_cast<float>(kern(w, prev, cp));
    const Glyph &g = glyph(w, size, cp);
    if (!g.empty) {
      const SDL_FRect dst{std::round(x) + g.x0, baseline + g.y0, g.src.w, g.src.h};
      SDL_RenderTexture(renderer_, atlas_, &g.src, &dst);
      x0 = std::min(x0, dst.x);
      y0 = std::min(y0, dst.y);
      x1 = std::max(x1, dst.x + dst.w);
      y1 = std::max(y1, dst.y + dst.h);
    }
    x += s * g.advance + tracking * static_cast<float>(size);
    prev = cp;
  }
  if (ink_log().on && x1 > x0) ink_log().add(renderer_, utf8, {x0, y0, x1 - x0, y1 - y0}, color.a, cap_height(w, px));
  return x;
}

std::string Text::missing_glyphs(std::string_view utf8, Weight w) const {
  std::string out;
  for (size_t i = 0; i < utf8.size();) {
    const size_t at = i;
    const char32_t cp = next_code_point(utf8, i);
    if (cp == ' ' || cp == '\n') continue;
    if (stbtt_FindGlyphIndex(&face(w).info, static_cast<int>(cp)) == 0) {
      const std::string_view c = utf8.substr(at, i - at);
      if (out.find(c) == std::string::npos) out += c;
    }
  }
  return out;
}

float Text::ascent(Weight w, float px) const {
  int a = 0, d = 0, gap = 0;
  stbtt_GetFontVMetrics(&face(w).info, &a, &d, &gap);
  return static_cast<float>(a) * scale(w, size_of(w, px));
}

float Text::descent(Weight w, float px) const {
  int a = 0, d = 0, gap = 0;
  stbtt_GetFontVMetrics(&face(w).info, &a, &d, &gap);
  return -static_cast<float>(d) * scale(w, size_of(w, px));
}

namespace {

bool cjk(char32_t c) { return (c >= 0x2E80 && c <= 0x9FFF) || (c >= 0xF900 && c <= 0xFAFF) || (c >= 0xFF00 && c <= 0xFFEF); }
bool no_break_before(char32_t c) {
  for (const char32_t k : U"、。，．・：；？！ー）」』】〉》〕ぁぃぅぇぉっゃゅょァィゥェォッャュョ％")
    if (k && c == k) return true;
  return false;
}
bool no_break_after(char32_t c) {
  for (const char32_t k : U"（「『【〈《〔")
    if (k && c == k) return true;
  return false;
}

}  // namespace

std::vector<std::string> Text::wrap(std::string_view utf8, Weight w, float px, float max_width) const {
  return wrap_text(utf8, [&](std::string_view line) { return width(line, w, px); }, max_width);
}

const std::vector<uint8_t> *Text::cell_glyph(char32_t c, Weight w, int em) {
  const stbtt_fontinfo &info = face(w).info;
  if (face(w).data.empty() || em < 1) return nullptr;
  const uint64_t key = (static_cast<uint64_t>(w) << 62) | (static_cast<uint64_t>(em) << 32) | c;
  if (const auto it = cells_.find(key); it != cells_.end()) return it->second.empty() ? nullptr : &it->second;
  std::vector<uint8_t> &dots = cells_[key];
  if (stbtt_FindGlyphIndex(&info, static_cast<int>(c)) == 0) return nullptr;
  dots.assign(static_cast<size_t>(em) * em, 0);
  const float s = scale(w, em);
  int advance = 0, lsb = 0, x0, y0, x1, y1;
  stbtt_GetCodepointHMetrics(&info, static_cast<int>(c), &advance, &lsb);
  stbtt_GetCodepointBitmapBox(&info, static_cast<int>(c), s, s, &x0, &y0, &x1, &y1);
  const int bw = x1 - x0, bh = y1 - y0;
  if (bw <= 0 || bh <= 0) return &dots;
  std::vector<unsigned char> cover(static_cast<size_t>(bw) * bh);
  stbtt_MakeCodepointBitmap(&info, cover.data(), bw, bh, bw, s, s, static_cast<int>(c));
  // The em box fills the cell: its baseline 0.88 down, as the Japanese faces are drawn; a narrower letter centred,
  // and one that would hang out of the cell moved into it.
  auto inside = [em](int at, int size) { return size >= em ? 0 : std::clamp(at, 0, em - size); };
  const int left = inside(x0 + static_cast<int>(std::lround((static_cast<float>(em) - s * static_cast<float>(advance)) / 2)), bw);
  const int top = inside(y0 + static_cast<int>(std::lround(static_cast<float>(em) * 0.88f)), bh);
  // A dot is on from a little over half covered, so close strokes in small kanji stay apart.
  constexpr int kOn = 140;
  for (int y = 0; y < std::min(bh, em); ++y)
    for (int x = 0; x < std::min(bw, em); ++x)
      dots[static_cast<size_t>(top + y) * em + left + x] = cover[static_cast<size_t>(y) * bw + x] >= kOn;
  return &dots;
}

std::vector<std::string> wrap_text(std::string_view utf8, const std::function<float(std::string_view)> &width,
                                   float max_width) {
  // Pieces that stay together: a word with the space before it (a path's folders apart), or one Japanese character
  // with what may not be parted from it.
  std::vector<std::string> pieces;
  std::string cur;
  char32_t prev = 0;
  for (size_t i = 0; i < utf8.size();) {
    const size_t at = i;
    const char32_t c = next_code_point(utf8, i);
    const std::string_view bytes = utf8.substr(at, i - at);
    bool split = false;
    if (c == ' ') split = !cur.empty() && prev != ' ';
    else if (prev == ' ') split = false;
    else if (prev == '\\' || prev == '/') split = true;  // a long path may break after a folder's name
    else if (prev && (cjk(c) || cjk(prev)) && !no_break_before(c) && !no_break_after(prev)) split = true;
    if (split && !cur.empty()) {
      pieces.push_back(cur);
      cur.clear();
    }
    cur += bytes;
    prev = c;
  }
  if (!cur.empty()) pieces.push_back(cur);
  std::vector<std::string> lines;
  std::string line;
  for (const std::string &piece : pieces) {
    const std::string trial = line + piece;
    if (!line.empty() && width(trial) > max_width) {
      lines.push_back(line);
      line = piece[0] == ' ' ? piece.substr(1) : piece;
    } else {
      line = trial;
    }
  }
  if (!line.empty()) lines.push_back(line);
  for (std::string &l : lines)
    while (!l.empty() && l.back() == ' ') l.pop_back();
  return lines;
}

}  // namespace rg
