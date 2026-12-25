// The self-test's pictures (app_selftest.cpp): the canvas read back and written, the game's picture against the
// board's, and the type steps (type-game-glyphs, type-descenders, type-title-menu).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <iterator>
#include <set>
#include <string_view>

#include "app.h"
#include "cpu_time.h"
#include "hud.h"
#include "ink_log.h"
#include "miniz.h"
#include "selftest_groups.h"
#include "selftest_parts.h"
#include "selftest_state.h"
#include "selftest_util.h"
#include "utf8.h"

namespace rg {

using namespace selftest_parts;
using selftest::ink_problems;
using selftest::upper;

float App::picture_error(const std::vector<uint8_t> &rgb, int w, const SDL_FRect &where, int rot) const {
  // The screen's picture where the game lands, and the board's picture turned by `rot`, as 24 x 32 (or 32 x 24)
  // averaged blocks: their mean difference.
  int tw = 0, th = 0;
  const std::vector<uint8_t> want = turned_rgb(upright_, kGameWidth, kGameHeight, rot, tw, th);
  const bool side = rot == 90 || rot == 270;
  const int bx = side ? 32 : 24, by = side ? 24 : 32;
  return mean_abs_diff(blocks(rgb, w, static_cast<int>(where.x), static_cast<int>(where.y), static_cast<int>(where.w),
                              static_cast<int>(where.h), bx, by),
                       blocks(want, tw, 0, 0, tw, th, bx, by));
}

bool App::read_canvas(std::vector<uint8_t> &rgb, int &w, int &h) {
  SDL_SetRenderTarget(renderer_, canvas_);
  SDL_Surface *got = SDL_RenderReadPixels(renderer_, nullptr);
  if (!got) return false;
  SDL_Surface *conv = SDL_ConvertSurface(got, SDL_PIXELFORMAT_RGB24);
  SDL_DestroySurface(got);
  if (!conv) return false;
  w = conv->w;
  h = conv->h;
  rgb.resize(static_cast<size_t>(w) * h * 3);
  for (int y = 0; y < h; ++y)
    std::copy_n(static_cast<const uint8_t *>(conv->pixels) + static_cast<size_t>(y) * conv->pitch,
                static_cast<size_t>(w) * 3, rgb.data() + static_cast<size_t>(y) * w * 3);
  SDL_DestroySurface(conv);
  return true;
}

bool App::game_picture(std::vector<uint8_t> &rgb, int &w, int &h) {
  render();
  if (screen_.art_pending()) {
    // The side panels' art for this size is still being drawn (plain panels stand in): the picture waits for it.
    screen_.finish_art(renderer_);
    render();
  }
  const bool ok = read_canvas(rgb, w, h);
  present();
  return ok;
}

bool App::write_png(const std::filesystem::path &path, const std::vector<uint8_t> &rgb, int w, int h) {
  size_t size = 0;
  void *png = tdefl_write_image_to_png_file_in_memory_ex(rgb.data(), w, h, 3, &size, 6, MZ_FALSE);
  if (!png) return false;
  std::ofstream out(path, std::ios::binary);
  out.write(static_cast<const char *>(png), static_cast<std::streamsize>(size));
  mz_free(png);
  out.close();
  return static_cast<bool>(out);
}

bool App::shoot(const std::string &file, std::string &note) {
  std::vector<uint8_t> rgb;
  int w = 0, h = 0;
  render();
  if (screen_.art_pending()) {  // the picture shows the side panels' art, not what stands in while it is drawn
    screen_.finish_art(renderer_);
    render();
  }
  const bool ok = read_canvas(rgb, w, h) && write_png(st_->out / file, rgb, w, h);
  present();
  if (!ok) note += "; the picture could not be written";
  if (file == "title-menu.png") {
    st_->title_rgb = rgb;
    st_->title_w = w;
    st_->title_h = h;
  }
  return ok;
}

bool App::type_specimen(const std::string &file, std::string &note) {
  using namespace palette;
  if (!game_ || game_->art.faces.empty()) {
    note = "the game has no lettering in its recipe";
    return false;
  }
  GameType &gt = art_.type();
  SDL_SetRenderTarget(renderer_, nullptr);
  if (!ensure_canvas()) return false;
  SDL_SetRenderTarget(renderer_, canvas_);
  SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
  SDL_SetRenderDrawColor(renderer_, 0x16, 0x10, 0x24, 255);
  SDL_RenderClear(renderer_);
  struct Block {
    Face f;
    int k;
    float x, y;
    int cols;
    const char *title;
    const char *sample;
    SDL_FColor tint;
  };
  const Block blocks[] = {
      {Face::kSmall, 4, 120, 150, 32, "Small face: 8 x 8 cells, the play screen's (the score, CREDIT, the stage name), at 4x",
       "1P   1930   TOP 1000000   CREDIT  0   PORTTOWN", rgb(kGold)},
      {Face::kLarge, 3, 120, 480, 16, "Large face: 16 x 16 cells, the score table's, at 3x", "Today's Heroes  1000000 - CAV",
       rgb(kCream)},
      {Face::kNumerals, 4, 1160, 480, 10, "Numerals: 16 x 16 cells, gold, at 4x", "1930", SDL_FColor{1, 1, 1, 1}},
  };
  text_.draw("Ibara's own lettering, cut from the ROM set's video RAM and set by Rose Garden", 120, 80, Weight::kBold,
             30, rgb(kCream));
  struct Placed {
    Face f;
    const GameType::Glyph *g;
    float x, y;
    int k;
  };
  std::vector<Placed> placed;
  std::string counts;
  bool all = true;
  for (const Block &b : blocks) {
    const TypeFaceSpec *spec = nullptr;
    for (const TypeFaceSpec &s : game_->art.faces)
      if (s.face == b.f) spec = &s;
    if (!spec || !gt.ok(b.f)) {
      all = false;
      counts += std::string(counts.empty() ? "" : "; ") + "a face is MISSING";
      continue;
    }
    text_.draw(b.title, b.x, b.y - 22, Weight::kRegular, 22, rgb(kCream, 0.75f));
    int want = 0, have = 0;
    // Each row of cells deep enough for the glyphs set below their cells (the large face's p, q, g, y, j).
    const float pitch_x = static_cast<float>(spec->cell_w * b.k + 10),
                pitch_y = static_cast<float>((spec->cell_h + gt.descent(b.f)) * b.k + 10);
    for (int i = 0; i < spec->count; ++i) {
      char32_t code = spec->first + static_cast<char32_t>(i);
      if (code == 0x7f || code == U' ') continue;
      for (const CodeSwap &s : spec->swaps)
        if (s.code == code) code = s.shows;
      ++want;
      const GameType::Glyph *g = gt.glyph(b.f, code);
      if (!g || !g->ink) continue;
      ++have;
      const float x = b.x + static_cast<float>(i % b.cols) * pitch_x, y = b.y + static_cast<float>(i / b.cols) * pitch_y;
      gt.draw(utf8_of(code), x, y, b.f, b.k, SDL_FColor{1, 1, 1, 1});
      placed.push_back({b.f, g, x, y, b.k});
    }
    const int rows = (spec->count + b.cols - 1) / b.cols;
    gt.draw(b.sample, b.x, b.y + static_cast<float>(rows) * pitch_y + 30, b.f, b.k, b.tint);
    all = all && have == want;
    counts += std::string(counts.empty() ? "" : "; ") + std::to_string(have) + " of " + std::to_string(want) + " " +
              (b.f == Face::kSmall ? "small" : b.f == Face::kLarge ? "large" : "numeral") + " glyphs";
  }
  // Every opaque pixel of every glyph, as the game has it, must be on the canvas where the glyph was set.
  std::vector<uint8_t> rgb;
  int w = 0, h = 0;
  const bool read = read_canvas(rgb, w, h);
  size_t checked = 0, wrong = 0;
  if (read)
    for (const Placed &p : placed)
      for (int sy = 0; sy < p.g->src.h; ++sy)
        for (int sx = 0; sx < p.g->src.w; ++sx) {
          const uint32_t px = gt.source_pixel(p.f, p.g->src.x + sx, p.g->src.y + sy);
          if (!(px >> 24)) continue;
          const int cx = static_cast<int>(p.x) + (p.g->offset + sx) * p.k + p.k / 2;
          const int cy = static_cast<int>(p.y) + (sy + (gt.drops() ? p.g->drop : 0)) * p.k + p.k / 2;
          ++checked;
          if (cx < 0 || cy < 0 || cx >= w || cy >= h) {
            ++wrong;
            continue;
          }
          const uint8_t *c = &rgb[(static_cast<size_t>(cy) * w + cx) * 3];
          const int want_rgb[3] = {static_cast<int>((px >> 16) & 0xff), static_cast<int>((px >> 8) & 0xff),
                                   static_cast<int>(px & 0xff)};
          for (int k = 0; k < 3; ++k)
            if (std::abs(c[k] - want_rgb[k]) > 1) {
              ++wrong;
              break;
            }
        }
  const bool wrote = read && write_png(st_->out / file, rgb, w, h);
  present();
  note = counts + "; " + std::to_string(checked) + " glyph pixels checked against the ROM's, " + std::to_string(wrong) +
         " differ" + (wrote ? "" : "; the picture could not be written");
  return all && read && checked > 5000 && wrong == 0 && wrote;
}

bool App::type_descenders(const std::string &file, std::string &note) {
  using namespace palette;
  GameType &gt = art_.type();
  if (!gt.ok(Face::kLarge)) {
    note = "the large face is MISSING";
    return false;
  }
  SDL_SetRenderTarget(renderer_, nullptr);
  if (!ensure_canvas()) return false;
  SDL_SetRenderTarget(renderer_, canvas_);
  constexpr uint32_t kGround = 0x150f22;
  const uint32_t kBand = kTealDark;
  const SDL_FColor ground = rgb(kGround);
  SDL_SetRenderDrawColorFloat(renderer_, ground.r, ground.g, ground.b, 1);
  SDL_RenderClear(renderer_);
  // The title menu's geometry (ui_title.cpp, draw_title; ui_draw.cpp, draw_list): three times the letters, its rows' height, the band
  // kTitleBandInset inside its row, the line's whole depth (capitals to tails) centred on the row.
  const float u = static_cast<float>(canvas_h_) / 1080.0f;
  const int k = std::max(1, static_cast<int>(std::lround(3 * u)));
  const float row_h = std::round(kTitleRow * u), inset = std::round(kTitleBandInset * u), x0 = std::round(150 * u);
  const std::string line = "Play Replays Settings Display jiggy quay";
  const float mid = static_cast<float>(gt.cap_top(Face::kLarge) + gt.baseline(Face::kLarge) + gt.descent(Face::kLarge)) / 2;
  struct Drawn {
    const GameType::Glyph *g;
    float x, top;
    int k;
    bool dropped;
  };
  std::vector<Drawn> drawn;
  auto set_line = [&](const std::string &s, float x, float top, int kk, bool drops) {
    gt.use_drops(drops);
    for (const GameType::Placed &p : gt.layout(s, Face::kLarge))
      drawn.push_back({p.g, std::round(x) + static_cast<float>(p.x * kk), std::round(top), kk, drops});
    const float end = gt.draw(s, x, top, Face::kLarge, kk, SDL_FColor{1, 1, 1, 1});
    gt.use_drops(true);
    return end;
  };
  text_.draw("The score table's face: its p, q, g, y and j set below the line, at the title menu's size and leading",
             x0, std::round(70 * u), Weight::kBold, 30 * u, rgb(kCream));
  struct Block {
    bool drops;
    float y;
    const char *caption;
    float band_w = 0, line_w = 0;
  };
  Block blocks[] = {
      {true, std::round(190 * u), "As Rose Garden sets it: the five letters dropped below the line (the glyphs' pixels as "
                                  "the game has them), on the title menu's band, and the next row below"},
      {false, std::round(520 * u), "As the game keeps them, for comparison: standing on the line, read as capitals"},
  };
  for (Block &b : blocks) {
    text_.draw(b.caption, x0, b.y - std::round(16 * u), Weight::kRegular, 22 * u, rgb(kCream, 0.75f));
    gt.use_drops(b.drops);
    b.line_w = gt.width(line, Face::kLarge, k);
    gt.use_drops(true);
    b.band_w = std::round(x0 + b.line_w + 60 * u);
    fill_rect(renderer_, {0, b.y + inset, b.band_w, row_h - 2 * inset}, rgb(kBand));
    fill_rect(renderer_, {b.band_w - 4 * u, b.y + inset, 4 * u, row_h - 2 * inset}, rgb(kCrimson));
    for (int row = 0; row < 2; ++row) {
      const float cy = std::round(b.y + row_h * (static_cast<float>(row) + 0.5f));
      set_line(line, x0, cy - mid * static_cast<float>(k), k, b.drops);
    }
  }
  // Up close: twice the size, set (left) and as kept (right).
  {
    const float y = std::round(850 * u);
    text_.draw("Up close, set and as kept", x0, y - std::round(16 * u), Weight::kRegular, 22 * u, rgb(kCream, 0.75f));
    set_line("jiggy quay", x0, y + 10 * u, 2 * k, true);
    set_line("jiggy quay", x0 + std::round(760 * u), y + 10 * u, 2 * k, false);
  }

  std::vector<uint8_t> px;
  int w = 0, h = 0;
  const bool read = read_canvas(px, w, h);
  auto at = [&](int x, int y) -> uint32_t {
    if (x < 0 || y < 0 || x >= w || y >= h) return 0;
    const uint8_t *c = &px[(static_cast<size_t>(y) * w + x) * 3];
    return (static_cast<uint32_t>(c[0]) << 16) | (static_cast<uint32_t>(c[1]) << 8) | c[2];
  };
  // Every opaque pixel of every glyph where it was set: dropped glyphs their drop lower, the others in their cells.
  size_t checked = 0, wrong = 0;
  int dropped_set = 0, dropped_kept = 0;
  std::set<char32_t> letters_dropped;
  if (read)
    for (const Drawn &d : drawn) {
      const int drop = d.dropped ? d.g->drop : 0;
      if (d.g->drop > 0) {
        (d.dropped ? dropped_set : dropped_kept)++;
        if (d.dropped)
          for (const char32_t c : {U'p', U'q', U'g', U'y', U'j'})
            if (gt.glyph(Face::kLarge, c) == d.g) letters_dropped.insert(c);
      }
      for (int sy = 0; sy < d.g->src.h; ++sy)
        for (int sx = 0; sx < d.g->src.w; ++sx) {
          const uint32_t s = gt.source_pixel(Face::kLarge, d.g->src.x + sx, d.g->src.y + sy);
          if (!(s >> 24)) continue;
          ++checked;
          const uint32_t c = at(static_cast<int>(d.x) + (d.g->offset + sx) * d.k + d.k / 2,
                                static_cast<int>(d.top) + (sy + drop) * d.k + d.k / 2);
          for (int sh = 0; sh <= 16; sh += 8)
            if (std::abs(static_cast<int>((c >> sh) & 0xff) - static_cast<int>((s >> sh) & 0xff)) > 1) {
              ++wrong;
              break;
            }
        }
    }
  // The leading, measured on the picture: the clear rows between the ink and the band's top and foot, and between
  // the first row's tails and the second row's capitals.
  auto ink_row = [&](int y, int xa, int xb) {
    for (int x = xa; x < xb; ++x) {
      const uint32_t c = at(x, y);
      if (c != kGround && c != kBand && c != (kCrimson & 0xffffff)) return true;
    }
    return false;
  };
  struct Measure {
    int top_margin = -1, foot_margin = -1, row_gap = -1, ink_top = 0, ink_foot = 0;
  };
  Measure m[2];
  if (read)
    for (int i = 0; i < 2; ++i) {
      const Block &b = blocks[i];
      const int xa = static_cast<int>(x0) - 8, xb = static_cast<int>(x0 + b.line_w) + 8;
      const int band0 = static_cast<int>(b.y + inset), band1 = static_cast<int>(b.y + row_h - inset);  // [band0, band1)
      int top = band1, foot = band0 - 1;
      for (int y = band0; y < band1; ++y)
        if (ink_row(y, xa, xb)) {
          top = std::min(top, y);
          foot = y;
        }
      m[i].ink_top = top;
      m[i].ink_foot = foot;
      if (foot < top) continue;
      m[i].top_margin = top - band0;
      m[i].foot_margin = band1 - 1 - foot;
      // Ink in the row's own strip above the band, or right under the band's foot, has crossed its edge.
      for (int y = static_cast<int>(b.y); y < band0; ++y)
        if (ink_row(y, xa, xb)) m[i].top_margin = -1;
      if (ink_row(band1, xa, xb)) m[i].foot_margin = -1;
      // Clear rows from the first row's last ink down to the second row's first.
      int y = foot + 1;
      while (y < foot + 2 * static_cast<int>(row_h) && !ink_row(y, xa, xb)) ++y;
      m[i].row_gap = y - foot - 1;
    }
  const bool wrote = read && write_png(st_->out / file, px, w, h);
  present();
  const int below = gt.descent(Face::kLarge);
  const bool margins_ok = m[0].top_margin >= 4 && m[0].foot_margin >= 4 && m[0].row_gap >= 4;
  // Both lines are centred alike on their bands: the set one's ink ends lower by the tails' depth.
  const int lower = m[1].foot_margin - m[0].foot_margin;
  const bool shifted = m[0].foot_margin >= 0 && lower == below * k;
  const bool all_letters = letters_dropped.size() == 5;
  char buf[640];
  std::snprintf(buf, sizeof buf,
                "%zu glyph pixels checked where they were set (dropped and kept), %zu differ; %zu of 5 letters (p q g y j) "
                "set below the line, %d times in the set lines, the same glyphs %d times kept on the line; tails reach "
                "%d px (%d rows) below the baseline, the set line's ink ends %d px lower than the kept one's; on the "
                "band: %d px clear above the capitals, %d px below the tails; %d clear rows to the next row's ink",
                checked, wrong, letters_dropped.size(), dropped_set, dropped_kept, below * k, below,
                lower, m[0].top_margin, m[0].foot_margin, m[0].row_gap);
  note = std::string(buf) + (wrote ? "" : "; the picture could not be written");
  return read && wrote && checked > 3000 && wrong == 0 && all_letters && dropped_set > 0 && dropped_kept > 0 &&
         below > 0 && shifted && margins_ok;
}

bool App::title_both_languages(const std::string &file, std::string &note) {
  const std::string keep = language();
  std::vector<uint8_t> en, ja;
  int w = 0, h = 0, w2 = 0, h2 = 0;
  set_language("en");
  render();
  bool read = read_canvas(en, w, h);
  present();
  set_language("ja");
  render();
  read = read && read_canvas(ja, w2, h2) && w == w2 && h == h2;
  present();
  // What each language's entries are set in: English in the game's own chrome letters, Japanese in the shipped face
  // (which must have every glyph).
  const S labels[] = {S::kPlay, S::kPractice, S::kReplays, S::kSettings, S::kControls, S::kRecords,
                      S::kMuseum, S::kSharedRuns, S::kGamesKey, S::kQuit};
  constexpr int kLabels = static_cast<int>(std::size(labels));
  int game_set = 0, shipped_ok = 0;
  set_language("en");
  for (const S l : labels) game_set += art_.type().covers(Face::kLarge, tr(l));
  set_language("ja");
  for (const S l : labels)
    shipped_ok += !art_.type().covers(Face::kLarge, tr(l)) && text_.missing_glyphs(tr(l), Weight::kBold).empty() &&
                  text_.missing_glyphs(tr(l), Weight::kRegular).empty();
  set_language(keep);
  float diff = 0;
  bool wrote = false;
  if (read) {
    const int x0 = 150, y0 = 400, bw = 700, bh = 520;
    diff = mean_abs_diff(blocks(en, w, x0, y0, bw, bh, 70, 52), blocks(ja, w, x0, y0, bw, bh, 70, 52));
    std::vector<uint8_t> both(static_cast<size_t>(w) * 2 * h * 3);
    for (int y = 0; y < h; ++y) {
      std::copy_n(&en[static_cast<size_t>(y) * w * 3], static_cast<size_t>(w) * 3, &both[static_cast<size_t>(y) * w * 6]);
      std::copy_n(&ja[static_cast<size_t>(y) * w * 3], static_cast<size_t>(w) * 3,
                  &both[static_cast<size_t>(y) * w * 6 + static_cast<size_t>(w) * 3]);
    }
    wrote = write_png(st_->out / file, both, w * 2, h);
  }
  char d[32];
  std::snprintf(d, sizeof d, "%.1f", diff);
  note = std::string(ui_->page() == Page::kTitle ? "the title menu" : "NOT the title menu") + ", English beside Japanese; " +
         std::to_string(game_set) + " of " + std::to_string(kLabels) + " English entries in the game's chrome letters, " +
         std::to_string(shipped_ok) + " of " + std::to_string(kLabels) + " Japanese ones in the shipped face with every glyph; the entries differ by " + d + " on average" +
         (wrote ? "" : "; the picture could not be written");
  return ui_->page() == Page::kTitle && read && game_set == kLabels && shipped_ok == kLabels && diff > 1.0f && wrote;
}

}  // namespace rg
