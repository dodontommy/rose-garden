#include "screens.h"

#include <algorithm>
#include <cmath>

#include "ink_log.h"
#include "strings.h"
#include "utf8.h"

namespace rg {
namespace {

using namespace palette;

// Without the fonts (they ship beside the program) the words still reach the player, in SDL's built-in type.
void draw_plain(SDL_Renderer *r, int width, int height, const Message &m) {
  const float scale = std::max(1.0f, std::floor(static_cast<float>(height) / 360.0f));
  SDL_SetRenderScale(r, scale, scale);
  SDL_SetRenderDrawColorFloat(r, 0.96f, 0.92f, 0.84f, 1);
  float y = 24;
  auto line = [&](const std::string &s) {
    SDL_RenderDebugText(r, 24, y, s.c_str());
    y += 14;
  };
  line(m.title);
  line(m.context);
  for (const auto &[file, what] : m.rows) line(file + ": " + what);
  for (const auto &p : m.paragraphs) line(p);
  for (const auto &[key, what] : m.keys) line(key + "  " + what);
  SDL_SetRenderScale(r, 1, 1);
  (void)width;
}

// `s` shortened in the middle with an ellipsis until it is no wider than `max_width` (a path keeps its drive and
// its file name).
std::string elide_middle(const Text &text, const std::string &s, Weight w, float px, float max_width) {
  if (text.width(s, w, px) <= max_width) return s;
  std::vector<size_t> starts;  // where each code point begins
  for (size_t i = 0; i < s.size();) {
    starts.push_back(i);
    next_code_point(s, i);
  }
  const size_t n = starts.size();
  auto cut = [&](size_t keep) {
    const size_t head = keep / 2, tail = keep - head;
    return s.substr(0, starts[head]) + "…" + s.substr(starts[n - tail]);
  };
  size_t lo = 0, hi = n - 1;  // the longest `keep` that fits
  while (lo < hi) {
    const size_t mid = (lo + hi + 1) / 2;
    if (text.width(cut(mid), w, px) <= max_width)
      lo = mid;
    else
      hi = mid - 1;
  }
  return cut(lo);
}

}  // namespace

bool draw_message(SDL_Renderer *r, Text &text, Backdrop &backdrop, int width, int height, const Message &m,
                  float seconds) {
  backdrop.draw(r, width, height);
  if (!text.ok()) {
    draw_plain(r, width, height, m);
    return false;
  }
  const float W = static_cast<float>(width), H = static_cast<float>(height);
  const float s = std::min(W / 1920.0f, H / 1080.0f);
  const float left = std::max(48.0f * s, std::min(160.0f * s, W * 0.083f));
  const float content_w = std::min(W - 2 * left, 1240.0f * s);
  const float band_in = ease_out_cubic(seconds / 0.5f);
  const float fade = ease_out_cubic((seconds - 0.15f) / 0.6f);
  const float lift = (1 - fade) * 28.0f * s;
  auto ink = [&](uint32_t hex, float a) { return rgb(hex, a * fade); };

  // The program's name, small and spaced, with a gold rule.
  const float band_y = std::round(H * 0.27f), band_h = std::round(150.0f * s);
  {
    const float px = 21.0f * s, y = band_y - 34.0f * s + lift;
    fill_rect(r, {left, y - 8.0f * s, 44.0f * s, std::max(1.0f, 2.0f * s)}, ink(kGold, 0.95f));
    text.draw("ROSE GARDEN", left + 60.0f * s, y, Weight::kBold, px, ink(kCream, 0.82f), 0.34f);
  }

  // The grey-teal band, sweeping in from the left, carries the title.
  {
    const float bw = W * band_in;
    fill_gradient_v(r, {0, band_y, bw, band_h}, rgb(kTealLight, 0.94f), rgb(kTealDark, 0.94f));
    fill_rect(r, {0, band_y, bw, std::max(1.0f, 1.5f * s)}, rgb(kTealRule, 0.55f));
    fill_rect(r, {0, band_y + band_h - std::max(1.0f, 2.0f * s), bw, std::max(1.0f, 2.0f * s)}, rgb(kTealShadow, 0.5f));
    float px = 66.0f * s;
    while (px > 30.0f * s && text.width(m.title, Weight::kDisplay, px) > W - left - 40.0f * s) px -= 2.0f * s;
    const float baseline = band_y + band_h / 2 +
                           (text.ascent(Weight::kDisplay, px) - text.descent(Weight::kDisplay, px)) / 2 - 2.0f * s;
    const float tx = left - (1 - band_in) * 80.0f * s;
    text.draw(m.title, tx + 2.0f * s, baseline + 3.0f * s, Weight::kDisplay, px, rgb(kTealInk, 0.35f * band_in));
    text.draw(m.title, tx, baseline, Weight::kDisplay, px, rgb(kCream, band_in));
  }

  // A large pale 薔薇 (rose), set upright down the right edge as a tate column and crossing the band as the
  // poster's logo does: the poster's huge pale rose as a typographic shape, where the content leaves room for it.
  {
    const float px = std::round(H * 0.33f);
    const float free = W - (left + content_w);
    if (free > px * 1.15f) {
      const float cx = left + content_w + free / 2;
      const float top = band_y + band_h / 2 - px * 0.78f + lift;
      const char *glyphs[2] = {"薔", "薇"};
      const InkLog::Mute picture(ink_log());  // a picture, not words (the self-test's copy-fits measure)
      for (int i = 0; i < 2; ++i) {
        const float gw = text.width(glyphs[i], Weight::kDisplay, px);
        text.draw(glyphs[i], cx - gw / 2, top + px * static_cast<float>(i) + px * 0.86f, Weight::kDisplay, px,
                  rgb(kPaleRose, 0.13f * fade));
      }
    }
  }

  // Below the band: the set's path, the problems, the paragraphs. They are laid out once to measure them, and set
  // smaller (down to 60%) until they end above the keys along the foot; past that the paragraphs give way.
  const float ky = H - 84.0f * s, cap_px = 23.0f * s, label_px = 26.0f * s;
  const float limit = ky - 23.0f * s - 36.0f * s;
  auto body = [&](bool draw, float k, bool paragraphs) {
    const float u = s * k;
    float y = band_y + band_h + 64.0f * s + lift;
    if (!m.context.empty()) {
      const float px = 26.0f * u;
      if (draw) text.draw(elide_middle(text, m.context, Weight::kRegular, px, content_w), left, y, Weight::kRegular,
                          px, ink(kCream, 0.62f));
      y += 46.0f * u;
    }
    float bottom = y;
    // The problems, one row each: the file in gold, what is wrong in cream.
    if (!m.rows.empty()) {
      const float pad = 34.0f * u, name_px = 34.0f * u, what_px = 29.0f * u;
      float col = 230.0f * u;  // the descriptions' column: past the widest file name
      for (const auto &row : m.rows)
        col = std::max(col, pad + 8.0f * u + text.width(row.first, Weight::kBold, name_px) + 40.0f * u);
      col = std::min(col, content_w * 0.5f);
      const float line_h = 42.0f * u, gap = 26.0f * u;
      std::vector<std::vector<std::string>> wrapped;
      float panel_h = pad;
      for (const auto &[file, what] : m.rows) {
        wrapped.push_back(text.wrap(what, Weight::kRegular, what_px, content_w - col - pad));
        panel_h += static_cast<float>(std::max<size_t>(1, wrapped.back().size())) * line_h + gap;
      }
      panel_h += pad - gap;
      if (draw) {
        const SDL_FRect panel{left, y, content_w, panel_h};
        fill_rect(r, panel, ink(kDeepNavy, 0.80f));
        fill_rect(r, {panel.x, panel.y, std::round(5.0f * u), panel.h}, ink(kCrimson, 1.0f));
        float ry = y + pad + text.ascent(Weight::kBold, name_px) * 0.82f;
        for (size_t i = 0; i < m.rows.size(); ++i) {
          if (i != 0) fill_rect(r, {left + pad, ry - line_h * 0.95f, content_w - 2 * pad, 1.0f}, ink(kCream, 0.10f));
          text.draw(m.rows[i].first, left + pad + 8.0f * u, ry, Weight::kBold, name_px, ink(kGold, 1.0f));
          float ly = ry;
          for (const auto &l : wrapped[i]) {
            text.draw(l, left + col, ly, Weight::kRegular, what_px, ink(kCream, 0.92f));
            ly += line_h;
          }
          ry += static_cast<float>(std::max<size_t>(1, wrapped[i].size())) * line_h + gap;
        }
      }
      bottom = y + panel_h;
      y += panel_h + 58.0f * u;
    }
    if (paragraphs) {
      const float px = 29.0f * u;
      for (const auto &para : m.paragraphs) {
        for (const auto &l : text.wrap(para, Weight::kRegular, px, content_w)) {
          if (draw) text.draw(l, left, y, Weight::kRegular, px, ink(kCream, 0.86f));
          bottom = y + text.descent(Weight::kRegular, px);
          y += 44.0f * u;
        }
        y += 18.0f * u;
      }
    }
    return bottom;
  };
  float k = 1.0f;
  bool paragraphs = true;
  while (body(false, k, true) > limit && k > 0.61f) k -= 0.05f;
  if (body(false, k, true) > limit) paragraphs = false;
  const bool fits = body(true, k, paragraphs) <= limit && paragraphs &&
                    (m.context.empty() || text.width(elide_middle(text, m.context, Weight::kRegular, 26.0f * s * k,
                                                                  content_w),
                                                     Weight::kRegular, 26.0f * s * k) <= content_w);

  // Keys along the foot: the key's name in gold, then what it does (as the menus set them; the game's own letters
  // are not there before a ROM set is).
  float kx = left;
  for (const auto &[key, what] : m.keys) {
    if (key.empty()) {  // a hint with no key
      const float lb = ky + (text.ascent(Weight::kRegular, label_px) - text.descent(Weight::kRegular, label_px)) / 2;
      kx = text.draw(what, kx, lb, Weight::kRegular, label_px, ink(kCream, 0.62f)) + 54.0f * s;
      continue;
    }
    const float cb = ky + (text.ascent(Weight::kBold, cap_px) - text.descent(Weight::kBold, cap_px)) / 2;
    const float after = text.draw(key, kx, cb, Weight::kBold, cap_px, ink(kGold, 1.0f));
    const float lb = ky + (text.ascent(Weight::kRegular, label_px) - text.descent(Weight::kRegular, label_px)) / 2;
    kx = text.draw(what, after + 14.0f * s, lb, Weight::kRegular, label_px, ink(kCream, 0.85f)) + 54.0f * s;
  }
  return fits && kx - 54.0f * s <= W;
}

Message no_rom_set_message() {
  Message m;
  m.title = tr(S::kNoSetTitle);
  m.paragraphs = {tr(S::kNoSetLead), tr(S::kNoSetHow)};
  m.keys = {{"Enter", tr(S::kGdZipKey)}, {"F", tr(S::kGdFolderKey)}, {"Tab", language_name(next_language())}, {"Esc", tr(S::kQuit)},
            {"", tr(S::kWaitingForSet)}};
  return m;
}

Message bad_rom_set_message(const std::string &set_path, const std::vector<std::pair<std::string, std::string>> &rows,
                            const GameDesc *game) {
  Message m;
  const GameDesc &g = game ? *game : default_game();
  m.title = tr(S::kBadSetTitle);
  m.context = set_path;
  m.rows = rows;
  m.paragraphs = {format(tr(S::kBadSetLead), {japanese() ? g.title_ja : g.title_en, g.mame_set})};
  m.keys = {{"Enter", tr(S::kGdZipKey)}, {"F", tr(S::kGdFolderKey)}, {"Tab", language_name(next_language())}, {"Esc", tr(S::kQuit)},
            {"", tr(S::kDropToRetry)}};
  return m;
}

Message reading_message(const std::string &set_path) {
  Message m;
  m.title = tr(S::kReadingTitle);
  m.context = set_path;
  m.paragraphs = {tr(S::kReadingLead)};
  return m;
}

}  // namespace rg
