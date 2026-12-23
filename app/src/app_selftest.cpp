// --selftest OUT: the program drives itself through its real loop with synthetic input (keys pushed as SDL events,
// a virtual SDL gamepad), takes a picture of each screen at the size a 1920 x 1080 display shows, and writes
// OUT/selftest.json (format in tools/ibtools/smoke.py). Each step reports ok only for something it checked.
//
// It runs in groups (app/selftest-groups.txt, run_selftest), each a process the smoke gate runs beside the others, each
// starting the program one or more times, each start a real one (a new App: SDL, settings and saves read from the data
// folder). The group `base` cuts Ibara's art once (art-cache-kept), for the others to copy. The group `first-starts`
// starts the program four times, one after another:
//   1. a fresh data folder: the first-start guide, the title menu, the menus walked with the pad and the keyboard,
//      the game played (coin, start, fire), the pause menu, the Controls page (a rebinding, rapid fire, a pad plugged
//      in and pulled out), a state saved and loaded back, Sound and About, the language changed, back to the title;
//   2. the same folder again: the guide is not shown, the volume, the rebinding and the EEPROM written by start 1
//      are read back; start 1's credit played back from the Replays page; free play turned on and a credit begun
//      with Start alone, then slow motion and frame advance;
//   3. a folder laid out as the first versions left it (saves/eeprom.nv): the save is carried into ibara/saves;
//   4. no --game: the screen that says how to supply the set, measured with the others of its kind; Ibara's set
//      chosen there, the guide with its ROM set page, the set forgotten again (selftest_before_rom.cpp).
// Other groups, a start or a few each:
//   5. a fresh folder again: the gadgets (gadgets_selftest.cpp): their Settings page, a credit with them full and
//      compact, the speed meter against the machine's own count, the pace by the clock, CPU timing in replays;
//   6. a fresh folder again: the play gadgets (gadgets_play_selftest.cpp): a credit, its rank, medal chain, drop
//      order and bombs as the gadgets read them held against what the game does, frame by frame.
// After the achievements' (ach_selftest.cpp), the boss and score pace gadgets (gadgets_versus_selftest.cpp): stage 1's
// boss fought to its end, and three credits against each other. After the other games' own starts, each game's own
// gadgets (games_gadgets_selftest.cpp): Ibara's rank gauge, and a start each for Black Label's and Pink Sweets'.
// Then two starts each for those two games' achievements (games_ach_selftest.cpp).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <iterator>
#include <iterator>
#include <set>
#include <string_view>

#include "app.h"
#include "cpu_time.h"
#include "hud.h"
#include "ink_log.h"
#include "miniz.h"
#include "selftest_state.h"
#include "selftest_util.h"
#include "utf8.h"

namespace rg {
namespace {

using selftest::upper;

// The game part follows scenarios/coin-start.toml: power on, wait out the loading screen, coin, start, fire.
constexpr uint64_t kBootShotFrom = 700, kBootShotTo = 1150;  // the loading screen (drawn from frame 538)
constexpr uint64_t kCoinFrame = 1500;
constexpr uint64_t kStartFrame = 1560;
constexpr uint64_t kSoundCheckFrame = 1800;
constexpr uint64_t kPlayShotFrame = 2400;
constexpr int kSettle = 48;  // loops (menu frames) for a page's motion to settle before its picture

std::string json_text(std::string_view s) {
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

size_t distinct_colours(const uint32_t *px, size_t n, size_t stop_at) {
  std::set<uint32_t> seen;
  for (size_t i = 0; i < n && seen.size() < stop_at; ++i) seen.insert(px[i] & 0xffffff);
  return seen.size();
}

void push_key(SDL_Window *window, SDL_Scancode sc, bool down, SDL_Keymod mod = SDL_KMOD_NONE) {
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
std::vector<float> blocks(const std::vector<uint8_t> &rgb, int stride_w, int x0, int y0, int w, int h, int bx,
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

float mean_abs_diff(const std::vector<float> &a, const std::vector<float> &b) {
  double sum = 0;
  for (size_t i = 0; i < a.size(); ++i) sum += std::abs(a[i] - b[i]);
  return static_cast<float>(sum / static_cast<double>(a.size()));
}

// The screenshot's first key, by SDL's name, or empty.
std::string shot_key(const Settings &s) {
  const Binding &b = s.controls.bind[bind_index(Sys::kScreenshot)];
  return b.keys.empty() ? std::string() : b.keys[0];
}

// The settings file as the next start reads it.
Settings settings_on_disk(const std::filesystem::path &data) {
  std::string warning;
  return load_settings(data, warning);
}

std::string bytes_of(const std::filesystem::path &p) {
  std::ifstream in(p, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

uint32_t be32(const std::string &s, size_t at) {
  return (static_cast<uint32_t>(static_cast<uint8_t>(s[at])) << 24) |
         (static_cast<uint32_t>(static_cast<uint8_t>(s[at + 1])) << 16) |
         (static_cast<uint32_t>(static_cast<uint8_t>(s[at + 2])) << 8) | static_cast<uint8_t>(s[at + 3]);
}

// A PNG read back: its size from IHDR, and its pixels when it is 8-bit RGB with every row unfiltered (as miniz
// writes them). Returns an empty string, or what is wrong with it.
std::string read_png(const std::filesystem::path &p, int &w, int &h, std::vector<uint8_t> *rgb) {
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
std::vector<uint8_t> turned_rgb(const std::vector<uint32_t> &up, int w, int h, int rot, int &ow, int &oh) {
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

std::string num(float v) {
  char b[32];
  std::snprintf(b, sizeof b, "%.1f", v);
  return b;
}

std::string rect_text(const SDL_FRect &r) {
  return std::to_string(static_cast<int>(r.w)) + "x" + std::to_string(static_cast<int>(r.h)) + " at " +
         std::to_string(static_cast<int>(r.x)) + "," + std::to_string(static_cast<int>(r.y));
}

}  // namespace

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
  // The title menu's geometry (ui.cpp, draw_title and draw_list): three times the letters, its rows' height, the band
  // 6 px inside its row, the line's whole depth (capitals to tails) centred on the row.
  const float u = static_cast<float>(canvas_h_) / 1080.0f;
  const int k = std::max(1, static_cast<int>(std::lround(3 * u)));
  const float row_h = std::round(kTitleRow * u), inset = std::round(6 * u), x0 = std::round(150 * u);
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
                      S::kGamesKey, S::kQuit};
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

namespace {

// `s` cut to `n` code points or so, for a note.
std::string short_text(const std::string &s, size_t n = 36) {
  size_t i = 0, count = 0;
  while (i < s.size() && count < n) {
    next_code_point(s, i);
    ++count;
  }
  return i < s.size() ? s.substr(0, i) + "…" : s;
}

bool contains(const SDL_FRect &outer, const SDL_FRect &r, float tol) {
  return r.x >= outer.x - tol && r.y >= outer.y - tol && r.x + r.w <= outer.x + outer.w + tol &&
         r.y + r.h <= outer.y + outer.h + tol;
}

}  // namespace

// What is wrong with the words drawn on one picture (`w` x `h`): each problem in words (selftest_util.h).
std::vector<std::string> selftest::ink_problems(const std::vector<InkBox> &boxes, int w, int h) {
  std::vector<std::string> out;
  const SDL_FRect screen{0, 0, static_cast<float>(w), static_cast<float>(h)};
  std::vector<SDL_FRect> seen(boxes.size());
  std::vector<bool> shown(boxes.size(), true);
  for (size_t i = 0; i < boxes.size(); ++i) {
    const InkBox &b = boxes[i];
    SDL_FRect v = b.ink;
    if (b.clip) {
      SDL_FRect cut{};
      if (!SDL_GetRectIntersectionFloat(&b.ink, &b.clip_rect, &cut)) {
        shown[i] = false;  // scrolled out of its list: not on screen
        continue;
      }
      // Every clip is a scrolling list's window: a line partly above or below it is scrolled, as a list is; one cut
      // at its side does not fit.
      const float l = b.clip_rect.x, r = b.clip_rect.x + b.clip_rect.w;
      if (b.ink.x < l - 1 || b.ink.x + b.ink.w > r + 1)
        out.push_back("\"" + short_text(b.text) + "\" is cut by its list's side");
      v = cut;
    }
    seen[i] = v;
    if (!contains(screen, v, 0)) out.push_back("\"" + short_text(b.text) + "\" runs off the screen");
    else if (!b.region.empty() && !contains(b.region_rect, v, 1))
      out.push_back("\"" + short_text(b.text) + "\" runs out of " + b.region);
  }
  for (size_t i = 0; i < boxes.size(); ++i) {
    for (size_t j = i + 1; j < boxes.size(); ++j) {
      if (!shown[i] || !shown[j]) continue;
      const SDL_FRect &a = seen[i], &c = seen[j];
      // The same words a few pixels apart: a line and its shadow.
      if (boxes[i].text == boxes[j].text && std::abs(a.x - c.x) <= 4 && std::abs(a.y - c.y) <= 4) continue;
      SDL_FRect both{};
      if (SDL_GetRectIntersectionFloat(&a, &c, &both) && both.w > 1 && both.h > 1)
        out.push_back("\"" + short_text(boxes[i].text) + "\" overlaps \"" + short_text(boxes[j].text) + "\"");
    }
  }
  return out;
}

using selftest::ink_problems;

bool App::copy_fits(const std::string &file, std::string &note, const std::string &dir,
                    const std::vector<std::string> &only) {
  // What the pages need that this start may not have: two replays (one plain, one casual) and a used save-state
  // slot, an update offered. Put back at the end.
  const std::vector<ReplayEntry> keep_replays = replays_;
  const auto keep_heads = slot_heads_;
  const std::optional<Release> keep_offered = offered_;
  const std::string keep_lang = language();
  const int keep_tab = ui_->tab(), keep_ctl_tab = ui_->controls_tab();
  const bool keep_saving = ui_->states_saving();
  const Mode keep_mode = mode_;
  const int keep_game = ui_->selection(Page::kGameSelect);
  std::vector<ReplayEntry> fake(2);
  for (size_t i = 0; i < fake.size(); ++i) {
    Replay &r = fake[i].head;
    r.game = game_ ? game_->id : "ibara";
    r.recorded = i == 0 ? "2026-12-19T21:47:05" : "2026-12-18T09:03:41";
    r.frames = i == 0 ? 3073 : 41870;
    r.stage = "PORTTOWN";
    r.score = i == 0 ? 10240 : 4837150;
    r.casual = i == 1;
    r.credit = true;
  }
  slot_heads_[0].used = true;
  slot_heads_[0].saved = "2026-12-19T21:44:12";
  slot_heads_[0].stage = "PORTTOWN";
  slot_heads_[0].score = 2600;
  slot_heads_[0].casual = false;
  offered_ = Release{"99.1.0", "x"};
  const GameData keep_gd = gd_;
  // The panel keeps its words from when it opened: made again in the language drawn, with the refusal of a file of
  // the wrong size as its last outcome.
  auto gd_words = [this] {
    refresh_game_data(0);
    gd_.message = format(tr(S::kGdImportWrongSize), {"eeprom", "1,000", "512"});
    gd_.message_bad = true;
  };

  struct Shot {
    std::string name;
    std::function<void()> setup;
    Page list = Page::kTitle;  // its entries are each selected in turn (and measured)
    bool every = false;
    std::function<void()> after;  // undoes what the setup left that the next page must not see
  };
  auto ui = [this](Page p) { return [this, p] { ui_->open(p); }; };
  auto over_pause = [this](Page p) {
    return [this, p] {
      ui_->open(Page::kPause);
      ui_->push(p);
    };
  };
  std::vector<Shot> shots = {
      {"first-run-welcome", ui(Page::kWelcome)},
      {"first-run-romset", ui(Page::kRomCheck)},
      {"first-run-screen", ui(Page::kOrientation), Page::kOrientation, true},
      {"first-run-controls", ui(Page::kControlsIntro)},
      {"game-select", ui(Page::kGameSelect), Page::kGameSelect, true},
      {"title", ui(Page::kTitle), Page::kTitle, true},
      {"pause", ui(Page::kPause), Page::kPause, true},
  };
  const char *tabs[6] = {"display", "sound", "controls", "game", "system", "gadgets"};
  for (int t = 0; t < 6; ++t)
    shots.push_back({std::string("settings-") + tabs[t],
                     [this, t, over_pause] {
                       over_pause(Page::kSettings)();
                       ui_->set_tab(t);
                     },
                     Page::kSettings, true});
  shots.push_back({"about", [this, over_pause] {
                     over_pause(Page::kSettings)();
                     ui_->set_tab(4);
                     ui_->push(Page::kAbout);
                   }});
  const char *ctl[3] = {"player1", "player2", "system"};
  for (int t = 0; t < 3; ++t)
    shots.push_back({std::string("controls-") + ctl[t],
                     [this, t, over_pause] {
                       over_pause(Page::kControls)();
                       ui_->set_controls_tab(t);
                     },
                     Page::kControls, true});
  shots.push_back({"states-save", [this, over_pause] {
                     over_pause(Page::kStates)();
                     ui_->set_states_saving(true);
                   },
                   Page::kStates, true});
  shots.push_back({"states-load", [this, over_pause] {
                     over_pause(Page::kStates)();
                     ui_->set_states_saving(false);
                   },
                   Page::kStates, true});
  shots.push_back({"replays", [this, fake] {
                     replays_ = fake;
                     ui_->open(Page::kTitle);
                     ui_->push(Page::kReplays);
                   },
                   Page::kReplays, true});
  shots.push_back({"replays-empty", [this] {
                     replays_.clear();
                     ui_->open(Page::kTitle);
                     ui_->push(Page::kReplays);
                   }});
  shots.push_back({"records", [this] {
                     ui_->open(Page::kTitle);
                     ui_->push(Page::kRecords);
                   },
                   Page::kRecords, true});
  shots.push_back({"replay-end", ui(Page::kReplayEnd), Page::kReplayEnd, true});
  shots.push_back({"restarting", ui(Page::kRestarting)});
  shots.push_back({"game-data", [this, gd_words] {
                     ui_->open(Page::kGameSelect);
                     ui_->set_selection(Page::kGameSelect, 0);
                     ui_->push(Page::kGameData);
                     gd_words();
                   },
                   Page::kGameData, true});
  // Sets given at start that are not right: the cards of a game that has a good one and of a game with none, and the
  // panel that says what is wrong.
  auto given_bad = [this] {
    const RomProblem crc{"u24", RomProblem::Kind::kBadCrc, 0x1fdb1005, 0xee5e585d};
    refused_sets_["ibara"] = {"C:\\Games\\Arcade\\roms\\old\\ibara.zip", {crc}};
    refused_sets_["ibarablk"] = {"C:\\Games\\Arcade\\roms\\ibarablk (1).zip",
                                 {{"ibarablk_u4", RomProblem::Kind::kMissing}, crc}};
  };
  auto none_bad = [this] { refused_sets_.clear(); };
  shots.push_back({"game-select-bad-set", [this, given_bad] {
                     given_bad();
                     ui_->open(Page::kGameSelect);
                     ui_->set_selection(Page::kGameSelect, 1);
                   },
                   Page::kGameSelect, true, none_bad});
  shots.push_back({"game-data-bad-set", [this, given_bad] {
                     given_bad();
                     ui_->open(Page::kGameSelect);
                     ui_->set_selection(Page::kGameSelect, 1);
                     ui_->push(Page::kGameData);
                     gd_ = GameData{};
                     refresh_game_data(1);
                     show_refused_set(1);
                   },
                   Page::kGameData, true, none_bad});
  shots.push_back({"game-data-ask", [this, gd_words] {
                     ui_->open(Page::kGameSelect);
                     ui_->set_selection(Page::kGameSelect, 0);
                     ui_->push(Page::kGameData);
                     gd_words();
                     ui_->ask_import(format(tr(S::kGdImportAskBody), {"C:\\MAME\\nvram\\ibara\\eeprom",
                                                                      "eeprom.nv.20261219-214412.bak"}));
                   },
                   Page::kGameData, true, [this] { ui_->back(); }});  // the question let be
  shots.push_back({"update", [this] {
                     ui_->open(Page::kTitle);
                     ui_->offer_update();
                   },
                   Page::kUpdate, true});
  const std::string set_path = opt_.game ? shown_path(*opt_.game) : std::string("C:\\Games\\roms\\ibara.zip");
  shots.push_back({"message-no-set", [this] {
                     mode_ = Mode::kMessage;
                     message_ = no_rom_set_message();
                   }});
  shots.push_back({"message-bad-set", [this, set_path] {
                     mode_ = Mode::kMessage;
                     RomProblem other{"ibara_u4", RomProblem::Kind::kMissingOther};
                     other.other = "ibarablk_u4";
                     // Named as the set check names another game: its title and its MAME set, which ends in a
                     // bracket of its own.
                     other.game_en = "Ibara Kuro Black Label (MAME ibarablk)";
                     other.game_ja = "鋳薔薇 黒 ブラックレーベル（MAME ibarablk）";
                     RomProblem size{"u2", RomProblem::Kind::kWrongSize, 1000, 138412032};
                     RomProblem crc{"u23", RomProblem::Kind::kBadCrc, 0x1fdb1005, 0xee5e585d};
                     RomProblem gone{"u24", RomProblem::Kind::kMissing};
                     message_ = bad_rom_set_message(set_path, {other, size, crc, gone});
                   }});
  shots.push_back({"message-reading", [this, set_path] {
                     mode_ = Mode::kMessage;
                     message_ = reading_message(set_path, &default_game(),
                                                {RomMark::kOk, RomMark::kReading, RomMark::kUnread, RomMark::kUnread});
                   }});

  if (!only.empty())
    shots.erase(std::remove_if(shots.begin(), shots.end(),
                               [&](const Shot &s) { return std::find(only.begin(), only.end(), s.name) == only.end(); }),
                shots.end());
  std::error_code ec;
  std::filesystem::create_directories(st_->out / dir, ec);
  InkLog &log = ink_log();
  std::vector<std::string> problems;
  size_t pictures = 0, measured = 0, lines = 0, thin = 0, written = 0;
  std::string thin_pages;
  // A contact sheet: each page's two pictures at a quarter size, two pages a row.
  const int cw = canvas_w_ / 4, ch = canvas_h_ / 4, per_row = 2;
  const int sheet_rows = static_cast<int>((shots.size() + per_row - 1) / per_row);
  std::vector<uint8_t> sheet(static_cast<size_t>(cw * 2 * per_row) * ch * sheet_rows * 3, 20);
  const int sheet_w = cw * 2 * per_row;
  for (size_t si = 0; si < shots.size(); ++si) {
    const Shot &shot = shots[si];
    std::vector<uint8_t> pics[2];
    int pw = 0, ph = 0;
    for (int li = 0; li < 2; ++li) {
      const char *lang = li == 0 ? "en" : "ja";
      set_language(lang);
      mode_ = Mode::kMenu;
      ui_->set_time(ui_now());
      shot.setup();
      const int n = shot.every ? std::max(1, ui_->entries(shot.list)) : 1;
      const int first = shot.every ? ui_->selection(shot.list) : 0;
      // Each entry selected in turn (its note shown), the one the page opened on last, for the picture.
      for (int k = 0; k <= n; ++k) {
        if (shot.every && k < n) ui_->set_selection(shot.list, k);
        if (shot.every && k == n) ui_->set_selection(shot.list, first);
        if (!shot.every && k < n) continue;
        // Seconds on, drawn a few times: every entrance has ended and every glide (eased by the frame's time, at
        // most a tenth of a second a frame) has arrived.
        for (int settle = 0; settle < 8; ++settle) {
          ui_frames_ += 600;
          render();
        }
        log.boxes.clear();
        log.regions.clear();
        log.on = true;
        render();
        log.on = false;
        ++measured;
        lines += log.boxes.size();
        for (const std::string &p : ink_problems(log.boxes, canvas_w_, canvas_h_)) {
          const std::string where = shot.name + " (" + lang + (shot.every && k < n ? ", entry " + std::to_string(k + 1) : "") + ")";
          const std::string line = where + ": " + p;
          if (std::find(problems.begin(), problems.end(), line) == problems.end()) problems.push_back(line);
        }
        if (k == n) {
          // A page with next to no words measured is a page the measure did not see.
          if (log.boxes.size() < 2) {
            ++thin;
            thin_pages += " " + shot.name + "/" + lang;
          }
          if (read_canvas(pics[li], pw, ph)) ++pictures;
        }
      }
      if (shot.after) shot.after();
    }
    if (pics[0].empty() || pics[1].empty()) continue;
    std::vector<uint8_t> both(static_cast<size_t>(pw) * 2 * ph * 3);
    for (int y = 0; y < ph; ++y)
      for (int li = 0; li < 2; ++li)
        std::copy_n(&pics[li][static_cast<size_t>(y) * pw * 3], static_cast<size_t>(pw) * 3,
                    &both[(static_cast<size_t>(y) * pw * 2 + static_cast<size_t>(li) * pw) * 3]);
    written += write_png(st_->out / dir / (shot.name + ".png"), both, pw * 2, ph);
    // Into the sheet: each picture averaged down by 4.
    const int ox = static_cast<int>(si % per_row) * cw * 2, oy = static_cast<int>(si / per_row) * ch;
    for (int li = 0; li < 2; ++li)
      for (int y = 0; y < ch && y * 4 + 3 < ph; ++y)
        for (int x = 0; x < cw && x * 4 + 3 < pw; ++x)
          for (int c = 0; c < 3; ++c) {
            int sum = 0;
            for (int dy = 0; dy < 4; ++dy)
              for (int dx = 0; dx < 4; ++dx)
                sum += pics[li][(static_cast<size_t>(y * 4 + dy) * pw + static_cast<size_t>(x * 4 + dx)) * 3 + c];
            sheet[(static_cast<size_t>(oy + y) * sheet_w + static_cast<size_t>(ox + li * cw + x)) * 3 + c] =
                static_cast<uint8_t>(sum / 16);
          }
  }
  const bool sheet_ok = write_png(st_->out / file, sheet, sheet_w, ch * sheet_rows);
  {
    std::ofstream list(st_->out / dir / "problems.txt", std::ios::binary);
    for (const std::string &p : problems) list << p << "\n";
  }
  present();

  // As it was: the language, the tabs, the records, the game select.
  set_language(keep_lang);
  replays_ = keep_replays;
  slot_heads_ = keep_heads;
  gd_ = keep_gd;
  offered_ = keep_offered;
  mode_ = keep_mode;
  ui_->set_tab(keep_tab);
  ui_->set_controls_tab(keep_ctl_tab);
  ui_->set_states_saving(keep_saving);
  ui_->set_time(ui_now());
  ui_->open(Page::kGameSelect);
  ui_->set_selection(Page::kGameSelect, keep_game);

  const size_t want = shots.size() * 2;
  note = std::to_string(shots.size()) + " pages, dialogs, message screens and first-run steps in English and Japanese (" +
         std::to_string(pictures) + " of " + std::to_string(want) + " pictured, " + std::to_string(written) +
         " side-by-side pictures in " + dir + "/); " + std::to_string(measured) + " drawings with each entry selected, " +
         std::to_string(lines) + " lines of text measured; ";
  if (problems.empty()) {
    note += "none runs off the screen, out of its list or panel, or into another";
  } else {
    note += std::to_string(problems.size()) + " PROBLEMS: ";
    for (size_t i = 0; i < problems.size() && i < 12; ++i) note += (i ? "; " : "") + problems[i];
    if (problems.size() > 12) note += "; ...";
  }
  if (thin) note += "; pages with next to no words measured:" + thin_pages;
  if (!sheet_ok) note += "; the contact sheet could not be written";
  return problems.empty() && thin == 0 && pictures == want && written == shots.size() && sheet_ok;
}

void App::selftest_begin() {
  st_ = std::make_unique<SelfTest>();
  SelfTest &t = *st_;
  t.log = opt_.log;
  t.out = *opt_.selftest;
  t.started_ns = t.moved_ns = SDL_GetTicksNS();
  t.started_cpu = thread_cpu_seconds();
  input_.virtual_pads_only();
  // The first two starts' pictures and measures of the screen beside the game are of the side panels alone; the
  // fifth start shows the gadgets.
  // Their credits follow scenarios/coin-start.toml frame by frame, as MAME's interpreter times it (the reference): what
  // the play screen shows at a given frame (the credit count or INSERT COIN, which the game alternates) depends on it.
  if (opt_.selftest_phase <= 2) {
    settings_.gadget_layout = GadgetLayout::kOff;
    settings_.cpu_cache_timing = false;
  }
  // A virtual gamepad walks the menus and presses fire, so the pad path is driven as well as the keyboard's.
  SDL_VirtualJoystickDesc desc;
  SDL_INIT_INTERFACE(&desc);
  desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
  desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
  desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
  desc.axis_mask = (1u << SDL_GAMEPAD_AXIS_COUNT) - 1;
  desc.button_mask = (1u << SDL_GAMEPAD_BUTTON_COUNT) - 1;
  desc.name = "Rose Garden self-test pad";
  t.pad_id = SDL_AttachVirtualJoystick(&desc);
  if (t.pad_id) t.pad = SDL_OpenJoystick(t.pad_id);

  auto &S_ = t.script;
  auto step = [this](const std::string &name, bool ok, const std::string &shot, const std::string &note) {
    st_->log->steps.push_back({name, ok, shot, note});
  };
  // Building blocks: each returns true when its stage is done.
  auto wait = [this](uint64_t n) { return [this, n] { return st_->stage_frames >= n; }; };
  auto key = [this](SDL_Scancode sc) {
    return [this, sc] {
      push_key(window_, sc, true);
      push_key(window_, sc, false);
      return true;
    };
  };
  auto keys = [&](SDL_Scancode sc, int n) {
    for (int i = 0; i < n; ++i) {
      S_.push_back(key(sc));
      S_.push_back(wait(4));
    }
  };
  // A pad button: held for 3 loops (the menus poll the d-pad), then let go and given 5 loops.
  auto pad = [&](SDL_GamepadButton b) {
    S_.push_back([this, b] {
      if (st_->pad && st_->stage_frames == 0) SDL_SetJoystickVirtualButton(st_->pad, b, true);
      if (st_->stage_frames < 3) return false;
      if (st_->pad) SDL_SetJoystickVirtualButton(st_->pad, b, false);
      return true;
    });
    S_.push_back(wait(5));
  };
  // Up or Down on the keyboard until the list's selection is the entry wanted (one press every few loops).
  auto select_entry = [&](int want) {
    S_.push_back([this, want] {
      const int at = ui_->selection(ui_->page());
      if (at == want) return true;
      if (st_->stage_frames % 3 == 0) {
        push_key(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, true);
        push_key(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, false);
      }
      return false;
    });
    S_.push_back(wait(3));
  };
  auto art_ready = [this] {
    // The menus' pictures need the art: the board waits with them (only here; a player's board starts at once).
    const bool done = art_.ok() || (art_job_.done() && !art_job_.running()) ||
                      SDL_GetTicksNS() - st_->started_ns > 150000000000ull;
    if (done) st_->waiting_for_art = false;
    return done;
  };
  auto art_note = [this] {
    return std::to_string(st_->art_pieces) + " art pieces " + (st_->art_from_cache ? "from the cache" : "cut from video RAM") +
           (st_->art_problem.empty() ? "" : " (" + st_->art_problem + ")");
  };

  if (opt_.selftest_phase == 1) {
    S_.push_back(art_ready);
    S_.push_back(wait(70));
    S_.push_back([=, this] {
      std::string note = art_note();
      const bool page_ok = ui_->page() == Page::kWelcome;
      const size_t all_pieces = game_ ? game_->art.pieces.size() : 0;
      const bool ok = page_ok && mode_ == Mode::kMenu && art_.ok() && all_pieces > 0 && st_->art_pieces == all_pieces;
      note = std::string(page_ok ? "the guide opens on Welcome" : "NOT on Welcome") + "; " + note;
      // The pieces as cut, for a person to look at (not checked by the gate).
      std::error_code ec;
      std::filesystem::create_directories(st_->out / "art", ec);
      for (const auto &[name, im] : st_->art_set.pieces) {
        std::vector<uint8_t> rgb(static_cast<size_t>(im.w) * im.h * 3);
        for (size_t i = 0; i < im.px.size(); ++i) {
          const uint32_t p = im.px[i];
          const bool on = p >> 24;
          const bool check = ((i % static_cast<size_t>(im.w)) / 8 + (i / static_cast<size_t>(im.w)) / 8) % 2;
          rgb[i * 3 + 0] = on ? static_cast<uint8_t>(p >> 16) : (check ? 70 : 40);
          rgb[i * 3 + 1] = on ? static_cast<uint8_t>(p >> 8) : (check ? 70 : 40);
          rgb[i * 3 + 2] = on ? static_cast<uint8_t>(p) : (check ? 90 : 60);
        }
        write_png(st_->out / "art" / (name + ".png"), rgb, im.w, im.h);
      }
      const bool wrote = shoot("first-run-welcome.png", note);
      step("first-run-welcome", ok && wrote, "first-run-welcome.png", note);
      return true;
    });
    S_.push_back(key(SDL_SCANCODE_RETURN));
    S_.push_back(wait(kSettle));
    // Its set came on the command line, as the launcher gives one: the next page is the screen's, step 2 of 3.
    S_.push_back([=, this] {
      std::string note;
      st_->guide_pages = {Page::kWelcome, ui_->page()};
      st_->guide_steps = guide_header();
      st_->guide_shot = shoot("guide-skips-rom-page.png", note);
      return true;
    });
    S_.push_back(wait(10));
    S_.push_back(key(SDL_SCANCODE_RIGHT));  // turned right: the preview turns with it
    S_.push_back(wait(kSettle));
    S_.push_back([=, this] {
      std::string note;
      const Settings disk = settings_on_disk(opt_.data);
      const bool ok = ui_->page() == Page::kOrientation && settings_.rotation == 90 && disk.rotation == 90;
      note = std::string(ui_->page() == Page::kOrientation ? "on the screen page" : "NOT on the screen page") +
             "; Right chose " + std::to_string(settings_.rotation) + " degrees, settings.toml holds " +
             std::to_string(disk.rotation) + "; the preview shows " + (game_drawn_ ? "the game" : "the title art");
      const bool wrote = shoot("first-run-orientation.png", note);
      step("first-run-orientation", ok && wrote, "first-run-orientation.png", note);
      return true;
    });
    S_.push_back(key(SDL_SCANCODE_LEFT));  // back to upright for the game's own checks
    S_.push_back(wait(4));
    S_.push_back(key(SDL_SCANCODE_RETURN));
    S_.push_back(wait(kSettle));
    S_.push_back([=, this] {
      const std::string padname = input_.pad_name();
      const bool ok = ui_->page() == Page::kControlsIntro && settings_.rotation == 0 && !padname.empty();
      std::string note = std::string(ui_->page() == Page::kControlsIntro ? "on the controls page" : "NOT on it") +
                         "; the pad shown: " + (padname.empty() ? "NONE" : padname) + "; rotation back to " +
                         std::to_string(settings_.rotation);
      const bool wrote = shoot("first-run-controls.png", note);
      step("first-run-controls", ok && wrote, "first-run-controls.png", note);
      st_->guide_pages.push_back(ui_->page());
      return true;
    });
    S_.push_back(key(SDL_SCANCODE_RETURN));  // Finish
    S_.push_back(wait(70));
    S_.push_back([=, this] {
      const Settings disk = settings_on_disk(opt_.data);
      const bool ok = mode_ == Mode::kMenu && ui_->page() == Page::kTitle && disk.first_run_done && art_.ok() &&
                      ui_->selection(Page::kTitle) == 0;
      std::string note = std::string(ui_->page() == Page::kTitle ? "the guide ends on the title menu" : "NOT on the title") +
                         "; settings.toml " + (disk.first_run_done ? "records" : "does NOT record") +
                         " the guide as done; " + art_note();
      const bool wrote = shoot("title-menu.png", note);
      step("title-menu", ok && wrote, "title-menu.png", note);
      return true;
    });
    S_.push_back([=, this] {
      const std::vector<Page> want = {Page::kWelcome, Page::kOrientation, Page::kControlsIntro};
      const std::vector<std::string> steps = {"1", upper(tr(S::kStepWelcome)), "2", upper(tr(S::kStepScreen)),
                                              "3", upper(tr(S::kStepControls))};
      const bool pages = st_->guide_pages == want && ui_->page() == Page::kTitle;
      std::string head;
      for (const std::string &w : st_->guide_steps) head += (head.empty() ? "" : " ") + w;
      step("guide-skips-rom-page", pages && st_->guide_steps == steps && st_->guide_shot, "guide-skips-rom-page.png",
           std::string("the set given on the command line: the guide went ") +
               (pages ? "Welcome, Screen, Controls and on to the title menu" : "ANOTHER way than Welcome, Screen, Controls") +
               "; its steps read \"" + head + "\"" + (st_->guide_steps == steps ? "" : " (NOT those three)"));
      return true;
    });
    S_.push_back([=, this] {
      std::string note;
      const bool ok = type_specimen("type-game-glyphs.png", note);
      step("type-game-glyphs", ok, "type-game-glyphs.png", note);
      return true;
    });
    S_.push_back([=, this] {
      std::string note;
      const bool ok = type_descenders("type-descenders.png", note);
      step("type-descenders", ok, "type-descenders.png", note);
      return true;
    });
    S_.push_back([=, this] {
      std::string note;
      const bool ok = title_both_languages("type-title-menu.png", note);
      step("type-title-menu", ok, "type-title-menu.png", note);
      return true;
    });
    // menu-navigation: the pad moves down to Settings, enters it, and leaves it again.
    pad(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    pad(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    pad(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    S_.push_back([this] {
      st_->nav_selection = ui_->selection(Page::kTitle);
      return true;
    });
    pad(SDL_GAMEPAD_BUTTON_SOUTH);
    S_.push_back(wait(20));
    S_.push_back([this] {
      st_->entered_settings = ui_->page() == Page::kSettings;
      return true;
    });
    pad(SDL_GAMEPAD_BUTTON_EAST);
    S_.push_back(wait(kSettle));
    S_.push_back([=, this] {
      const bool moved = st_->nav_selection == 3, entered = st_->entered_settings;
      const bool left = ui_->page() == Page::kTitle && ui_->selection(Page::kTitle) == 3;
      std::string note = "three d-pad presses moved the selection to " + std::to_string(st_->nav_selection) +
                         " (Settings is 3); A " + (entered ? "entered Settings" : "did NOT enter Settings") +
                         "; B " + (left ? "left it, back on the title with Settings selected" : "did NOT return") +
                         "; last device: " + (ui_->last_device() == Device::kPad ? "pad" : "NOT the pad");
      const bool wrote = shoot("menu-navigation.png", note);
      step("menu-navigation", moved && entered && left && ui_->last_device() == Device::kPad && wrote,
           "menu-navigation.png", note);
      return true;
    });
    // game-select: Back from the title goes up to the game-select level.
    S_.push_back(key(SDL_SCANCODE_ESCAPE));
    S_.push_back(wait(70));
    S_.push_back([=, this] {
      const bool ok = ui_->page() == Page::kGameSelect && ui_->depth() == 1 && games().size() == 3 &&
                      &games()[static_cast<size_t>(ui_->selection(Page::kGameSelect))] == game_;
      std::string note = std::string(ui_->page() == Page::kGameSelect ? "Back on the title opened the game select"
                                                                      : "NOT on the game select") +
                         ", " + std::to_string(games().size()) + " cards, the selected one is " +
                         games()[static_cast<size_t>(ui_->selection(Page::kGameSelect))].title_en;
      const bool wrote = shoot("game-select.png", note);
      step("game-select", ok && wrote, "game-select.png", note);
      return true;
    });
    S_.push_back(key(SDL_SCANCODE_RETURN));  // into Ibara's menu
    S_.push_back(wait(6));
    // The Games entry with one game's set alone, there and back (title-games-entry, selftest_select.cpp, reports it).
    select_entry(6);
    S_.push_back(key(SDL_SCANCODE_RETURN));
    S_.push_back(wait(12));
    S_.push_back([this] {
      size_t sets = 0;
      for (const auto &[id, path] : settings_.rom_set) sets += !path.empty();
      st_->log->one_set_games = sets == 1 && ui_->page() == Page::kGameSelect && mode_ == Mode::kMenu && !quit_;
      return true;
    });
    S_.push_back(key(SDL_SCANCODE_ESCAPE));
    S_.push_back(wait(6));
    S_.push_back([this] {
      SelftestLog &log = *st_->log;
      const bool back = ui_->page() == Page::kTitle && game_ == &default_game();
      log.one_set_note = std::string("with Ibara's set alone Games ") +
                         (log.one_set_games ? "opened the game select" : "did NOT open the game select") +
                         (back ? " and Back returned" : " and Back did NOT return");
      log.one_set_games = log.one_set_games && back;
      return true;
    });
    // Replays before any credit was played: the empty page (replays-page, the second start, reports it).
    select_entry(2);
    S_.push_back(key(SDL_SCANCODE_RETURN));
    S_.push_back(wait(kSettle));
    S_.push_back([this] {
      std::string note;
      st_->log->replays_empty_shown =
          ui_->page() == Page::kReplays && replays_.empty() && shoot("replays-empty.png", note);
      return true;
    });
    S_.push_back(key(SDL_SCANCODE_ESCAPE));
    S_.push_back(wait(6));
    select_entry(0);  // to Play
    S_.push_back(key(SDL_SCANCODE_RETURN));
    S_.push_back(wait(2));
    S_.push_back([this] { return mode_ == Mode::kGame; });
    // The game runs: the frames are counted by the machine from here (selftest_after_frame).
    S_.push_back([this] { return machine_ && machine_->frame() > kPlayShotFrame; });
    add_display_steps();
    S_.push_back(key(SDL_SCANCODE_ESCAPE));  // Escape opens the pause menu
    S_.push_back(wait(30));
    S_.push_back([this] {
      st_->paused_frame = machine_->frame();
      return true;
    });
    S_.push_back(wait(30));
    S_.push_back([=, this] {
      const bool frozen = machine_->frame() == st_->paused_frame;
      // The right side shows the stage and the score the game shows: found without knowing the stage, they must
      // equal what a search for stage 1's name finds.
      const HudText known = read_hud(machine_->work_ram(), "PORTTOWN");
      const bool hud_ok = known.found && hud_.found && hud_.stage == "PORTTOWN" && hud_.score1 == known.score1 &&
                          hud_.score1 > 0 && hud_.top == known.top;
      const bool ok = ui_->page() == Page::kPause && mode_ == Mode::kMenu && frozen && hud_ok;
      std::string note = std::string(ui_->page() == Page::kPause ? "Escape opened the pause menu" : "NO pause menu") +
                         "; the board " + (frozen ? "stays at frame " + std::to_string(st_->paused_frame)
                                                  : "KEPT RUNNING") +
                         " behind it; beside it the stage " + (hud_.stage.empty() ? "NOT FOUND" : hud_.stage) +
                         ", score " + std::to_string(hud_.score1) + ", top " + std::to_string(hud_.top) +
                         (hud_ok ? " (as the game's texts say)" : " (the game's texts say " + known.stage + " " +
                                                                     std::to_string(known.score1) + "; around: " +
                                                                     hud_.around.substr(0, 60) + ")");
      const bool wrote = shoot("pause-menu.png", note);
      step("pause-menu", ok && wrote, "pause-menu.png", note);
      return true;
    });
    add_controls_steps();
    add_states_steps();
    select_entry(4);  // to Settings
    S_.push_back(key(SDL_SCANCODE_RETURN));
    S_.push_back(wait(4));
    S_.push_back([this] {  // to the Sound page, whichever page it opened on
      if (ui_->page() != Page::kSettings) return false;
      if (ui_->tab() == 1) return true;
      push_key(window_, ui_->tab() > 1 ? SDL_SCANCODE_Q : SDL_SCANCODE_E, true);
      push_key(window_, ui_->tab() > 1 ? SDL_SCANCODE_Q : SDL_SCANCODE_E, false);
      return false;
    });
    keys(SDL_SCANCODE_LEFT, 3);  // master volume 80 -> 65
    S_.push_back(wait(kSettle));
    S_.push_back([=, this] {
      const Settings disk = settings_on_disk(opt_.data);
      const std::string shown = ui_->row_value(S::kMasterVolume);
      const bool ok = ui_->page() == Page::kSettings && ui_->tab() == 1 && settings_.master_volume == 65 &&
                      disk.master_volume == 65 && shown == "65%";
      st_->log->volume_written = disk.master_volume;
      std::string note = std::string(ui_->page() == Page::kSettings && ui_->tab() == 1 ? "the Sound page"
                                                                                        : "NOT the Sound page") +
                         "; three presses of Left set the master volume to " + std::to_string(settings_.master_volume) +
                         " (shown " + shown + "), settings.toml holds " + std::to_string(disk.master_volume);
      const bool wrote = shoot("settings-sound.png", note);
      step("settings-sound", ok && wrote, "settings-sound.png", note);
      return true;
    });
    keys(SDL_SCANCODE_E, 3);   // System
    select_entry(5);  // About and licences
    S_.push_back(key(SDL_SCANCODE_RETURN));
    S_.push_back(wait(kSettle + 12));
    S_.push_back([=, this] {
      const std::string &legal = ui_->legal_text();
      const bool texts = legal.find("SDL") != std::string::npos && legal.find("zlib") != std::string::npos &&
                         legal.find("BSD 3-Clause License") != std::string::npos &&
                         legal.find("Noto") != std::string::npos && legal.find("miniz") != std::string::npos;
      const bool ok = ui_->page() == Page::kAbout && ui_->tab() == 4 && texts;
      std::string note = std::string(ui_->page() == Page::kAbout ? "System > About and licences" : "NOT on About") +
                         "; " + std::to_string(legal.size()) + " characters of THIRD_PARTY.md and LICENSE" +
                         (texts ? ", naming SDL (zlib), miniz, Noto and the BSD 3-Clause licence"
                                : ", NOT the expected licences");
      const bool wrote = shoot("settings-system-about.png", note);
      step("settings-system-about", ok && wrote, "settings-system-about.png", note);
      return true;
    });
    S_.push_back(key(SDL_SCANCODE_ESCAPE));  // back to System
    S_.push_back(wait(4));
    select_entry(2);  // Check for updates now: its note, for the picture of the page
    S_.push_back(wait(kSettle));
    S_.push_back([this] {
      std::string note;
      shoot("settings-system.png", note);  // looked at, not a step of its own
      return true;
    });
    select_entry(0);  // Language
    S_.push_back([this] {  // Right, through Auto and the files found, to 日本語
      if (language() == "ja" && settings_.language == "ja") return true;
      if (st_->stage_frames > 40) return true;  // title-menu-japanese reports it
      if (st_->stage_frames % 4 == 0) {
        push_key(window_, SDL_SCANCODE_RIGHT, true);
        push_key(window_, SDL_SCANCODE_RIGHT, false);
      }
      return false;
    });
    S_.push_back(wait(4));
    S_.push_back(key(SDL_SCANCODE_ESCAPE));  // the pause menu
    S_.push_back(wait(4));
    select_entry(6);  // Quit to menu
    S_.push_back(key(SDL_SCANCODE_RETURN));
    S_.push_back(wait(70));
    S_.push_back([=, this] {
      const Settings disk = settings_on_disk(opt_.data);
      // Every Japanese word the program has, in each face it may be set in.
      std::string missing;
      const std::string keep = language();
      set_language("ja");
      for (int i = 0; i < static_cast<int>(S::kCount); ++i)
        for (const Weight w : {Weight::kRegular, Weight::kBold, Weight::kDisplay})
          for (const char c : text_.missing_glyphs(tr(static_cast<S>(i)), w))
            if (missing.find(c) == std::string::npos) missing += c;
      set_language(keep);
      // The picture differs from the English one where the words are.
      std::vector<uint8_t> rgb;
      int w = 0, h = 0;
      render();
      const bool read = read_canvas(rgb, w, h);
      present();
      float diff = 0;
      if (read && st_->title_w == w && st_->title_h == h && !st_->title_rgb.empty()) {
        const int x0 = 150, y0 = 400, bw = 700, bh = 520;
        diff = mean_abs_diff(blocks(rgb, w, x0, y0, bw, bh, 70, 52), blocks(st_->title_rgb, w, x0, y0, bw, bh, 70, 52));
      }
      const bool ok = ui_->page() == Page::kTitle && language() == "ja" && disk.language == "ja" &&
                      missing.empty() && diff > 1.0f && text_.ok();
      char d[32];
      std::snprintf(d, sizeof d, "%.1f", diff);
      std::string note = std::string(ui_->page() == Page::kTitle ? "Quit to menu reached the title" : "NOT on the title") +
                         " in " + (language() == "ja" ? "Japanese" : "NOT Japanese") + " (settings.toml: " +
                         (disk.language == "ja" ? "ja" : "en") + "); every Japanese string's glyphs " +
                         (missing.empty() ? "are in all three faces" : "MISSING: " + missing) +
                         "; the menu's words differ from the English picture by " + d + " on average";
      const bool wrote = read && write_png(st_->out / "title-menu-japanese.png", rgb, w, h);
      step("title-menu-japanese", ok && wrote, "title-menu-japanese.png", note);
      return true;
    });
    S_.push_back([this] {
      // For casual-flag and replay-exact (the second start): the credit just ended left a replay, marked casual by
      // its state load; the board behind the title begins plain.
      SelftestLog &log = *st_->log;
      log.casual_after_quit = rec_.casual;
      log.first_replay = last_replay_;
      Replay r;
      log.casual_replay_marked = !last_replay_.empty() && load_replay(last_replay_, r).empty() && r.casual;
      return true;
    });
    select_entry(7);  // Quit, from the menu: the program must end by itself from here
    S_.push_back(key(SDL_SCANCODE_RETURN));
  } else if (opt_.selftest_phase == 2) {
    S_.push_back(art_ready);
    S_.push_back(wait(70));
    S_.push_back([=, this] {
      const bool ok = ui_->page() == Page::kTitle && settings_.first_run_done;
      std::string note = std::string(ui_->page() == Page::kTitle ? "the second start opens on the title menu"
                                                                 : "the second start does NOT open on the title") +
                         ", not the guide; " + art_note();
      const bool wrote = shoot("first-run-once.png", note);
      step("first-run-once", ok && art_.ok() && st_->art_from_cache && wrote, "first-run-once.png", note);
      // eeprom-roundtrip: what the first start saved as it ended is what this one started from.
      const SelftestLog &log = *st_->log;
      const size_t written = log.saved_at_exit ? static_cast<size_t>(std::count_if(
                                                     log.saved_at_exit->begin(), log.saved_at_exit->end(),
                                                     [](uint16_t v) { return v != 0xffff; }))
                                               : 0;
      const bool same = log.saved_at_exit && st_->eeprom_at_start && *log.saved_at_exit == *st_->eeprom_at_start;
      step("eeprom-roundtrip", same && written > 0, "",
           std::string(log.saved_at_exit ? "ibara/saves/eeprom.nv written as the first start ended"
                                         : "NOTHING saved at the first start's end") +
               "; the second start's board started from " + (same ? "the same EEPROM" : "a DIFFERENT EEPROM") +
               "; the game wrote " + std::to_string(written) + " of 256 words");
      return true;
    });
    add_replay_steps();
    select_entry(3);  // Settings
    S_.push_back(key(SDL_SCANCODE_RETURN));
    S_.push_back(wait(4));
    S_.push_back([this] {
      if (ui_->page() != Page::kSettings) return false;
      if (ui_->tab() == 1) return true;
      push_key(window_, ui_->tab() > 1 ? SDL_SCANCODE_Q : SDL_SCANCODE_E, true);
      push_key(window_, ui_->tab() > 1 ? SDL_SCANCODE_Q : SDL_SCANCODE_E, false);
      return false;
    });
    S_.push_back(wait(kSettle));
    S_.push_back([=, this] {
      const int want = st_->log->volume_written;
      const float gain = audio_.ui_gain(), expect = (want / 100.0f) * (want / 100.0f);
      const bool ok = want == 65 && settings_.master_volume == want && ui_->row_value(S::kMasterVolume) == "65%" &&
                      std::abs(gain - expect) < 1e-3f;
      char g[64];
      std::snprintf(g, sizeof g, "%.4f (want %.4f)", gain, expect);
      std::string note = "the first start wrote " + std::to_string(want) + "; this start read " +
                         std::to_string(settings_.master_volume) + " from settings.toml and set the sound's gain to " +
                         g;
      const bool wrote = shoot("setting-persists.png", note);
      step("setting-persists", ok && wrote, "setting-persists.png", note);
      // rebind-persists: the first start rebound player 1's Shot to K, saw K press the game's shot input and Z no
      // longer press it; this start read the binding back from settings.toml and gives it to the input.
      const SelftestLog &log = *st_->log;
      const Binding &shot = settings_.controls.bind[bind_index(0, Act::kA)];
      const bool read = shot.keys == std::vector<std::string>{"K"} && input_.controls() == settings_.controls;
      step("rebind-persists", log.rebind_drives_port && read, "",
           log.rebind_note + "; the second start read Shot's keys back as [" +
               (shot.keys.empty() ? std::string() : shot.keys[0]) + (shot.keys.size() > 1 ? ", ..." : "") + "]" +
               (input_.controls() == settings_.controls ? " and plays with them" : ", NOT given to the input"));
      return true;
    });
    add_free_play_steps();
    add_speed_steps();
    S_.push_back([this] {
      quit_ = true;
      return true;
    });
  } else if (opt_.selftest_phase == 3) {
    S_.push_back(art_ready);
    S_.push_back(wait(70));
    S_.push_back([=, this] {
      // Prepared by run_selftest: saves/eeprom.nv as the first versions kept it, holding the first start's EEPROM.
      const SelftestLog &log = *st_->log;
      const std::filesystem::path old = legacy_eeprom_path(opt_.data), now = eeprom_path(opt_.data, "ibara");
      std::error_code ec;
      const bool gone = !std::filesystem::exists(old, ec);
      const bool there = std::filesystem::is_regular_file(now, ec);
      const bool used = log.saved_at_exit && st_->eeprom_at_start && *st_->eeprom_at_start == *log.saved_at_exit;
      const bool ok = gone && there && used && log.first_start_per_game && ui_->page() == Page::kTitle;
      std::string note = std::string(gone ? "saves/eeprom.nv moved away" : "saves/eeprom.nv STILL there") + "; " +
                         (there ? "ibara/saves/eeprom.nv holds it" : "NO ibara/saves/eeprom.nv") + "; the board " +
                         (used ? "started from it" : "did NOT start from it") + "; the first start kept its EEPROM " +
                         (log.first_start_per_game ? "in ibara/saves alone" : "NOT in ibara/saves alone");
      const bool wrote = shoot("data-per-game.png", note);
      step("data-per-game", ok && wrote, "data-per-game.png", note + "; " + art_note());
      return true;
    });
    add_launcher_steps();
    // copy-fits: every page's words, in both languages, measured where they were drawn.
    S_.push_back([=, this] {
      std::string note;
      const bool ok = copy_fits("copy-fits.png", note);
      step("copy-fits", ok, "copy-fits.png", note);
      return true;
    });
    S_.push_back(wait(4));
    S_.push_back([this] {
      quit_ = true;
      return true;
    });
  } else if (opt_.selftest_phase == kArtSelftestPhase) {
    // art-cache-kept (the group `base`, which every other waits for): Ibara's art cut from the board's video RAM, every
    // piece, and kept in the cache, where the next start reads back the same pixels. The other groups copy it from here.
    S_.push_back(art_ready);
    S_.push_back([=, this] {
      const std::filesystem::path cache = game_dir(opt_.data, "ibara") / "cache";
      const size_t all = game_ ? game_->art.pieces.size() : 0;
      ArtSet back;
      const bool read = game_ && read_art_cache(cache, *game_, back);
      size_t same = 0;
      for (const auto &[name, im] : st_->art_set.pieces) {
        const auto it = back.pieces.find(name);
        same += it != back.pieces.end() && it->second.w == im.w && it->second.h == im.h && it->second.px == im.px;
      }
      const bool ok = art_.ok() && !st_->art_from_cache && all > 0 && st_->art_pieces == all && read &&
                      back.pieces.size() == all && same == all;
      step("art-cache-kept", ok, "",
           art_note() + " (" + std::to_string(all) + " in the recipe); the cache " +
               (read ? "read back " + std::to_string(back.pieces.size()) + " pieces, " + std::to_string(same) +
                           " of them pixel for pixel as cut"
                     : std::string("could NOT be read back")));
      quit_ = true;
      return true;
    });
  } else if (opt_.selftest_phase == kGadgetSelftestPhase) {
    S_.push_back(art_ready);
    S_.push_back(wait(70));
    add_gadget_steps();
  } else if (opt_.selftest_phase == kPlayGadgetSelftestPhase) {
    S_.push_back(art_ready);
    S_.push_back(wait(70));
    add_play_gadget_steps();
  } else if (opt_.selftest_phase == 4) {
    S_.push_back(wait(30));
    S_.push_back([=, this] {
      const bool ok = mode_ == Mode::kMessage && !machine_ && message_.title == tr(S::kNoSetTitle) && message_fit_ &&
                      text_.ok();
      std::string note = std::string(mode_ == Mode::kMessage ? "without --game the program shows: " + message_.title
                                                             : "NO message screen") +
                         (message_fit_ ? "; everything fits above the keys" : "; it does NOT fit");
      const bool wrote = shoot("no-romset-screen.png", note);
      std::vector<uint8_t> rgb;
      int w = 0, h = 0;
      const std::string trouble = read_canvas(rgb, w, h) ? board_problems(rgb, w, h, message_, false) : "no picture";
      // The picture is named here, not as the step's: the gate takes one of so few colours for a blank.
      step("no-romset-screen", ok && wrote && trouble.empty(), "",
           note + (trouble.empty() ? "" : "; " + trouble) + " (no-romset-screen.png)");
      return true;
    });
    // Its keys: F opens the picker for a folder, Enter the one for a zip (the self-test lets each be).
    S_.push_back(key(SDL_SCANCODE_F));
    S_.push_back(wait(6));
    S_.push_back([this] {
      st_->first_pick_for = st_->picks == 1 ? st_->last_pick_for : -1;
      return true;
    });
    S_.push_back(key(SDL_SCANCODE_RETURN));
    S_.push_back(wait(6));
    S_.push_back([this] {
      const bool folder = st_->first_pick_for == static_cast<int>(PickFor::kRomFolder);
      const bool zip = st_->picks == 2 && st_->last_pick_for == static_cast<int>(PickFor::kRomZip);
      SelftestLog::Step &s = st_->log->steps.back();
      s.ok = s.ok && folder && zip && mode_ == Mode::kMessage;
      s.note += std::string("; F opened ") + (folder ? "the folder picker" : "NOT the folder picker") +
                ", Enter " + (zip ? "the zip picker" : "NOT the zip picker");
      return true;
    });
    add_before_rom_steps();  // selftest_before_rom.cpp
    S_.push_back(key(SDL_SCANCODE_ESCAPE));  // Esc on the message screen ends the program
  }
  if ((opt_.selftest_phase >= 5 && opt_.selftest_phase <= 7) || opt_.selftest_phase == kPathsSelftestPhase)
    add_packaging_steps();  // selftest_packaging.cpp
  if (opt_.selftest_phase == 8 || opt_.selftest_phase == 9) add_blk_steps();     // selftest_blk.cpp
  if (opt_.selftest_phase == 10 || opt_.selftest_phase == 11) add_pink_steps();  // selftest_pink.cpp
  if (opt_.selftest_phase == kLoudnessSelftestPhase) add_loudness_steps();       // loudness_selftest.cpp
  if (opt_.selftest_phase >= kStartArgsSelftestPhase && opt_.selftest_phase <= kBadSetSelftestPhase)
    add_select_steps();  // selftest_select.cpp
  if (opt_.selftest_phase >= kAchOffSelftestPhase && opt_.selftest_phase <= kAchPlayer2SelftestPhase)
    add_ach_steps();  // ach_selftest.cpp
  if (opt_.selftest_phase == kBossSelftestPhase || opt_.selftest_phase == kPaceSelftestPhase)
    add_versus_steps();  // gadgets_versus_selftest.cpp
  if (opt_.selftest_phase >= kRankGaugeSelftestPhase && opt_.selftest_phase <= kPinkGadgetsSelftestPhase)
    add_games_gadget_steps();  // games_gadgets_selftest.cpp
  if (opt_.selftest_phase >= kBlkAchPlainSelftestPhase && opt_.selftest_phase <= kPinkAchSixSelftestPhase)
    add_games_ach_steps();  // games_ach_selftest.cpp
  if (opt_.selftest_phase == kZipSelftestPhase || opt_.selftest_phase == kZipAgainSelftestPhase)
    add_zip_steps();  // selftest_zip.cpp
  if (opt_.selftest_phase >= kSessionSelftestFirst && opt_.selftest_phase <= kSessionSelftestLast)
    add_session_steps();  // ach_session_selftest.cpp
  if (opt_.selftest_phase >= kDropIbaraSelftestPhase && opt_.selftest_phase <= kDropPinkSelftestPhase)
    add_drop_steps();  // drop_selftest.cpp
  if (opt_.selftest_phase == kLogSelftestPhase || opt_.selftest_phase == kLogNoFolderSelftestPhase)
    add_log_steps();  // log_selftest.cpp
  if (opt_.selftest_phase >= 51 && opt_.selftest_phase <= 53) add_engine_steps();  // engine_selftest.cpp
  if (opt_.selftest_phase == kScreenSelftestPhase || opt_.selftest_phase == kScreenMissingSelftestPhase)
    add_screen_steps();  // selftest_screens.cpp
  if (opt_.selftest_phase >= kTallSelftestPhase && opt_.selftest_phase <= kTallPinkSelftestPhase)
    add_tall_steps();  // selftest_tall.cpp
}

void App::add_display_steps() {
  auto &S_ = st_->script;
  auto step = [this](const std::string &name, bool ok, const std::string &shot, const std::string &note) {
    st_->log->steps.push_back({name, ok, shot, note});
  };
  auto wait = [this](uint64_t n) { return [this, n] { return st_->stage_frames >= n; }; };
  auto key = [this](SDL_Scancode sc) {
    return [this, sc] {
      push_key(window_, sc, true);
      push_key(window_, sc, false);
      return true;
    };
  };
  auto select_entry = [&](int want) {
    S_.push_back([this, want] {
      const int at = ui_->selection(ui_->page());
      if (at == want) return true;
      if (st_->stage_frames % 3 == 0) {
        push_key(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, true);
        push_key(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, false);
      }
      return false;
    });
    S_.push_back(wait(3));
  };
  // A setting changed as the Display page changes it: applied at once and written.
  auto set_display = [this](const std::function<void(Settings &)> &change) {
    change(settings_);
    apply_settings(false);
    save_settings_now();
  };

  // display-fit: the default, the picture as large as the screen's height allows, centred, upright.
  S_.push_back([=, this] {
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    const bool read = game_picture(rgb, w, h);
    const SDL_FRect f = layout_.footprint;
    const int want_w = static_cast<int>(static_cast<float>(kGameWidth) * static_cast<float>(h) / kGameHeight) & ~1;
    const bool fills = static_cast<int>(f.h) == h && static_cast<int>(f.w) == want_w &&
                       std::abs(f.x + f.w / 2 - static_cast<float>(w) / 2) <= 1;
    const float up = read ? picture_error(rgb, w, f, 0) : 1e9f, over = read ? picture_error(rgb, w, f, 180) : 0;
    const bool ok = mode_ == Mode::kGame && settings_.scaling == Scaling::kFit && settings_.rotation == 0 && fills &&
                    up < 6 && up * 3 < over;
    const std::string note = std::string(settings_.scaling == Scaling::kFit ? "Fit (the default)" : "NOT Fit") +
                             ": the picture " + rect_text(f) + (fills ? ", the screen's whole height, centred" : ", NOT the screen's height centred") +
                             "; it differs from the board's picture by " + num(up) + " (turned over: " + num(over) + ")";
    const bool wrote = read && write_png(st_->out / "display-fit.png", rgb, w, h);
    step("display-fit", ok && wrote, "display-fit.png", note);
    return true;
  });

  // screenshot-native: the screenshot key in play writes the board's picture at 240 x 320 and the screen as shown.
  S_.push_back([this] {
    st_->shot_native.clear();
    const SDL_Scancode sc = SDL_GetScancodeFromName(shot_key(settings_).c_str());
    push_key(window_, sc, true);
    push_key(window_, sc, false);
    return true;
  });
  S_.push_back(wait(3));
  // The files are written on a worker thread while play goes on; the step reads them once it is done (a few
  // seconds at most, else the step reports that nothing was written).
  S_.push_back([this] { return (shot_jobs_.empty() && !st_->shot_native.empty()) || st_->stage_frames > 600; });
  S_.push_back([=, this] {
    int w = 0, h = 0, sw = 0, sh = 0;
    std::vector<uint8_t> px, shown_px;
    const std::string why = st_->shot_native.empty() ? "NO screenshot was written" : read_png(st_->shot_native, w, h, &px);
    const std::string why_shown = st_->shot_shown.empty() ? "NO picture as shown" : read_png(st_->shot_shown, sw, sh, &shown_px);
    size_t differ = 0, checked = 0;
    if (why.empty() && w == kGameWidth && h == kGameHeight && st_->shot_upright.size() == static_cast<size_t>(w) * h)
      for (size_t i = 0; i < st_->shot_upright.size(); ++i, ++checked) {
        const uint32_t p = st_->shot_upright[i];
        differ += px[i * 3] != static_cast<uint8_t>(p >> 16) || px[i * 3 + 1] != static_cast<uint8_t>(p >> 8) ||
                  px[i * 3 + 2] != static_cast<uint8_t>(p);
      }
    std::error_code ec;
    const bool in_folder = !st_->shot_native.empty() &&
                           std::filesystem::equivalent(st_->shot_native.parent_path(),
                                                       game_dir(opt_.data, "ibara") / "screenshots", ec);
    const bool ok = why.empty() && w == kGameWidth && h == kGameHeight && checked > 0 && differ == 0 &&
                    why_shown.empty() && sw == canvas_w_ && sh == canvas_h_ && in_folder;
    const std::string name = path_to_utf8(st_->shot_native.filename());
    std::string note = shot_key(settings_) + " in play wrote " +
                       (st_->shot_native.empty() ? "NOTHING" : "ibara/screenshots/" + name) + ": " +
                       (why.empty() ? "a " + std::to_string(w) + "x" + std::to_string(h) + " PNG, " +
                                          std::to_string(checked) + " pixels checked against the board's picture, " +
                                          std::to_string(differ) + " differ"
                                    : why) +
                       "; the screen as shown: " +
                       (why_shown.empty() ? std::to_string(sw) + "x" + std::to_string(sh) : why_shown) +
                       (in_folder ? "" : "; NOT in the game's screenshots folder");
    // The two files as read back, for a person to look at: the native one at three times its size, and the one as
    // shown at half its size.
    bool wrote = false;
    if (why.empty() && why_shown.empty() && w == kGameWidth && h == kGameHeight && sw >= 2 && sh >= 2) {
      const int ow = 1920, oh = 1080;
      std::vector<uint8_t> sheet(static_cast<size_t>(ow) * oh * 3, 24);
      for (int y = 0; y < h * 3; ++y)
        for (int x = 0; x < w * 3; ++x)
          std::copy_n(&px[(static_cast<size_t>(y / 3) * w + x / 3) * 3], 3,
                      &sheet[(static_cast<size_t>(60 + y) * ow + 60 + x) * 3]);
      for (int y = 0; y < std::min(sh / 2, 540); ++y)
        for (int x = 0; x < std::min(sw / 2, 960); ++x)
          std::copy_n(&shown_px[(static_cast<size_t>(y * 2) * sw + x * 2) * 3], 3,
                      &sheet[(static_cast<size_t>(270 + y) * ow + 900 + x) * 3]);
      wrote = write_png(st_->out / "screenshot-native.png", sheet, ow, oh);
    }
    step("screenshot-native", ok && wrote, "screenshot-native.png", note + (wrote ? "" : "; no picture of them"));
    return true;
  });

  // settings-display: the Display page, reached from the pause menu as a player does; Right on Scaling chooses
  // Whole number, which the page shows, applies and writes.
  S_.push_back(key(SDL_SCANCODE_ESCAPE));
  S_.push_back(wait(10));
  select_entry(4);  // Settings
  S_.push_back(key(SDL_SCANCODE_RETURN));
  S_.push_back(wait(4));
  S_.push_back([this] {  // to the Display page
    if (ui_->page() != Page::kSettings) return false;
    if (ui_->tab() == 0) return true;
    if (st_->stage_frames % 3 == 0) {
      push_key(window_, SDL_SCANCODE_Q, true);
      push_key(window_, SDL_SCANCODE_Q, false);
    }
    return false;
  });
  select_entry(1);  // Scaling
  S_.push_back(key(SDL_SCANCODE_RIGHT));
  S_.push_back(wait(kSettle));
  S_.push_back([=, this] {
    const Settings disk = settings_on_disk(opt_.data);
    const std::string shown = ui_->row_value(S::kScaling);
    const bool on_page = ui_->page() == Page::kSettings && ui_->tab() == 0;
    const bool ok = on_page && settings_.scaling == Scaling::kInteger && disk.scaling == Scaling::kInteger &&
                    shown == tr(S::kScaleInteger) && ui_->wants_screen_preview() && preview_ && preview_half_;
    std::string note = std::string(on_page ? "the Display page, from the pause menu" : "NOT the Display page") +
                       "; Right on Scaling chose " + shown + ", settings.toml holds " +
                       (disk.scaling == Scaling::kInteger ? "integer" : "NOT integer") + "; the preview " +
                       (preview_ ? "shows the screen as set" : "is MISSING");
    const bool wrote = shoot("settings-display.png", note);
    step("settings-display", ok && wrote, "settings-display.png", note);
    return true;
  });

  // screenshot-rebind: Enter on Screenshot button waits for a key, its prompt clear of the row's label; a key the
  // game uses is refused, a free one is taken, shown and written.
  select_entry(9);  // Screenshot button
  S_.push_back(key(SDL_SCANCODE_RETURN));
  S_.push_back(wait(kSettle));
  S_.push_back([this] {  // a game key: refused, still waiting
    st_->rebind_waiting = ui_->capturing();
    st_->rebind_fits = ui_->capture_fits();
    std::string note;
    st_->rebind_shot = shoot("screenshot-rebind.png", note);
    push_key(window_, SDL_SCANCODE_Z, true);
    push_key(window_, SDL_SCANCODE_Z, false);
    return true;
  });
  S_.push_back(wait(4));
  S_.push_back([this] {  // a free key: taken
    st_->rebind_refused = ui_->capturing() && shot_key(settings_) == "F12";
    push_key(window_, SDL_SCANCODE_F10, true);
    push_key(window_, SDL_SCANCODE_F10, false);
    return true;
  });
  S_.push_back(wait(kSettle));
  S_.push_back([=, this] {
    const Settings disk = settings_on_disk(opt_.data);
    const std::string shown = ui_->row_value(S::kScreenshotKey);
    const bool taken = !ui_->capturing() && shot_key(settings_) == "F10" && shot_key(disk) == "F10" &&
                       shown.find("F10") != std::string::npos;
    const bool ok = st_->rebind_waiting && st_->rebind_fits && st_->rebind_refused && taken && st_->rebind_shot;
    const std::string note =
        std::string(st_->rebind_waiting ? "Enter on Screenshot button waited for a key" : "Enter did NOT wait for a key") +
        (st_->rebind_fits ? ", the prompt clear of the row's label" : ", the prompt OVERPRINTS the row's label") +
        "; Z (a game key) was " + (st_->rebind_refused ? "refused" : "NOT refused") + "; F10 " +
        (taken ? "was taken, shown as " + shown + " and written to settings.toml"
               : "was NOT taken (row shows " + shown + ", settings.toml holds " + shot_key(disk) + ")");
    step("screenshot-rebind", ok, "screenshot-rebind.png", note);
    set_display([](Settings &s) { s.controls.bind[bind_index(Sys::kScreenshot)] = default_binding(bind_index(Sys::kScreenshot)); });
    return true;
  });
  S_.push_back(key(SDL_SCANCODE_ESCAPE));  // the pause menu
  S_.push_back(wait(4));
  S_.push_back(key(SDL_SCANCODE_ESCAPE));  // the game
  S_.push_back([this] { return mode_ == Mode::kGame; });
  S_.push_back(wait(3));

  // display-integer: every pixel of the board's picture is the same whole number of screen pixels, exactly.
  S_.push_back([=, this] {
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    const bool read = game_picture(rgb, w, h);
    const SDL_FRect f = layout_.footprint;
    const int k = static_cast<int>(f.h) / kGameHeight;
    const int want_k = std::max(1, std::min(w / kGameWidth, h / kGameHeight));
    size_t checked = 0, differ = 0;
    if (read && k == want_k && static_cast<int>(f.w) == kGameWidth * k && static_cast<int>(f.h) == kGameHeight * k)
      for (int y = 0; y < static_cast<int>(f.h); ++y)
        for (int x = 0; x < static_cast<int>(f.w); ++x, ++checked) {
          const uint32_t p = upright_[static_cast<size_t>(y / k) * kGameWidth + x / k];
          const uint8_t *c = &rgb[(static_cast<size_t>(f.y + y) * w + static_cast<size_t>(f.x + x)) * 3];
          differ += c[0] != static_cast<uint8_t>(p >> 16) || c[1] != static_cast<uint8_t>(p >> 8) ||
                    c[2] != static_cast<uint8_t>(p);
        }
    const bool ok = mode_ == Mode::kGame && settings_.scaling == Scaling::kInteger && checked > 0 && differ == 0;
    const std::string note = std::string(settings_.scaling == Scaling::kInteger ? "Whole number (set on the Display page)"
                                                                                : "NOT Whole number") +
                             ": each of the board's pixels is " + std::to_string(k) + "x" + std::to_string(k) +
                             " screen pixels (" + std::to_string(want_k) + " fits), the picture " + rect_text(f) + "; " +
                             std::to_string(checked) + " pixels checked against the board's picture, " +
                             std::to_string(differ) + " differ";
    const bool wrote = read && write_png(st_->out / "display-integer.png", rgb, w, h);
    step("display-integer", ok && wrote, "display-integer.png", note);
    return true;
  });

  // display-rotated-90: turned a quarter clockwise for a monitor on its side, filling the screen's height.
  S_.push_back([=, this] {
    set_display([](Settings &s) {
      s.scaling = Scaling::kFit;
      s.rotation = 90;
    });
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    const bool read = game_picture(rgb, w, h);
    const SDL_FRect f = layout_.footprint;
    const int want_w = static_cast<int>(static_cast<float>(kGameHeight) * static_cast<float>(h) / kGameWidth) & ~1;
    const bool fills = static_cast<int>(f.h) == h && static_cast<int>(f.w) == want_w;
    const float e90 = read ? picture_error(rgb, w, f, 90) : 1e9f, e270 = read ? picture_error(rgb, w, f, 270) : 0;
    const bool disk = settings_on_disk(opt_.data).rotation == 90;
    const bool ok = settings_.rotation == 90 && disk && fills && e90 < 6 && e90 * 3 < e270;
    const std::string note = "rotation 90 (settings.toml " + std::string(disk ? "holds it" : "does NOT hold it") +
                             "): the picture lies on its side, " + rect_text(f) +
                             (fills ? ", the screen's whole height" : ", NOT the screen's height") +
                             "; it differs from the board's picture turned clockwise by " + num(e90) +
                             " (turned the other way: " + num(e270) + ")";
    const bool wrote = read && write_png(st_->out / "display-rotated-90.png", rgb, w, h);
    step("display-rotated-90", ok && wrote, "display-rotated-90.png", note);
    return true;
  });

  // display-crt-filter: the arcade monitor's lines, grille and glow change the picture, line by line.
  S_.push_back([=, this] {
    set_display([](Settings &s) {
      s.rotation = 0;
      s.filter = Filter::kOff;
    });
    std::vector<uint8_t> plain, crt;
    int w = 0, h = 0, w2 = 0, h2 = 0;
    bool read = game_picture(plain, w, h);
    set_display([](Settings &s) {
      s.filter = Filter::kCrt;
      s.filter_strength = 60;
    });
    read = game_picture(crt, w2, h2) && read && w == w2 && h == h2;
    const SDL_FRect f = layout_.footprint;
    double diff = 0;
    float lo = 1e9f, hi = 0;
    if (read) {
      // Over the picture: the mean difference, and each column's light against the unfiltered one's (the board's
      // lines run up the upright picture, so the filter's lines are columns).
      size_t n = 0;
      for (int x = static_cast<int>(f.x) + 40; x < static_cast<int>(f.x) + 120; ++x) {
        double a = 0, b = 0;
        for (int y = static_cast<int>(f.y); y < static_cast<int>(f.y + f.h); ++y) {
          const size_t i = (static_cast<size_t>(y) * w + x) * 3;
          for (int c = 0; c < 3; ++c) {
            a += crt[i + c];
            b += plain[i + c];
          }
        }
        if (b > 0) {
          lo = std::min(lo, static_cast<float>(a / b));
          hi = std::max(hi, static_cast<float>(a / b));
        }
      }
      for (int y = static_cast<int>(f.y); y < static_cast<int>(f.y + f.h); y += 2)
        for (int x = static_cast<int>(f.x); x < static_cast<int>(f.x + f.w); x += 2, ++n) {
          const size_t i = (static_cast<size_t>(y) * w + x) * 3;
          for (int c = 0; c < 3; ++c) diff += std::abs(static_cast<int>(crt[i + c]) - static_cast<int>(plain[i + c]));
        }
      diff /= static_cast<double>(std::max<size_t>(1, n) * 3);
    }
    const bool disk = settings_on_disk(opt_.data).filter == Filter::kCrt;
    const bool ok = read && settings_.filter == Filter::kCrt && disk && diff > 4 && hi - lo > 0.15f;
    const std::string note = "the arcade monitor filter at 60% (settings.toml " +
                             std::string(disk ? "holds crt" : "does NOT hold crt") +
                             "): the picture differs from the unfiltered one by " + num(static_cast<float>(diff)) +
                             " on average; its columns hold " + num(lo * 100) + "% to " + num(hi * 100) +
                             "% of the unfiltered light, line by line";
    const bool wrote = read && write_png(st_->out / "display-crt-filter.png", crt, w, h);
    step("display-crt-filter", ok && wrote, "display-crt-filter.png", note);
    return true;
  });

  // display-side-art: the panels beside the playfield, composed from the game's own pictures (the ROM set's art), dim
  // beside the playfield, not one picture repeated, and nothing over the game.
  S_.push_back([=, this] {
    set_display([](Settings &s) {
      s.filter = Filter::kOff;
      s.side_panels = SidePanels::kPlain;
    });
    std::vector<uint8_t> plain, art;
    int w = 0, h = 0, w2 = 0, h2 = 0;
    bool read = game_picture(plain, w, h);
    set_display([](Settings &s) { s.side_panels = SidePanels::kArt; });
    read = game_picture(art, w2, h2) && read && w == w2 && h == h2;
    const SDL_FRect f = layout_.footprint;
    const SidePanelArt *made = screen_.shown_art();
    size_t game_differ = 0, panel_px = 0;
    double panel_diff = 0;
    std::set<uint32_t> colours;
    std::vector<int> lum_panel, lum_game;
    auto lum = [](const uint8_t *c) { return (c[0] * 299 + c[1] * 587 + c[2] * 114) / 1000; };
    if (read)
      for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
          const size_t i = (static_cast<size_t>(y) * w + x) * 3;
          const bool in_game = x >= f.x && x < f.x + f.w && y >= f.y && y < f.y + f.h;
          if (in_game) {
            game_differ += art[i] != plain[i] || art[i + 1] != plain[i + 1] || art[i + 2] != plain[i + 2];
            if ((x + y) % 3 == 0) lum_game.push_back(lum(&art[i]));
          } else {
            ++panel_px;
            for (int c = 0; c < 3; ++c) panel_diff += std::abs(static_cast<int>(art[i + c]) - static_cast<int>(plain[i + c]));
            if ((x + y) % 5 == 0) colours.insert((art[i] << 16) | (art[i + 1] << 8) | art[i + 2]);
            if ((x + y) % 3 == 0) lum_panel.push_back(lum(&art[i]));
          }
        }
    panel_diff /= static_cast<double>(std::max<size_t>(1, panel_px) * 3);
    // The brightness beside the game against the game's own: the mean, and the brightest 1% (the playfield's
    // explosions and texts; the panels' pale rose).
    auto mean = [](const std::vector<int> &v) {
      double sum = 0;
      for (const int l : v) sum += l;
      return static_cast<float>(sum / static_cast<double>(std::max<size_t>(1, v.size())));
    };
    auto top1 = [](std::vector<int> v) {
      if (v.empty()) return 0;
      const size_t at = v.size() * 99 / 100;
      std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(at), v.end());
      return v[at];
    };
    const float mean_panel = mean(lum_panel), mean_game = mean(lum_game);
    const int top_panel = top1(lum_panel), top_game = top1(lum_game);
    // What the panels show against the ROM's picture they were made from, sampled the way they say they were: over
    // the upper half of each panel (the silhouettes stand lower), clear of the shadow along the playfield, in blocks
    // of 16 x 16 pixels. And the left panel against the right one turned over (the same picture repeated would match).
    float corr = 0, mad = 0, mirror = 0;
    int blocks_n = 0;
    std::string base = made ? made->base : "";
    const auto piece = made ? st_->art_set.pieces.find(made->base) : st_->art_set.pieces.end();
    if (read && made && piece != st_->art_set.pieces.end()) {
      const ArtImage &im = piece->second;
      const int lw = made->left_w, x1 = static_cast<int>(f.x + f.w), shade = static_cast<int>(70.0f * h / 1080.0f);
      std::vector<double> got, want;
      auto block = [&](int sx, int sy, bool right) {
        double g = 0, e = 0;
        for (int y = sy; y < sy + 16; ++y)
          for (int x = sx; x < sx + 16; ++x) {
            const int cx = right ? lw + (x - x1) : x;  // in the composed picture
            const float u = (static_cast<float>(cx) + made->ox + 0.5f) / made->scale - 0.5f;
            const float v = (static_cast<float>(y) + made->oy + 0.5f) / made->scale - 0.5f;
            const int px = std::clamp(static_cast<int>(std::lround(u)), 0, im.w - 1);
            const int py = std::clamp(static_cast<int>(std::lround(v)), 0, im.h - 1);
            const uint32_t p = im.px[static_cast<size_t>(py) * im.w + px];
            const uint8_t c[3] = {static_cast<uint8_t>(p >> 16), static_cast<uint8_t>(p >> 8), static_cast<uint8_t>(p)};
            e += lum(c) * side_panel_dim(*made, cx, y);
            g += lum(&art[(static_cast<size_t>(y) * w + x) * 3]);
          }
        got.push_back(g / 256);
        want.push_back(e / 256);
      };
      const int rows = h / 2 / 16;
      for (int by = 0; by < rows; ++by) {
        for (int bx = 0; (bx + 1) * 16 <= static_cast<int>(f.x) - shade; ++bx) block(bx * 16, by * 16, false);
        for (int bx = 0; x1 + shade + (bx + 1) * 16 <= w; ++bx) block(x1 + shade + bx * 16, by * 16, true);
      }
      blocks_n = static_cast<int>(got.size());
      double mg = 0, mw = 0;
      for (int i = 0; i < blocks_n; ++i) mg += got[i], mw += want[i];
      mg /= std::max(1, blocks_n);
      mw /= std::max(1, blocks_n);
      double sgw = 0, sgg = 0, sww = 0;
      for (int i = 0; i < blocks_n; ++i) {
        sgw += (got[i] - mg) * (want[i] - mw);
        sgg += (got[i] - mg) * (got[i] - mg);
        sww += (want[i] - mw) * (want[i] - mw);
        mad += static_cast<float>(std::abs(got[i] - want[i]));
      }
      corr = sgg > 0 && sww > 0 ? static_cast<float>(sgw / std::sqrt(sgg * sww)) : 0;
      mad /= static_cast<float>(std::max(1, blocks_n));
      // The left panel beside the right one turned over, pixel by pixel from their outer edges.
      const int pw = std::min(static_cast<int>(f.x), w - x1);
      size_t n = 0;
      for (int y = 0; y < h; y += 4)
        for (int x = 0; x < pw; x += 4, ++n) {
          const uint8_t *a = &art[(static_cast<size_t>(y) * w + x) * 3];
          const uint8_t *b = &art[(static_cast<size_t>(y) * w + (w - 1 - x)) * 3];
          for (int c = 0; c < 3; ++c) mirror += static_cast<float>(std::abs(a[c] - b[c]));
        }
      mirror /= static_cast<float>(std::max<size_t>(1, n) * 3);
    }
    const bool disk = settings_on_disk(opt_.data).side_panels == SidePanels::kArt;
    const bool from_rom = made && !base.empty() && blocks_n >= 200 && corr > 0.9f && mad < 10;
    const bool dim = mean_panel < 0.7f * mean_game && top_panel < top_game;
    const bool ok = read && settings_.side_panels == SidePanels::kArt && disk && f.x >= 300 && game_differ == 0 &&
                    panel_diff > 15 && colours.size() > 1000 && from_rom && dim && mirror > 12;
    const std::string note =
        "side panels: art (settings.toml " + std::string(disk ? "holds it" : "does NOT hold it") + "), " +
        std::to_string(static_cast<int>(f.x)) + " px each side of the playfield; " +
        (made ? "composed from the ROM set's " + base + " at " + num(made->scale) + "x both ways" +
                    (made->figures_k ? ", the silhouettes at " + std::to_string(made->figures_k) + "x"
                                     : ", NO silhouettes")
              : std::string("NO art shown")) +
        "; over " + std::to_string(blocks_n) + " blocks of the panels' upper half the picture follows that piece " +
        "(correlation " + num(corr) + ", mean difference " + num(mad) + "); the left panel differs from the right " +
        "turned over by " + num(mirror) + "; brightness beside the game " + num(mean_panel) + " on average against " +
        "the playfield's " + num(mean_game) + ", its brightest 1% from " + std::to_string(top_panel) + " against " +
        std::to_string(top_game) + "; " + std::to_string(colours.size()) + " colours, " +
        num(static_cast<float>(panel_diff)) + " from the plain panels on average; " + std::to_string(game_differ) +
        " pixels of the playfield changed";
    const bool wrote = read && write_png(st_->out / "display-side-art.png", art, w, h);
    step("display-side-art", ok && wrote, "display-side-art.png", note);
    // Back to the defaults for what follows.
    set_display([](Settings &s) {
      const Settings d;
      s.rotation = d.rotation;
      s.scaling = d.scaling;
      s.filter = d.filter;
      s.filter_strength = d.filter_strength;
      s.side_panels = d.side_panels;
    });
    return true;
  });
}

void App::add_controls_steps() {
  auto &S_ = st_->script;
  auto step = [this](const std::string &name, bool ok, const std::string &shot, const std::string &note) {
    st_->log->steps.push_back({name, ok, shot, note});
  };
  auto wait = [this](uint64_t n) { return [this, n] { return st_->stage_frames >= n; }; };
  auto key = [this](SDL_Scancode sc) {
    return [this, sc] {
      push_key(window_, sc, true);
      push_key(window_, sc, false);
      return true;
    };
  };
  auto press = [&](SDL_Scancode sc) {
    S_.push_back(key(sc));
    S_.push_back(wait(4));
  };
  auto select_entry = [&](int want) {
    S_.push_back([this, want] {
      const int at = ui_->selection(ui_->page());
      if (at == want) return true;
      if (st_->stage_frames % 3 == 0) {
        push_key(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, true);
        push_key(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, false);
      }
      return false;
    });
    S_.push_back(wait(3));
  };
  const int shot = bind_index(0, Act::kA), bomb = bind_index(0, Act::kB), rapid = bind_index(0, Act::kRapidA);
  auto keys_of = [this](int i) { return settings_.controls.bind[static_cast<size_t>(i)].keys; };

  // settings-controls: Controls from the pause menu. Player 1's Shot takes K (Enter, then the key); Rapid shot's
  // rate goes up a step (Left to its rate, Enter); Bomb takes A, player 2's Shot, and the page shows the two sharing
  // it; then Tab clears Bomb's key and X is bound again.
  select_entry(5);  // Controls
  S_.push_back(key(SDL_SCANCODE_RETURN));
  S_.push_back(wait(kSettle));
  select_entry(static_cast<int>(Act::kA));
  press(SDL_SCANCODE_RETURN);
  press(SDL_SCANCODE_K);
  select_entry(static_cast<int>(Act::kRapidA));
  press(SDL_SCANCODE_LEFT);
  press(SDL_SCANCODE_RETURN);
  select_entry(static_cast<int>(Act::kB));
  press(SDL_SCANCODE_RETURN);
  S_.push_back(key(SDL_SCANCODE_A));
  S_.push_back(wait(kSettle));
  S_.push_back([=, this] {
    const bool on_page = ui_->page() == Page::kControls && ui_->controls_tab() == 0 && ui_->covers_game();
    const std::vector<int> clash = conflicts(settings_.controls, bomb, 0);
    const bool shows_clash = clash.size() == 1 && clash[0] == bind_index(1, Act::kA) &&
                             shared_input(settings_.controls, bomb, "A", 0);
    const Settings disk = settings_on_disk(opt_.data);
    const int rate = settings_.controls.bind[static_cast<size_t>(rapid)].rate;
    const bool ok = on_page && keys_of(shot) == std::vector<std::string>{"K"} &&
                    disk.controls.bind[static_cast<size_t>(shot)].keys == std::vector<std::string>{"K"} &&
                    keys_of(bomb) == std::vector<std::string>{"A"} && shows_clash && rate == 20 &&
                    disk.controls.bind[static_cast<size_t>(rapid)].rate == 20 && !ui_->capturing();
    st_->ctl_note = std::string(on_page ? "the Controls page over the paused game" : "NOT the Controls page") +
                     "; Shot rebound to " + (keys_of(shot).empty() ? "nothing" : keys_of(shot)[0]) +
                     " (settings.toml holds it), Rapid shot's rate " + std::to_string(rate) + "/s, Bomb on A " +
                     (shows_clash ? "shown sharing it with Player 2's Shot" : "NOT shown as a clash");
    std::string note;
    st_->ctl_shot = shoot("settings-controls.png", note);
    st_->ctl_ok = ok;
    return true;
  });
  press(SDL_SCANCODE_TAB);  // clear Bomb's key
  S_.push_back([=, this] {
    st_->ctl_cleared = keys_of(bomb).empty();
    return true;
  });
  press(SDL_SCANCODE_RETURN);
  press(SDL_SCANCODE_X);
  S_.push_back([=, this] {
    const bool restored = keys_of(bomb) == std::vector<std::string>{"X"} &&
                          conflicts(settings_.controls, bomb, 0).empty();
    step("settings-controls", st_->ctl_ok && st_->ctl_cleared && restored && st_->ctl_shot,
         "settings-controls.png",
         st_->ctl_note + "; Tab " + (st_->ctl_cleared ? "cleared it" : "did NOT clear it") + ", X " +
             (restored ? "bound again with nothing shared" : "NOT bound again"));
    return true;
  });

  // controls-add-input: on Button D, Shift+Enter then B gives its key cell a second key (V and B); on its pad cell
  // the pad's X (Add) then the d-pad's Up, held, gives it the d-pad too (Y and D-pad Up), and the held direction
  // moves neither the row nor the column. Enter then V, and Enter then the pad's Y, put the defaults back.
  const int button_d = bind_index(0, Act::kD);
  auto pad_button = [this](SDL_GamepadButton b, bool down) {
    return [this, b, down] {
      if (st_->pad) SDL_SetJoystickVirtualButton(st_->pad, b, down);
      return true;
    };
  };
  auto pads_of = [this](int i) { return settings_.controls.bind[static_cast<size_t>(i)].pad; };
  select_entry(static_cast<int>(Act::kD));
  S_.push_back([this] {
    if (ui_->controls_column() == 1) return true;
    if (st_->stage_frames % 3 == 0) {
      push_key(window_, ui_->controls_column() > 1 ? SDL_SCANCODE_LEFT : SDL_SCANCODE_RIGHT, true);
      push_key(window_, ui_->controls_column() > 1 ? SDL_SCANCODE_LEFT : SDL_SCANCODE_RIGHT, false);
    }
    return false;
  });
  S_.push_back(wait(3));
  S_.push_back([this] {
    push_key(window_, SDL_SCANCODE_RETURN, true, SDL_KMOD_LSHIFT);
    push_key(window_, SDL_SCANCODE_RETURN, false, SDL_KMOD_LSHIFT);
    return true;
  });
  S_.push_back(wait(4));
  press(SDL_SCANCODE_B);
  press(SDL_SCANCODE_RIGHT);  // the pad cell
  S_.push_back(pad_button(SDL_GAMEPAD_BUTTON_WEST, true));
  S_.push_back(wait(2));
  S_.push_back(pad_button(SDL_GAMEPAD_BUTTON_WEST, false));
  S_.push_back(wait(4));
  S_.push_back(pad_button(SDL_GAMEPAD_BUTTON_DPAD_UP, true));
  S_.push_back(wait(40));  // past the menus' repeat delay
  S_.push_back([=, this] {
    st_->add_row = ui_->selection(Page::kControls);
    st_->add_col = ui_->controls_column();
    st_->add_keys = keys_of(button_d);
    st_->add_pad = pads_of(button_d);
    return true;
  });
  S_.push_back(pad_button(SDL_GAMEPAD_BUTTON_DPAD_UP, false));
  S_.push_back(wait(4));
  press(SDL_SCANCODE_RETURN);
  S_.push_back(pad_button(SDL_GAMEPAD_BUTTON_NORTH, true));
  S_.push_back(wait(2));
  S_.push_back(pad_button(SDL_GAMEPAD_BUTTON_NORTH, false));
  S_.push_back(wait(4));
  press(SDL_SCANCODE_LEFT);
  press(SDL_SCANCODE_RETURN);
  press(SDL_SCANCODE_V);
  S_.push_back([=, this] {
    auto list = [](const std::vector<std::string> &v) {
      std::string s;
      for (const std::string &x : v) s += (s.empty() ? "" : " and ") + x;
      return s.empty() ? std::string("nothing") : s;
    };
    const Settings disk = settings_on_disk(opt_.data);
    const bool added = st_->add_keys == std::vector<std::string>{"V", "B"} &&
                       st_->add_pad == std::vector<std::string>{"y", "dpup"};
    const bool still = st_->add_row == static_cast<int>(Act::kD) && st_->add_col == 2;
    const bool back = keys_of(button_d) == std::vector<std::string>{"V"} &&
                      pads_of(button_d) == std::vector<std::string>{"y"} &&
                      disk.controls.bind[static_cast<size_t>(button_d)] == default_binding(button_d);
    step("controls-add-input", added && still && back && !ui_->capturing(), "",
         "Button D took a second input with Add: keys " + list(st_->add_keys) + ", pad " + list(st_->add_pad) +
             (added ? "" : " (want V and B, y and dpup)") + "; the d-pad held after binding it " +
             (still ? "moved nothing" : "MOVED the selection to row " + std::to_string(st_->add_row) + ", column " +
                                           std::to_string(st_->add_col)) +
             "; Enter rebound each cell to one input: " + (back ? "the defaults again" : "NOT the defaults"));
    return true;
  });

  // controls-rate-mouse: a click on Rapid shot's left chevron lowers its rate a step (20 to 15), on the right one
  // raises it again.
  const int rapid_row = static_cast<int>(Act::kRapidA);
  select_entry(rapid_row);
  S_.push_back(wait(4));
  auto click_chevron = [=, this](int kind) {
    return [=, this] {
      float x = 0, y = 0;
      const bool found = ui_->target(kind, rapid_row, x, y);
      if (found) ui_->mouse_down(x, y, SDL_BUTTON_LEFT);
      const int rate_after = settings_.controls.bind[static_cast<size_t>(rapid)].rate;
      (kind == 2 ? st_->rate_left_found : st_->rate_right_found) = found;
      (kind == 2 ? st_->rate_lowered : st_->rate_raised) = rate_after;
      return true;
    };
  };
  S_.push_back(click_chevron(2));
  S_.push_back(wait(4));
  S_.push_back(click_chevron(3));
  S_.push_back(wait(4));
  S_.push_back([=, this] {
    const int disk = settings_on_disk(opt_.data).controls.bind[static_cast<size_t>(rapid)].rate;
    const bool ok = st_->rate_left_found && st_->rate_right_found && st_->rate_lowered == 15 &&
                    st_->rate_raised == 20 && disk == 20 && ui_->controls_column() == 0;
    step("controls-rate-mouse", ok, "",
         std::string(st_->rate_left_found && st_->rate_right_found ? "" : "a chevron was NOT drawn; ") +
             "Rapid shot at 20/s: a click on its left chevron set " + std::to_string(st_->rate_lowered) +
             "/s (want 15), on the right one " + std::to_string(st_->rate_raised) + "/s (want 20); settings.toml " +
             std::to_string(disk));
    return true;
  });

  // rebind-persists (in play): K presses the game's shot input (PORT_D bit 4, low when pressed), Z no longer does.
  press(SDL_SCANCODE_ESCAPE);  // the pause menu
  S_.push_back(key(SDL_SCANCODE_ESCAPE));  // the game
  S_.push_back([this] { return mode_ == Mode::kGame; });
  S_.push_back(wait(3));
  S_.push_back([this] {
    push_key(window_, SDL_SCANCODE_K, true);
    return true;
  });
  S_.push_back(wait(2));
  S_.push_back([this] {
    st_->new_key_presses = !(machine_->input_ports()[1] & 0x10);
    push_key(window_, SDL_SCANCODE_K, false);
    push_key(window_, SDL_SCANCODE_Z, true);
    return true;
  });
  S_.push_back(wait(2));
  S_.push_back([=, this] {
    st_->old_key_presses = !(machine_->input_ports()[1] & 0x10);
    push_key(window_, SDL_SCANCODE_Z, false);
    const Settings disk = settings_on_disk(opt_.data);
    const bool written = disk.controls.bind[static_cast<size_t>(shot)].keys == std::vector<std::string>{"K"};
    st_->log->rebind_drives_port = written && st_->new_key_presses && !st_->old_key_presses;
    st_->log->rebind_note = std::string("the first start bound Shot to K on the Controls page; settings.toml ") +
                            (written ? "holds K" : "does NOT hold K") + "; in play K " +
                            (st_->new_key_presses ? "pressed" : "did NOT press") + " the game's shot input and Z " +
                            (st_->old_key_presses ? "STILL pressed it" : "no longer did");
    return true;
  });
  S_.push_back(wait(4));

  // rapid-fire-rate: Rapid shot (Left Shift) held for 120 frames at 20 a second: 40 presses of the shot input.
  S_.push_back([this] {
    st_->rapid_frames = 0;
    st_->rapid_presses = st_->rapid_down = 0;
    st_->rapid_last = false;
    push_key(window_, SDL_SCANCODE_LSHIFT, true);
    return true;
  });
  S_.push_back([this] { return st_->rapid_frames >= 120; });
  S_.push_back([=, this] {
    push_key(window_, SDL_SCANCODE_LSHIFT, false);
    const int rate = settings_.controls.bind[static_cast<size_t>(rapid)].rate;
    const int want = rate * 120 / kRapidFrameRate;
    const bool ok = rate == 20 && st_->rapid_presses == want && st_->rapid_down > 120 / 4 && st_->rapid_down < 120 * 3 / 4;
    step("rapid-fire-rate", ok, "",
         "Rapid shot (Left Shift) held for 120 frames at " + std::to_string(rate) + " a second: the game's shot input " +
             "was pressed " + std::to_string(st_->rapid_presses) + " times (want " + std::to_string(want) + "), down in " +
             std::to_string(st_->rapid_down) + " of the 120 frames");
    st_->rapid_frames = -1;
    return true;
  });
  S_.push_back(wait(4));

  // fast-forward: held (Insert), the board runs three frames a loop (the self-test's loop runs one) and plays no
  // sound; let go, one again. A stage runs before its loop's frames.
  S_.push_back([this] {
    st_->ff_from = machine_->frame();
    st_->ff_loops = 0;
    st_->ff_sound = 0;
    push_key(window_, SDL_SCANCODE_INSERT, true);
    return true;
  });
  S_.push_back([this] {
    st_->ff_sound = std::max(st_->ff_sound, audio_.queued());
    return ++st_->ff_loops >= 20;
  });
  S_.push_back([this] {
    st_->ff_ran = machine_->frame() - st_->ff_from;
    st_->ff_back = machine_->frame();
    push_key(window_, SDL_SCANCODE_INSERT, false);
    return true;
  });
  S_.push_back([=, this] {
    const uint64_t want = static_cast<uint64_t>(kFastForward) * static_cast<uint64_t>(st_->ff_loops + 1);
    const uint64_t after = machine_->frame() - st_->ff_back;
    const bool ok = st_->ff_ran == want && st_->ff_sound == 0 && after == 1;
    step("fast-forward", ok, "",
         "Insert held for " + std::to_string(st_->ff_loops + 1) + " loops: the board ran " +
             std::to_string(st_->ff_ran) + " frames (want " + std::to_string(want) + "), " +
             std::to_string(st_->ff_sound) + " sound samples queued; let go, " + std::to_string(after) +
             " frame in the next loop");
    return true;
  });
  S_.push_back(wait(4));

  // pad-hotplug: a second pad plugged in during play becomes player 2's; Controls > System > Swap the players' pads
  // makes it player 1's and the first player 2's, and again back; pulled out, it pauses the game.
  S_.push_back([this] {
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    desc.axis_mask = (1u << SDL_GAMEPAD_AXIS_COUNT) - 1;
    desc.button_mask = (1u << SDL_GAMEPAD_BUTTON_COUNT) - 1;
    desc.name = "Rose Garden second pad";
    desc.vendor_id = 0x1209;  // another pad than the first, to SDL's GUID as well as by name
    desc.product_id = 0x5247;
    st_->pad2_id = SDL_AttachVirtualJoystick(&desc);
    return true;
  });
  S_.push_back(wait(6));
  S_.push_back([this] {
    st_->pad2_player = input_.player_of_pad(st_->pad2_id);
    st_->pad2_note = note_;
    st_->probe_ok.clear();
    return true;
  });

  // pad-inputs: with two pads in, each pad input pressed alone presses its own bit on the board's ports (C, D for
  // player 1, L for player 2; low when pressed) and no other: player 1's pad moves and fires player 1, player 2's
  // player 2.
  struct Probe {
    const char *what;
    bool second;  // on the second pad (player 2's)
    bool axis;
    int code, value;
    int port;  // 0 C, 1 D, 2 L
    uint8_t bit;
  };
  static const Probe kProbes[] = {
      {"pad 1 D-pad Up", false, false, SDL_GAMEPAD_BUTTON_DPAD_UP, 1, 1, 0x01},
      {"pad 1 D-pad Down", false, false, SDL_GAMEPAD_BUTTON_DPAD_DOWN, 1, 1, 0x02},
      {"pad 1 L stick left", false, true, SDL_GAMEPAD_AXIS_LEFTX, -32767, 1, 0x04},
      {"pad 1 L stick right", false, true, SDL_GAMEPAD_AXIS_LEFTX, 32767, 1, 0x08},
      {"pad 1 A", false, false, SDL_GAMEPAD_BUTTON_SOUTH, 1, 1, 0x10},
      {"pad 1 B", false, false, SDL_GAMEPAD_BUTTON_EAST, 1, 1, 0x20},
      {"pad 1 X", false, false, SDL_GAMEPAD_BUTTON_WEST, 1, 1, 0x40},
      {"pad 1 Y", false, false, SDL_GAMEPAD_BUTTON_NORTH, 1, 1, 0x80},
      {"pad 1 Start", false, false, SDL_GAMEPAD_BUTTON_START, 1, 0, 0x10},
      {"pad 1 RB (rapid shot)", false, false, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, 1, 1, 0x10},
      {"pad 2 A", true, false, SDL_GAMEPAD_BUTTON_SOUTH, 1, 2, 0x10},
      {"pad 2 D-pad Right", true, false, SDL_GAMEPAD_BUTTON_DPAD_RIGHT, 1, 2, 0x08},
      {"pad 2 L stick up", true, true, SDL_GAMEPAD_AXIS_LEFTY, -32767, 2, 0x01},
      {"pad 2 Start", true, false, SDL_GAMEPAD_BUTTON_START, 1, 0, 0x20},
  };
  auto probe_set = [this](const Probe &p, bool on) {
    SDL_Joystick *j = p.second ? SDL_GetJoystickFromID(st_->pad2_id) : st_->pad;
    if (!j) return;
    if (p.axis)
      SDL_SetJoystickVirtualAxis(j, p.code, static_cast<Sint16>(on ? p.value : 0));
    else
      SDL_SetJoystickVirtualButton(j, p.code, on);
  };
  for (const Probe &p : kProbes) {
    S_.push_back([this, &p, probe_set] {
      st_->probe_ok.push_back(false);
      st_->probe_before = machine_->input_ports();
      probe_set(p, true);
      return true;
    });
    // Up to 8 frames for the ports to show it (rapid fire lets go for part of each period).
    S_.push_back([this, &p, probe_set] {
      std::array<uint8_t, 3> want = st_->probe_before;
      const size_t port = static_cast<size_t>(p.port);
      want[port] = static_cast<uint8_t>(want[port] & ~p.bit);
      const bool idle = (st_->probe_before[port] & p.bit) != 0;
      const bool seen = idle && machine_->input_ports() == want;
      // Player 1's Start is the game's once it is let go (held, it opens the pause menu).
      if (!p.second && p.code == SDL_GAMEPAD_BUTTON_START && st_->stage_frames == 3) probe_set(p, false);
      if (!seen && st_->stage_frames < 8) return false;
      st_->probe_ok.back() = seen;
      probe_set(p, false);
      return true;
    });
    S_.push_back(wait(4));
  }
  S_.push_back([=, this] {
    std::string failed;
    int good = 0;
    for (size_t k = 0; k < st_->probe_ok.size(); ++k) {
      if (st_->probe_ok[k])
        ++good;
      else
        failed += std::string(failed.empty() ? "" : ", ") + kProbes[k].what;
    }
    const int all = static_cast<int>(std::size(kProbes));
    const bool ok = st_->pad2_player == 1 && good == all && static_cast<int>(st_->probe_ok.size()) == all;
    step("pad-inputs", ok, "",
         std::to_string(good) + " of " + std::to_string(all) +
             " pad inputs, each pressed alone in play with two pads in, pressed their own bit on the board's ports "
             "and no other (player 1's pad on ports C and D, player 2's on C and L)" +
             (failed.empty() ? "" : "; FAILED: " + failed));
    return true;
  });

  add_hold_start_steps();  // selftest_before_rom.cpp

  // Swap, then swap back, from the pause menu's Controls > System.
  press(SDL_SCANCODE_ESCAPE);
  select_entry(5);
  press(SDL_SCANCODE_RETURN);
  S_.push_back([this] {  // to System, from whichever of the page's tabs was open last
    if (ui_->controls_tab() == 2) return true;
    if (st_->stage_frames % 4 == 0) {
      push_key(window_, SDL_SCANCODE_E, true);
      push_key(window_, SDL_SCANCODE_E, false);
    }
    return false;
  });
  S_.push_back(wait(4));
  select_entry(kSystems + 2);  // Swap the players' pads
  press(SDL_SCANCODE_RETURN);
  S_.push_back([this] {
    const Settings disk = settings_on_disk(opt_.data);
    st_->swapped = input_.player_of_pad(st_->pad2_id) == 0 && input_.player_of_pad(st_->pad_id) == 1;
    st_->swap_written = !disk.controls.pad_guid[0].empty() && disk.controls.pad_guid[0] == input_.pad_guid(0) &&
                        disk.controls.pad_guid[1] == input_.pad_guid(1) && disk.controls.pad_guid[0] != disk.controls.pad_guid[1];
    return true;
  });
  press(SDL_SCANCODE_RETURN);
  S_.push_back([this] {
    const Settings disk = settings_on_disk(opt_.data);
    st_->swapped_back = input_.player_of_pad(st_->pad2_id) == 1 && input_.player_of_pad(st_->pad_id) == 0 &&
                        disk.controls.pad_guid[0] == input_.pad_guid(0);
    return true;
  });
  press(SDL_SCANCODE_ESCAPE);  // the pause menu
  S_.push_back(key(SDL_SCANCODE_ESCAPE));  // the game
  S_.push_back([this] { return mode_ == Mode::kGame; });
  S_.push_back(wait(3));
  S_.push_back([this] {
    if (st_->pad2_id) SDL_DetachVirtualJoystick(st_->pad2_id);
    return true;
  });
  S_.push_back(wait(6));
  S_.push_back([=, this] {
    const SDL_JoystickID gone = st_->pad2_id;
    st_->pad2_id = 0;
    const bool joined = st_->pad2_player == 1 && st_->pad2_note.find("Player 2") != std::string::npos;
    const bool paused = mode_ == Mode::kMenu && ui_->page() == Page::kPause && !input_.pad(1) &&
                        input_.player_of_pad(gone) < 0 && input_.player_of_pad(st_->pad_id) == 0;
    step("pad-hotplug", gone && joined && st_->swapped && st_->swap_written && st_->swapped_back && paused, "",
         std::string(gone ? "a second virtual pad was plugged in during play" : "NO second pad could be made") +
             (joined ? ": player 2's (\"" + st_->pad2_note + "\")" : ": NOT player 2's") + "; Swap the players' pads " +
             (st_->swapped ? "made it player 1's" : "did NOT swap them") +
             (st_->swap_written ? " (settings.toml keeps each pad's place)" : " (NOT written to settings.toml)") + " and " +
             (st_->swapped_back ? "back" : "NOT back") + "; pulled out in play, " +
             (paused ? "the game paused, player 1 keeps the first pad (\"" + note_ + "\")" : "the game did NOT pause"));
    return true;
  });
}

void App::add_free_play_steps() {
  auto &S_ = st_->script;
  auto wait = [this](uint64_t n) { return [this, n] { return st_->stage_frames >= n; }; };
  auto press = [&](SDL_Scancode sc) {
    S_.push_back([this, sc] {
      push_key(window_, sc, true);
      push_key(window_, sc, false);
      return true;
    });
    S_.push_back(wait(4));
  };
  auto select_entry = [&](int want) {
    S_.push_back([this, want] {
      const int at = ui_->selection(ui_->page());
      if (at == want) return true;
      if (st_->stage_frames % 3 == 0) {
        push_key(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, true);
        push_key(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, false);
      }
      return false;
    });
    S_.push_back(wait(3));
  };
  // Title > Controls > System > Free-play coin on Start.
  press(SDL_SCANCODE_ESCAPE);  // the title menu
  select_entry(4);
  press(SDL_SCANCODE_RETURN);
  press(SDL_SCANCODE_E);
  press(SDL_SCANCODE_E);
  select_entry(kSystems + 1);  // the row after the system's bindings and Hold Start
  press(SDL_SCANCODE_RETURN);
  S_.push_back(wait(kSettle));
  S_.push_back([this] {
    std::string note;
    st_->ctl_shot = ui_->page() == Page::kControls && ui_->controls_tab() == 2 && shoot("controls-system.png", note);
    return true;
  });
  press(SDL_SCANCODE_ESCAPE);
  // Play once the board takes a coin, then Start alone (key 1), and the ship chosen with fire as the coin-start
  // scenario does.
  S_.push_back([this] { return machine_ && game_ && machine_->frame() >= game_->coin_ready_frame + 10; });
  select_entry(0);
  press(SDL_SCANCODE_RETURN);
  S_.push_back([this] { return mode_ == Mode::kGame; });
  S_.push_back([this] {
    st_->free_start_frame = machine_->frame() + 1;
    push_key(window_, SDL_SCANCODE_1, true);
    return true;
  });
  S_.push_back(wait(6));
  S_.push_back([this] {
    push_key(window_, SDL_SCANCODE_1, false);
    return true;
  });
  S_.push_back([this] {
    // Fire 170 and 270 frames after Start, then held; the stage's name looked for every 15 frames.
    const uint64_t since = machine_->frame() - st_->free_start_frame;
    if (st_->pad) {
      SDL_SetJoystickVirtualButton(st_->pad, SDL_GAMEPAD_BUTTON_SOUTH,
                                   (since >= 170 && since < 176) || (since >= 270 && since < 276) || since >= 370);
    }
    if (since % 15 == 0 && since >= 300) {
      st_->free_hud = read_hud(machine_->work_ram(), "PORTTOWN");
      st_->free_reached = st_->free_hud.found;
    }
    if (!st_->free_reached && since < 1200) return false;
    if (st_->pad) SDL_SetJoystickVirtualButton(st_->pad, SDL_GAMEPAD_BUTTON_SOUTH, false);
    return true;
  });
  S_.push_back([this] {
    const Settings disk = settings_on_disk(opt_.data);
    const uint64_t coin_at = st_->free_first_coin - st_->free_start_frame;
    const uint64_t start_at = st_->free_first_start - st_->free_start_frame;
    const bool sequence = st_->free_coin_frames > 0 && st_->free_start_frames > 0 && st_->free_first_coin != 0 &&
                          st_->free_first_start > st_->free_first_coin;
    // The stage's texts: its name and the 1P score (the credit line can read otherwise from a saved EEPROM:
    // findings.md).
    const bool ok = disk.controls.free_play && settings_.controls.free_play && sequence && st_->free_reached &&
                    st_->free_hud.score1 >= 0 && st_->ctl_shot;
    st_->log->steps.push_back(
        {"free-play-start", ok, "controls-system.png",
         std::string("free play turned on under Controls > System (settings.toml ") +
             (disk.controls.free_play ? "holds it" : "does NOT hold it") + "); only Start was pressed: the board saw " +
             (sequence ? "a coin for " + std::to_string(st_->free_coin_frames) + " frames from frame +" +
                             std::to_string(coin_at) + ", then Start for " + std::to_string(st_->free_start_frames) +
                             " frames from +" + std::to_string(start_at)
                       : "NO coin and Start from the program") +
             "; " +
             (st_->free_reached ? "the credit began: stage 1's name PORTTOWN on screen, 1P score " +
                                      std::to_string(st_->free_hud.score1) + " (text: " +
                                      st_->free_hud.around.substr(0, 56) + ")"
                                : "the stage was NOT reached") +
             (st_->ctl_shot ? "" : "; NO picture of the System page")});
    return true;
  });
}

namespace {

std::string hex32(uint32_t v) {
  char b[16];
  std::snprintf(b, sizeof b, "%08x", v);
  return b;
}

// Pixels of an upright picture that are not black.
size_t lit_pixels(const std::vector<uint32_t> &px) {
  return static_cast<size_t>(std::count_if(px.begin(), px.end(), [](uint32_t p) { return (p & 0xffffff) != 0; }));
}

}  // namespace

void App::add_states_steps() {
  auto &S_ = st_->script;
  auto step = [this](const std::string &name, bool ok, const std::string &shot, const std::string &note) {
    st_->log->steps.push_back({name, ok, shot, note});
  };
  auto wait = [this](uint64_t n) { return [this, n] { return st_->stage_frames >= n; }; };
  auto key = [this](SDL_Scancode sc) {
    return [this, sc] {
      push_key(window_, sc, true);
      push_key(window_, sc, false);
      return true;
    };
  };
  auto press = [&](SDL_Scancode sc) {
    S_.push_back(key(sc));
    S_.push_back(wait(4));
  };
  auto select_entry = [&](int want) {
    S_.push_back([this, want] {
      const int at = ui_->selection(ui_->page());
      if (at == want) return true;
      if (st_->stage_frames % 3 == 0) {
        push_key(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, true);
        push_key(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, false);
      }
      return false;
    });
    S_.push_back(wait(3));
  };
  // A slot on the States page, by Left and Right.
  auto select_slot = [&](int want) {
    S_.push_back([this, want] {
      const int at = ui_->selection(Page::kStates);
      if (ui_->page() != Page::kStates || at == want) return true;
      if (st_->stage_frames % 3 == 0) {
        push_key(window_, at > want ? SDL_SCANCODE_LEFT : SDL_SCANCODE_RIGHT, true);
        push_key(window_, at > want ? SDL_SCANCODE_LEFT : SDL_SCANCODE_RIGHT, false);
      }
      return false;
    });
    S_.push_back(wait(3));
  };
  static constexpr uint64_t kWindow = 300;
  // The RAM and the picture kWindow frames after the save, the first time (0) and after the load (1).
  auto note_window = [this](int run) {
    return [this, run] {
      const uint64_t at = st_->state_saved_at + kWindow;
      if (mode_ == Mode::kGame && machine_->frame() < at && st_->stage_frames < 3000) return false;
      st_->state_noted[run] = machine_->frame() == at;
      st_->state_ram[run] = machine_->ram_crc();
      st_->state_pic[run] = machine_->picture_crc();
      return true;
    };
  };

  // state-exact: fire held by the program through both runs (the same inputs whatever the pads do); slot 1 saved
  // from the pause menu, the board run 300 frames, then slot 1 loaded and the same 300 frames run again.
  S_.push_back([this] {
    input_.press(ibara::Button::p1_b1, true);
    return true;
  });
  select_entry(1);  // Save state
  press(SDL_SCANCODE_RETURN);
  S_.push_back(wait(kSettle));
  S_.push_back([this] {
    std::string note;
    st_->state_page_shot = ui_->page() == Page::kStates && ui_->states_saving() && shoot("state-save-page.png", note);
    return true;
  });
  select_slot(0);
  S_.push_back(key(SDL_SCANCODE_RETURN));
  S_.push_back([this] { return mode_ == Mode::kGame || st_->stage_frames > 30; });
  S_.push_back([this] {
    // The frame the slot says it was saved at (play has gone on a loop since).
    st_->state_saved_at = mode_ == Mode::kGame && slot_heads_[0].used ? slot_heads_[0].frame : 0;
    st_->state_hud = read_hud(machine_->work_ram(), "PORTTOWN");
    st_->log->casual_before_load = rec_.casual;
    return true;
  });
  S_.push_back(note_window(0));
  S_.push_back([this] {
    // As if scores had been written since the save: a word the game leaves unused set on the board, and saved to
    // saves/. The state's older EEPROM must not be written over it after the load.
    Eeprom e = machine_->eeprom();
    for (size_t i = e.size(); i-- > 0;)
      if (e[i] == 0xffff) {
        e[i] = 0x5a5a;
        machine_->set_eeprom(e);
        save_eeprom_now();
        st_->eeprom_since = e;
        break;
      }
    return true;
  });
  press(SDL_SCANCODE_ESCAPE);  // the pause menu
  S_.push_back(wait(16));
  select_entry(2);  // Load state
  press(SDL_SCANCODE_RETURN);
  S_.push_back(wait(kSettle));
  S_.push_back([=, this] {
    // state-slots: the Load page shows slot 1 with the picture saved; the file holds the same picture and frame. The
    // write, finished long since, was collected by the loop: the page is not still saving.
    std::error_code ec;
    const std::filesystem::path file = state_file(opt_.data, game_id(), 0);
    const StateHead disk = read_state_head(file);
    const StateHead &shown = slot_heads_[0];
    const size_t lit = lit_pixels(disk.picture);
    const bool collected = !save_job_.valid() && !ui_state().saving;
    const bool page = ui_->page() == Page::kStates && !ui_->states_saving() && ui_->selection(Page::kStates) == 0 &&
                      collected;
    const bool thumb = slot_tex_[0] != nullptr && disk.used && disk.picture == shown.picture && lit > 5000;
    const bool same = disk.problem.empty() && disk.frame == st_->state_saved_at && disk.game == game_id() &&
                      disk.stage == "PORTTOWN" && !disk.saved.empty();
    std::string note = std::string(page ? "Load state opened the slots, slot 1 selected, the write done"
                                        : collected ? "NOT on the Load page" : "the page STILL SAYS SAVING") +
                       "; slot 1 " + (disk.used ? "holds a state" : "is EMPTY") + " (" +
                       std::to_string(std::filesystem::file_size(file, ec)) + " bytes on disk, the machine's " +
                       std::to_string(st_->state_bytes) + " uncompressed) from frame " + std::to_string(disk.frame) +
                       " in " + (disk.stage.empty() ? "NO stage" : disk.stage) + ", saved " + disk.saved +
                       "; its thumbnail " + (thumb ? "is the picture saved (" + std::to_string(lit) + " lit pixels)"
                                                   : "is MISSING or differs") +
                       (disk.problem.empty() ? "" : "; trouble: " + disk.problem) +
                       (st_->state_error.empty() ? "" : "; error: " + st_->state_error) +
                       (st_->state_page_shot ? "" : "; NO picture of the Save page");
    const bool wrote = shoot("state-slots.png", note);
    step("state-slots", page && thumb && same && st_->state_error.empty() && st_->state_page_shot && wrote,
         "state-slots.png", note);
    return true;
  });
  select_slot(0);
  S_.push_back(key(SDL_SCANCODE_RETURN));
  S_.push_back([this] {
    // Loaded at the end of the last loop (which let go of the program's buttons): fire held again before a frame.
    input_.press(ibara::Button::p1_b1, true);
    st_->state_loaded_at = mode_ == Mode::kGame ? machine_->frame() : 0;
    st_->log->casual_after_load = rec_.casual;
    return true;
  });
  S_.push_back(note_window(1));
  S_.push_back([=, this] {
    SelfTest &t = *st_;
    const bool loaded = t.state_loaded_at != 0 && t.state_loaded_at == t.state_saved_at;
    const bool equal = t.state_ram[0] == t.state_ram[1] && t.state_pic[0] == t.state_pic[1];
    // The scores kept since the save are still in saves/, though the board went back to the state's EEPROM.
    const std::optional<Eeprom> disk = startup_eeprom();
    const bool kept = t.eeprom_since && disk && *disk == *t.eeprom_since && machine_->eeprom() != *t.eeprom_since;
    const bool ok = t.state_saved_at > 0 && t.state_hud.found && loaded && t.state_noted[0] && t.state_noted[1] &&
                    equal && kept && t.state_error.empty();
    std::string note = "saved at frame " + std::to_string(t.state_saved_at) + " in " +
                       (t.state_hud.found ? t.state_hud.stage : std::string("NO stage")) + ", fire held; frame " +
                       std::to_string(t.state_saved_at + kWindow) + ": RAM " + hex32(t.state_ram[0]) + " picture " +
                       hex32(t.state_pic[0]) + (t.state_noted[0] ? "" : " (NOT at that frame)") + "; loaded back " +
                       (loaded ? "to the same frame" : "to frame " + std::to_string(t.state_loaded_at)) +
                       ", 300 frames later: RAM " + hex32(t.state_ram[1]) + " picture " + hex32(t.state_pic[1]) +
                       (t.state_noted[1] ? "" : " (NOT at that frame)") + (equal ? ": the same" : ": DIFFERENT") +
                       (kept ? "; saves/eeprom.nv still holds what was written after the save (the board's older "
                               "EEPROM from the state was not written over it)"
                             : "; saves/eeprom.nv did NOT keep what was written after the save") +
                       (t.state_error.empty() ? "" : "; error: " + t.state_error);
    step("state-exact", ok, "", note);
    // The casual mark the loaded credit shows over play, for casual-flag (the second start).
    std::string shot_note;
    const bool wrote = mode_ == Mode::kGame && shoot("casual-mark.png", shot_note);
    st_->log->casual_note = std::string(wrote ? "the loaded credit's play shows its mark (casual-mark.png)"
                                              : "NO picture of the play after the load") +
                            shot_note;
    input_.press(ibara::Button::p1_b1, false);
    return true;
  });
  press(SDL_SCANCODE_ESCAPE);  // the pause menu again, now saying the credit is casual
  S_.push_back(wait(kSettle));
  S_.push_back([this] {
    std::string note;
    shoot("pause-casual.png", note);  // for a person to look at
    return true;
  });
}

void App::add_replay_steps() {
  auto &S_ = st_->script;
  auto step = [this](const std::string &name, bool ok, const std::string &shot, const std::string &note) {
    st_->log->steps.push_back({name, ok, shot, note});
  };
  auto wait = [this](uint64_t n) { return [this, n] { return st_->stage_frames >= n; }; };
  auto press = [&](SDL_Scancode sc) {
    S_.push_back([this, sc] {
      push_key(window_, sc, true);
      push_key(window_, sc, false);
      return true;
    });
    S_.push_back(wait(4));
  };
  auto select_entry = [&](int want) {
    S_.push_back([this, want] {
      const int at = ui_->selection(ui_->page());
      if (at == want) return true;
      if (st_->stage_frames % 3 == 0) {
        push_key(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, true);
        push_key(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, false);
      }
      return false;
    });
    S_.push_back(wait(3));
  };

  // replays-page: Replays on the title lists the first start's credit, with its last picture.
  select_entry(2);  // Replays
  press(SDL_SCANCODE_RETURN);
  S_.push_back([this] {
    st_->replay_index = -1;
    for (size_t i = 0; i < replays_.size(); ++i)
      if (!st_->log->first_replay.empty() && replays_[i].file == st_->log->first_replay)
        st_->replay_index = static_cast<int>(i);
    return true;
  });
  S_.push_back([this] {
    const int want = st_->replay_index, at = ui_->selection(Page::kReplays);
    if (want < 0 || at == want || ui_->page() != Page::kReplays) return true;
    if (st_->stage_frames % 3 == 0) {
      push_key(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, true);
      push_key(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, false);
    }
    return false;
  });
  S_.push_back(wait(kSettle));
  S_.push_back([=, this] {
    const int i = st_->replay_index;
    const ReplayEntry *e = i >= 0 ? &replays_[static_cast<size_t>(i)] : nullptr;
    const bool page = ui_->page() == Page::kReplays;
    const bool listed = e && e->problem.empty() && e->head.credit && e->head.frames > kPlayShotFrame &&
                        e->head.stage == "PORTTOWN" && e->head.casual;
    const bool picture = replay_tex_ != nullptr && replay_tex_for_ == i;
    std::string note = std::string(page ? "Replays on the title menu" : "NOT on the Replays page") + " lists " +
                       std::to_string(replays_.size()) + " replay(s); the first start's credit " +
                       (e ? "is there: " + std::to_string(e->head.frames) + " frames (" + shown_length(e->head.seconds()) +
                                "), " + (e->head.stage.empty() ? "NO stage" : e->head.stage) + ", score " +
                                std::to_string(e->head.score) + (e->head.casual ? ", marked casual" : ", NOT casual") +
                                (e->problem.empty() ? "" : ", trouble: " + e->problem)
                          : "is NOT there (" + path_to_utf8(st_->log->first_replay) + ")") +
                       "; its last picture " + (picture ? "is shown" : "is NOT shown") +
                       (st_->log->replays_empty_shown ? "; before it, the first start showed the page empty"
                                                      : "; the first start did NOT show the page empty");
    // In English for the gate's picture, in Japanese (as this start is set) beside it.
    const std::string keep = language();
    set_language("en");
    const bool wrote = shoot("replays-page.png", note);
    set_language("ja");
    std::string ja_note;
    shoot("replays-page-japanese.png", ja_note);
    set_language(keep);
    step("replays-page", page && listed && picture && st_->log->replays_empty_shown && wrote, "replays-page.png", note);
    return true;
  });
  // replay-exact: Enter plays it on a board of its own, fast-forwarded (Insert held) to the end.
  S_.push_back([this] {
    push_key(window_, SDL_SCANCODE_RETURN, true);
    push_key(window_, SDL_SCANCODE_RETURN, false);
    return true;
  });
  S_.push_back([this] { return (mode_ == Mode::kGame && player_) || st_->stage_frames > 30; });
  S_.push_back([this] {
    push_key(window_, SDL_SCANCODE_INSERT, true);
    return true;
  });
  S_.push_back([this] {
    // 30 loops with fast-forward held: three of the board's frames a loop.
    if (st_->stage_frames == 0) st_->replay_ff_from = machine_->frame();
    st_->replay_fast_seen = st_->replay_fast_seen || fast_;
    if (st_->stage_frames < 30 && player_ && !replay_done_) return false;
    st_->replay_ff_ran = machine_->frame() - st_->replay_ff_from;
    return true;
  });
  S_.push_back([this] {
    // A picture of it playing once the stage is on screen.
    if (player_ && !replay_done_ && machine_->frame() < kPlayShotFrame) return false;
    std::string note;
    st_->replay_play_shot = mode_ == Mode::kGame && shoot("replay-playing.png", note);
    push_key(window_, SDL_SCANCODE_INSERT, false);
    return true;
  });
  // Escape pauses the replay (its own pause menu); Resume, and fast-forward again to the end.
  press(SDL_SCANCODE_ESCAPE);
  S_.push_back([this] {
    st_->paused_frame = machine_->frame();
    return true;
  });
  S_.push_back(wait(kSettle));
  S_.push_back([this] {
    std::string note;
    st_->replay_paused = ui_->page() == Page::kPause && machine_->frame() == st_->paused_frame &&
                         ui_->selection(Page::kPause) == 0 && shoot("replay-pause.png", note);
    return true;
  });
  press(SDL_SCANCODE_RETURN);
  S_.push_back([this] {
    push_key(window_, SDL_SCANCODE_INSERT, true);
    return true;
  });
  S_.push_back([this] { return replay_done_ || !player_; });
  S_.push_back(wait(kSettle));
  S_.push_back([=, this] {
    push_key(window_, SDL_SCANCODE_INSERT, false);
    Replay file;
    const std::string err = st_->log->first_replay.empty() ? "no replay" : load_replay(st_->log->first_replay, file);
    const bool ended = replay_done_ && ui_->page() == Page::kReplayEnd;
    const bool same = err.empty() && st_->replay_end_frame == file.frames && st_->replay_end_ram == file.end_ram &&
                      st_->replay_end_picture == file.end_picture;
    const bool fast = st_->replay_fast_seen && st_->replay_ff_ran == 90;
    std::string note = std::string(ended ? "the replay played to its end" : "the replay did NOT end") + " at frame " +
                       std::to_string(st_->replay_end_frame) + " of " + std::to_string(file.frames) + ": RAM " +
                       hex32(st_->replay_end_ram) + " picture " + hex32(st_->replay_end_picture) + ", the first start's run ended with " +
                       hex32(file.end_ram) + " " + hex32(file.end_picture) + (same ? " (the same)" : " (DIFFERENT)") +
                       "; it holds " + std::to_string(file.inputs.size()) + " inputs and a state load; Insert ran " +
                       std::to_string(st_->replay_ff_ran) + " frames in 30 loops (want 90)" +
                       (replay_exact_ ? "; the end page says it matched" : "; the end page says it DIFFERS") +
                       (err.empty() ? "" : "; " + err) + (st_->replay_play_shot ? "" : "; NO picture of it playing") +
                       (st_->replay_paused ? "; Escape paused it on its own menu and Resume went on"
                                           : "; Escape did NOT pause it");
    const bool wrote = shoot("replay-end.png", note);
    step("replay-exact", ended && same && replay_exact_ && fast && st_->replay_play_shot && st_->replay_paused && wrote,
         "replay-end.png", note);
    return true;
  });
  select_entry(1);  // Back to replays
  press(SDL_SCANCODE_RETURN);
  S_.push_back(wait(kSettle));
  S_.push_back([this] { return !player_ || st_->stage_frames > 10; });
  press(SDL_SCANCODE_ESCAPE);  // the title menu
  S_.push_back(wait(10));
}

void App::add_speed_steps() {
  auto &S_ = st_->script;
  auto step = [this](const std::string &name, bool ok, const std::string &shot, const std::string &note) {
    st_->log->steps.push_back({name, ok, shot, note});
  };
  auto wait = [this](uint64_t n) { return [this, n] { return st_->stage_frames >= n; }; };
  auto press = [&](SDL_Scancode sc) {
    S_.push_back([this, sc] {
      push_key(window_, sc, true);
      push_key(window_, sc, false);
      return true;
    });
    S_.push_back(wait(4));
  };
  // Frames run over `loops` loops, into `out`.
  auto count_frames = [&](int loops, uint64_t SelfTest::*out) {
    S_.push_back([this, loops, out] {
      if (st_->stage_frames == 0) st_->speed_from = machine_->frame();
      if (st_->stage_frames < static_cast<uint64_t>(loops)) return false;
      (*st_).*out = machine_->frame() - st_->speed_from;
      return true;
    });
  };

  // casual-flag: the first start's credit was marked casual by its state load (and the mark shown, the replay it
  // left marked); the credit after Quit to menu, and this start's fresh credit, are plain.
  S_.push_back([=, this] {
    const SelftestLog &log = *st_->log;
    const bool fresh = mode_ == Mode::kGame && rec_.credit && !rec_.casual;
    const bool ok = !log.casual_before_load && log.casual_after_load && log.casual_replay_marked &&
                    !log.casual_after_quit && fresh && log.casual_note.find("NO picture") == std::string::npos;
    step("casual-flag", ok, "casual-mark.png",
         std::string("the first start's credit was ") + (log.casual_before_load ? "ALREADY casual" : "plain") +
             " before its state load, " + (log.casual_after_load ? "casual" : "NOT casual") + " after it; " +
             log.casual_note + "; its replay " + (log.casual_replay_marked ? "is marked casual" : "is NOT marked casual") +
             "; after Quit to menu the next credit " + (log.casual_after_quit ? "WAS STILL casual" : "was plain") +
             "; this start's fresh credit " + (fresh ? "is plain" : "is NOT plain (or none began)"));
    st_->casual_before_slow = rec_.casual;
    return true;
  });
  // slow-motion: Delete halves the board's rate (a frame every other loop here) and marks the credit casual; again,
  // the rate is back.
  press(SDL_SCANCODE_DELETE);
  S_.push_back([this] {
    st_->slow_on = slow_;
    st_->casual_after_slow = rec_.casual;
    return true;
  });
  count_frames(40, &SelfTest::slow_ran);
  S_.push_back([this] {
    std::string note;
    st_->slow_shot = slow_ && shoot("slow-motion.png", note);
    return true;
  });
  press(SDL_SCANCODE_DELETE);
  S_.push_back([this] {
    st_->slow_off = !slow_;
    return true;
  });
  count_frames(20, &SelfTest::normal_ran);
  S_.push_back([=, this] {
    const SelfTest &t = *st_;
    const bool ok = t.slow_on && t.slow_ran == 20 && t.slow_off && t.normal_ran == 20 && !t.casual_before_slow &&
                    t.casual_after_slow && t.slow_shot;
    step("slow-motion", ok, "slow-motion.png",
         std::string("Delete ") + (t.slow_on ? "turned slow motion on" : "did NOT turn slow motion on") + ": " +
             std::to_string(t.slow_ran) + " frames in 40 loops (want 20); the credit " +
             (t.casual_after_slow && !t.casual_before_slow ? "became casual" : "did NOT become casual") +
             "; Delete again " + (t.slow_off ? "turned it off" : "did NOT turn it off") + ": " +
             std::to_string(t.normal_ran) + " frames in 20 loops (want 20)" + (t.slow_shot ? "" : "; NO picture"));
    // The credit made plain again, as a fresh one is, so that frame advance's own marking is seen.
    rec_.casual = false;
    return true;
  });
  // frame-advance: End stops the board; each press after runs one frame; Delete carries on in slow motion, and
  // Delete again at the board's rate.
  press(SDL_SCANCODE_END);
  S_.push_back([this] {
    st_->step_on = stepping_;
    st_->casual_after_step = rec_.casual;
    return true;
  });
  count_frames(20, &SelfTest::step_still);
  S_.push_back([this] {
    st_->speed_from = machine_->frame();
    return true;
  });
  press(SDL_SCANCODE_END);
  press(SDL_SCANCODE_END);
  press(SDL_SCANCODE_END);
  S_.push_back([this] {
    st_->step_ran = machine_->frame() - st_->speed_from;
    std::string note;
    st_->step_shot = stepping_ && shoot("frame-advance.png", note);
    return true;
  });
  // From the pause menu: End runs one frame and keeps the board stopped.
  press(SDL_SCANCODE_ESCAPE);
  S_.push_back(wait(10));
  S_.push_back([this] {
    st_->speed_from = mode_ == Mode::kMenu && ui_->page() == Page::kPause ? machine_->frame() : 0;
    return true;
  });
  press(SDL_SCANCODE_END);
  S_.push_back([this] {
    st_->step_from_pause = st_->speed_from && mode_ == Mode::kGame && stepping_ && machine_->frame() == st_->speed_from + 1;
    return true;
  });
  press(SDL_SCANCODE_DELETE);  // slow motion, from frame advance
  press(SDL_SCANCODE_DELETE);  // and the board's rate
  count_frames(20, &SelfTest::normal_ran);
  S_.push_back([=, this] {
    const SelfTest &t = *st_;
    const bool resumed = !stepping_ && !slow_ && t.normal_ran == 20;
    const bool ok = t.step_on && t.step_still == 0 && t.step_ran == 3 && t.casual_after_step && t.step_from_pause &&
                    resumed && t.step_shot;
    step("frame-advance", ok, "frame-advance.png",
         std::string("End ") + (t.step_on ? "stopped the board" : "did NOT stop the board") + ": " +
             std::to_string(t.step_still) + " frames in 20 loops (want 0); three presses ran " +
             std::to_string(t.step_ran) + " frames (want 3); the credit " +
             (t.casual_after_step ? "became casual" : "did NOT become casual") + "; on the pause menu End " +
             (t.step_from_pause ? "ran one frame and kept the board stopped" : "did NOT run exactly one frame") +
             "; Delete twice " +
             (resumed ? "brought back the board's rate (20 frames in 20 loops)"
                      : "did NOT bring back the board's rate (" + std::to_string(t.normal_ran) + " frames in 20 loops)") +
             (t.step_shot ? "" : "; NO picture"));
    return true;
  });
}

void App::add_launcher_steps() {
  auto &S_ = st_->script;
  auto step = [this](const std::string &name, bool ok, const std::string &shot, const std::string &note) {
    st_->log->steps.push_back({name, ok, shot, note});
  };
  auto wait = [this](uint64_t n) { return [this, n] { return st_->stage_frames >= n; }; };
  auto press = [&](SDL_Scancode sc) {
    S_.push_back([this, sc] {
      push_key(window_, sc, true);
      push_key(window_, sc, false);
      return true;
    });
    S_.push_back(wait(4));
  };
  auto select_entry = [&](int want) {
    S_.push_back([this, want] {
      const int at = ui_->selection(ui_->page());
      if (at == want) return true;
      if (st_->stage_frames % 3 == 0) {
        push_key(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, true);
        push_key(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, false);
      }
      return false;
    });
    S_.push_back(wait(3));
  };
  // Real time from here (the loop sleeps in the idle tests, so loops are not a clock).
  auto mark = [this] {
    return [this] {
      st_->wait_t0 = SDL_GetTicksNS();
      return true;
    };
  };
  auto until = [this](std::function<bool()> done, double seconds) {
    return [this, done, seconds] {
      return done() || SDL_GetTicksNS() - st_->wait_t0 > static_cast<uint64_t>(seconds * 1e9);
    };
  };
  auto read_bytes = [](const std::filesystem::path &p) {
    std::ifstream in(p, std::ios::binary);
    return std::vector<char>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  };
  auto eeprom_bytes = [](const Eeprom &e) {
    std::vector<char> b;
    for (const uint16_t w : e) {
      b.push_back(static_cast<char>(w & 0xff));
      b.push_back(static_cast<char>(w >> 8));
    }
    return b;
  };
  // The idle loop is on (as for a player) and nothing is left to settle: no input's redraws, nothing easing.
  auto settled = [this] {
    return SDL_GetTicksNS() > redraw_until_ns_ + 300'000'000ull && !ui_->animating(ui_now());
  };

  // idle-redraw: the title menu, the board at rest where it takes a coin. Over three seconds with nothing pressed the
  // program draws next to nothing and the loop sleeps; a key press draws again at once.
  S_.push_back([this] {
    return ui_->page() == Page::kTitle && machine_ && machine_->frame() >= boot_hold_frame();
  });
  if (const char *m = SDL_getenv("ROSEGARDEN_MEASURE_IDLE"); m && *m) {
    // The CPU the menu takes over ten idle seconds: the loop as it was (every loop drawn, the board running behind
    // the menu, paced to a 60 Hz display), then as it is (findings.md).
    S_.push_back([this] {
      legacy_loop_ = true;
      st_->idle_test = true;
      st_->cpu0 = process_cpu_seconds();
      st_->idle_draws0 = draws_;
      st_->wait_t0 = SDL_GetTicksNS();
      return true;
    });
    S_.push_back([this] { return SDL_GetTicksNS() - st_->wait_t0 >= 10'000'000'000ull; });
    S_.push_back([this] {
      st_->cpu_before = process_cpu_seconds() - st_->cpu0;
      st_->cpu_draws_before = draws_ - st_->idle_draws0;
      legacy_loop_ = false;
      return true;
    });
    S_.push_back(settled);
    S_.push_back([this] {
      st_->cpu0 = process_cpu_seconds();
      st_->idle_draws0 = draws_;
      st_->wait_t0 = SDL_GetTicksNS();
      return true;
    });
    S_.push_back([this] { return SDL_GetTicksNS() - st_->wait_t0 >= 10'000'000'000ull; });
    S_.push_back([this] {
      st_->cpu_after = process_cpu_seconds() - st_->cpu0;
      st_->cpu_draws_after = draws_ - st_->idle_draws0;
      char b[256];
      std::snprintf(b, sizeof b,
                    "title menu, 10 idle seconds: before %.2f s CPU, %llu frames drawn; after %.2f s CPU, %llu frames "
                    "drawn",
                    st_->cpu_before, static_cast<unsigned long long>(st_->cpu_draws_before), st_->cpu_after,
                    static_cast<unsigned long long>(st_->cpu_draws_after));
      st_->cpu_note = b;
      std::ofstream(st_->out / "idle-cpu.txt") << b << "\n";
      return true;
    });
  }
  S_.push_back([this] {
    st_->idle_test = true;
    return true;
  });
  S_.push_back(settled);
  S_.push_back([this] {
    st_->idle_draws0 = draws_;
    st_->idle_frame0 = machine_->frame();
    st_->idle_loops0 = ui_frames_;
    st_->idle_t0 = SDL_GetTicksNS();
    return true;
  });
  S_.push_back([this] { return SDL_GetTicksNS() - st_->idle_t0 >= 3'000'000'000ull; });
  S_.push_back([this] {
    st_->idle_draws = draws_ - st_->idle_draws0;
    st_->idle_frames = machine_->frame() - st_->idle_frame0;
    st_->idle_loops = ui_frames_ - st_->idle_loops0;
    st_->idle_sel0 = ui_->selection(Page::kTitle);
    st_->idle_draws0 = draws_;
    st_->idle_t0 = SDL_GetTicksNS();
    push_key(window_, SDL_SCANCODE_DOWN, true);
    push_key(window_, SDL_SCANCODE_DOWN, false);
    return true;
  });
  S_.push_back([this] { return SDL_GetTicksNS() - st_->idle_t0 >= 300'000'000ull; });
  S_.push_back([=, this] {
    const uint64_t after = draws_ - st_->idle_draws0;
    const int n = ui_->entries(Page::kTitle);
    const bool moved = n > 0 && ui_->selection(Page::kTitle) == (st_->idle_sel0 + 1) % n;
    const bool ok = ui_->page() == Page::kTitle && st_->idle_draws <= 5 && st_->idle_frames == 0 &&
                    st_->idle_loops <= 30 && moved && after >= 5;
    std::string note = std::string(ui_->page() == Page::kTitle ? "the title menu" : "NOT the title menu") +
                       ", three idle seconds: " + std::to_string(st_->idle_draws) + " frames drawn (at most 5), " +
                       std::to_string(st_->idle_loops) + " loops (at most 30: the loop sleeps), the board ran " +
                       std::to_string(st_->idle_frames) + " frames (held at frame " +
                       std::to_string(machine_->frame()) + "); then Down " +
                       (moved ? "moved the selection" : "did NOT move the selection") + " and " +
                       std::to_string(after) + " frames were drawn in the next 0.3 s" +
                       (st_->cpu_note.empty() ? "" : "; " + st_->cpu_note);
    step("idle-redraw", ok, "", note);
    st_->idle_test = false;
    push_key(window_, SDL_SCANCODE_UP, true);
    push_key(window_, SDL_SCANCODE_UP, false);
    return true;
  });
  S_.push_back(wait(kSettle));

  // language-files: the title menu in English and in Japanese, each from its file in lang/; a language file a person
  // adds is read, and a string it lacks is said in English.
  S_.push_back([=, this] {
    std::string note;
    const bool both = ui_->page() == Page::kTitle && title_both_languages("language-files.png", note);
    std::error_code ec;
    const std::filesystem::path planted = opt_.data / "selftest-lang";
    std::filesystem::remove_all(planted, ec);
    std::filesystem::create_directories(planted, ec);
    {
      std::ofstream f(planted / "xx.toml", std::ios::binary);
      f << "# a language a person added, with one string\nlanguage_name = \"Planted\"\nplay = \"Planted play\"\n";
    }
    const char *base = SDL_GetBasePath();
    const std::filesystem::path shipped = path_from_utf8(base ? base : "") / "lang";
    const std::string err = load_languages({shipped, planted});
    size_t en_keys = 0, ja_keys = 0;
    bool listed = false;
    for (const LanguageInfo &l : languages()) {
      if (l.code == "en") en_keys = l.keys;
      if (l.code == "ja") ja_keys = l.keys;
      if (l.code == "xx" && l.name == "Planted") listed = true;
    }
    set_language("xx");
    const std::string play = tr(S::kPlay), quit = tr(S::kQuit), quit_en = tr_en(S::kQuit),
                      quit_ja = tr_from("ja", S::kQuit);
    const bool from_file = play == "Planted play";
    const bool falls_back = quit == quit_en && !quit_en.empty() && quit_en != key_of(S::kQuit) && quit_ja != quit_en;
    load_languages({shipped, opt_.data / "lang"});
    set_language(settings_.language);
    std::filesystem::remove_all(planted, ec);
    const size_t all = static_cast<size_t>(S::kCount);
    const bool ok = both && en_keys >= all && ja_keys >= all && listed && from_file && falls_back && err.empty();
    note += "; lang/en.toml has " + std::to_string(en_keys) + " strings, lang/ja.toml " + std::to_string(ja_keys) +
            " (the program shows " + std::to_string(all) + "); a planted xx.toml " +
            (listed ? "was listed as Planted" : "was NOT listed") + ", its Play reads \"" + play + "\", its missing Quit " +
            (falls_back ? "falls back to English \"" + quit + "\"" : "reads \"" + quit + "\" (NOT English)") +
            (err.empty() ? "" : "; trouble: " + err);
    step("language-files", ok, "language-files.png", note);
    return true;
  });
  S_.push_back(wait(4));

  // update-dialog: the release check's answer (planted: the self-test asks nothing of the network) names a newer
  // version, offered in a dialog over the menu.
  const std::string newer = R"({"url": "x", "tag_name": "v99.0.0", "name": "Rose Garden 99", "draft": false})";
  S_.push_back([=, this] {
    update_answer(newer, false);
    return true;
  });
  S_.push_back(mark());
  S_.push_back(until([this] { return ui_->page() == Page::kUpdate; }, 5));
  S_.push_back(wait(kSettle));
  S_.push_back([=, this] {
    const UiState s = ui_state();
    const bool ok = ui_->page() == Page::kUpdate && s.update.version == "99.0.0" &&
                    s.update.current == program_version() && ui_->entries(Page::kUpdate) == 3 && !update_.running();
    std::string note = std::string(ui_->page() == Page::kUpdate ? "a planted release v99.0.0 opened the update dialog"
                                                                : "NO update dialog for a planted v99.0.0") +
                       " over the title, against this program's " + program_version() +
                       "; it offers Open release page, Later and Skip this version; no request was made" +
                       (update_.running() ? " (one IS under way)" : "");
    const bool wrote = shoot("update-dialog.png", note);
    step("update-dialog", ok && wrote, "update-dialog.png", note);
    return true;
  });
  select_entry(2);  // Skip this version
  press(SDL_SCANCODE_RETURN);
  S_.push_back(wait(6));
  // update-skipped: the same answer again offers nothing; a newer one still is offered.
  S_.push_back([=, this] {
    st_->upd_skipped_disk = settings_on_disk(opt_.data).skipped_version;
    update_answer(newer, false);
    return true;
  });
  S_.push_back(wait(20));
  // The newer release carries a file for each system, as the release workflow attaches them, each with its .sha256.
  static const std::vector<std::string> kFiles = {
      "RoseGarden-99.1.0-windows-x64.zip",     "RoseGarden-99.1.0-windows-x64.zip.sha256",
      "RoseGarden-99.1.0-linux-x86_64.tar.gz", "RoseGarden-99.1.0-linux-x86_64.tar.gz.sha256",
      "RoseGarden-99.1.0-linux-x86_64.AppImage", "RoseGarden-99.1.0-linux-x86_64.AppImage.sha256",
      "RoseGarden-99.1.0-macos-arm64.zip",     "RoseGarden-99.1.0-macos-arm64.zip.sha256",
      "RoseGarden-99.1.0-macos-x64.zip",       "RoseGarden-99.1.0-macos-x64.zip.sha256"};
  S_.push_back([this] {
    st_->upd_not_offered = ui_->page() == Page::kTitle && !offer_;
    std::string assets;
    for (const std::string &f : kFiles)
      assets += (assets.empty() ? "" : ", ") + std::string(R"({"name": ")") + f + R"(", "size": 1})";
    update_answer(R"({"tag_name": "v99.1.0", "assets": [)" + assets + "]}", false);
    return true;
  });
  S_.push_back(wait(20));
  S_.push_back([=, this] {
    const bool newer_offered = ui_->page() == Page::kUpdate && offered_ && offered_->version == "99.1.0";
    const bool ok = st_->upd_skipped_disk == "99.0.0" && st_->upd_not_offered && newer_offered;
    step("update-skipped", ok, "",
         std::string("Skip this version wrote skipped_version = \"") + st_->upd_skipped_disk +
             "\" to settings.toml; v99.0.0 answered again " +
             (st_->upd_not_offered ? "was not offered" : "WAS OFFERED AGAIN") + "; v99.1.0 " +
             (newer_offered ? "was offered" : "was NOT offered"));
    return true;
  });
  // update-file-for-system: the offer names the release's file for this system, and the dialog says it; the choice
  // itself for each system, from the same files and from releases that lack some.
  S_.push_back(wait(kSettle));
  S_.push_back([=, this] {
    InkLog &ink = ink_log();
    ink.boxes.clear();
    ink.regions.clear();
    ink.on = true;
    render();
    ink.on = false;
    const std::vector<InkBox> boxes = std::move(ink.boxes);
    ink.boxes.clear();
    present();
    const ReleaseSystem sys = this_release_system();
    const char *sys_name = sys == ReleaseSystem::kWindows        ? "Windows"
                           : sys == ReleaseSystem::kLinuxTarball  ? "Linux, not started from an AppImage"
                           : sys == ReleaseSystem::kLinuxAppImage ? "Linux, started from an AppImage"
                           : sys == ReleaseSystem::kMacArm64      ? "macOS on Apple Silicon"
                                                                  : "macOS on an Intel Mac";
    const std::string want = sys == ReleaseSystem::kWindows         ? kFiles[0]
                             : sys == ReleaseSystem::kLinuxTarball  ? kFiles[2]
                             : sys == ReleaseSystem::kLinuxAppImage ? kFiles[4]
                             : sys == ReleaseSystem::kMacArm64      ? kFiles[6]
                                                                    : kFiles[8];
    const std::string got = offered_ ? offered_->file : "";
    // The line in this system's words: "this PC" on Windows and Linux, "this Mac" on a Mac.
    const std::string line = format(tr(on_this_system(S::kUpdateFile, S::kUpdateFileMac)), {want});
    bool said = false;
    for (const InkBox &b : boxes)
      said = said || (b.text.find(line) != std::string::npos && b.region == "the dialog");
    // A Mac's own words in every language file, whatever system this is: the download for "this Mac", not a PC, and
    // its keys for a window (Option+Return, fn+F11), not Alt+Enter.
    std::vector<std::string> mac_words;
    for (const char *code : {"en", "ja"}) {
      const char *file = tr_from(code, S::kUpdateFileMac), *keys = tr_from(code, S::kWindowModeNoteMac);
      const std::string f = file ? file : "", k = keys ? keys : "";
      if (f.find("Mac") == std::string::npos || f.find("PC") != std::string::npos || f.find("{1}") == std::string::npos)
        mac_words.push_back(std::string(code) + ".toml's " + key_of(S::kUpdateFileMac) + " is \"" + f + "\"");
      if (k.find("Option+Return") == std::string::npos || k.find("fn+F11") == std::string::npos ||
          k.find("Alt") != std::string::npos)
        mac_words.push_back(std::string(code) + ".toml's " + key_of(S::kWindowModeNoteMac) + " is \"" + k + "\"");
    }
    // Every system's choice: from all ten files, from a release with the Windows zip alone, with one Linux file
    // missing, with the Linux files alone, with one Mac zip or none, with the Mac zips alone, and with nothing for any
    // system.
    const std::vector<std::string> windows_only = {kFiles[0], kFiles[1]}, tar_only = {kFiles[0], kFiles[2], kFiles[3]};
    const std::vector<std::string> appimage_only = {kFiles[0], kFiles[4]}, linux_only = {kFiles[2], kFiles[4]};
    const std::vector<std::string> none = {"RoseGarden-99.1.0-source.tar.gz"};
    const std::vector<std::string> no_mac(kFiles.begin(), kFiles.begin() + 6), mac_only = {kFiles[6], kFiles[8]};
    const std::vector<std::string> arm64_only = {kFiles[0], kFiles[6], kFiles[7]}, x64_only = {kFiles[2], kFiles[8]};
    struct Case {
      const char *what;
      const std::vector<std::string> *names;
      ReleaseSystem sys;
      std::string want;
    };
    const Case cases[] = {
        {"Windows, every file", &kFiles, ReleaseSystem::kWindows, kFiles[0]},
        {"Linux tarball, every file", &kFiles, ReleaseSystem::kLinuxTarball, kFiles[2]},
        {"Linux AppImage, every file", &kFiles, ReleaseSystem::kLinuxAppImage, kFiles[4]},
        {"Linux tarball, the Windows zip alone", &windows_only, ReleaseSystem::kLinuxTarball, ""},
        {"Linux AppImage, the Windows zip alone", &windows_only, ReleaseSystem::kLinuxAppImage, ""},
        {"Linux AppImage, no AppImage", &tar_only, ReleaseSystem::kLinuxAppImage, kFiles[2]},
        {"Linux tarball, no tarball", &appimage_only, ReleaseSystem::kLinuxTarball, kFiles[4]},
        {"Windows, the Linux files alone", &linux_only, ReleaseSystem::kWindows, ""},
        {"macOS on Apple Silicon, every file", &kFiles, ReleaseSystem::kMacArm64, kFiles[6]},
        {"macOS on an Intel Mac, every file", &kFiles, ReleaseSystem::kMacX64, kFiles[8]},
        {"macOS on Apple Silicon, no arm64 zip (Rosetta 2 runs the Intel one)", &x64_only, ReleaseSystem::kMacArm64,
         kFiles[8]},
        {"macOS on an Intel Mac, the arm64 zip alone", &arm64_only, ReleaseSystem::kMacX64, ""},
        {"macOS on Apple Silicon, no Mac file", &no_mac, ReleaseSystem::kMacArm64, ""},
        {"macOS on an Intel Mac, no Mac file", &no_mac, ReleaseSystem::kMacX64, ""},
        {"Windows, the Mac zips alone", &mac_only, ReleaseSystem::kWindows, ""},
        {"Linux tarball, the Mac zips alone", &mac_only, ReleaseSystem::kLinuxTarball, ""},
        {"Linux tarball, a source archive alone", &none, ReleaseSystem::kLinuxTarball, ""},
    };
    std::vector<std::string> wrong;
    for (const Case &c : cases)
      if (const std::string f = release_file_for(*c.names, c.sys); f != c.want)
        wrong.push_back(std::string(c.what) + ": \"" + f + "\", not \"" + c.want + "\"");
    const bool ok = ui_->page() == Page::kUpdate && !want.empty() && got == want && said && wrong.empty() &&
                    mac_words.empty();
    std::string note = std::string("on ") + sys_name + ", the offer of v99.1.0 (with a Windows zip, a Linux tarball, " +
                       "a Linux AppImage and the two Mac zips, each with its .sha256) names " +
                       (got.empty() ? "NO FILE" : got) + (got == want ? "" : " (NOT " + want + ")") +
                       "; the dialog " + (said ? "says \"" + line + "\"" : "does NOT say \"" + line + "\"") + "; " +
                       (mac_words.empty() ? std::string("in English and Japanese a Mac is told \"this Mac\" and its "
                                                        "keys, Option+Return or fn+F11")
                                          : "a Mac's words are WRONG: " + [&] {
                                              std::string w;
                                              for (const std::string &s : mac_words) w += (w.empty() ? "" : "; ") + s;
                                              return w;
                                            }()) +
                       "; " +
                       std::to_string(std::size(cases) - wrong.size()) + " of " + std::to_string(std::size(cases)) +
                       " choices right (on Linux the other Linux file when one is missing, never the Windows zip; " +
                       "on a Mac the zip for its processor, the Intel one on Apple Silicon when there is no other; " +
                       "nothing for a system with no file)" + (wrong.empty() ? "" : ": WRONG: " + [&] {
                         std::string w;
                         for (const std::string &s : wrong) w += (w.empty() ? "" : "; ") + s;
                         return w;
                       }());
    const bool wrote = shoot("update-file-for-system.png", note);
    step("update-file-for-system", ok && wrote, "update-file-for-system.png", note);
    return true;
  });
  select_entry(1);  // Later
  press(SDL_SCANCODE_RETURN);
  S_.push_back(wait(kSettle));

  // game-data-panel: Escape to the game select, Tab on Ibara's card opens its panel; Check ROM set reads the set
  // again and finds every file right.
  press(SDL_SCANCODE_ESCAPE);
  S_.push_back(wait(kSettle));
  press(SDL_SCANCODE_TAB);
  S_.push_back(wait(6));
  select_entry(0);  // Check ROM set
  S_.push_back([this] {
    st_->check_done = false;
    return true;
  });
  press(SDL_SCANCODE_RETURN);
  S_.push_back(mark());
  S_.push_back(until([this] { return st_->check_done; }, 60));
  S_.push_back(wait(kSettle));
  S_.push_back([=, this] {
    const GameDataView v = game_data_view();
    const bool all_match = v.files.size() == std::size(game_->files) &&
                           std::all_of(v.files.begin(), v.files.end(), [](const auto &f) { return f.second.empty(); });
    const bool ok = ui_->page() == Page::kGameData && v.has_set && v.in_use && v.set_path == shown_path(*opt_.game) &&
                    !v.size.empty() && !v.scores.empty() && st_->check_done && v.checked && v.check_ok && all_match;
    std::string note = std::string(ui_->page() == Page::kGameData ? "Tab on the card opened the game data panel"
                                                                  : "NO game data panel") +
                       ": the set at " + v.set_path + " (" + v.size + "), " +
                       (v.scores.empty() ? "NO saved scores" : v.scores) + "; Check ROM set " +
                       (!st_->check_done ? "did NOT finish"
                        : v.check_ok      ? "found the " + std::to_string(v.files.size()) + " files right"
                                          : "found trouble");
    const bool wrote = shoot("game-data-panel.png", note);
    step("game-data-panel", ok && wrote, "game-data-panel.png", note);
    return true;
  });
  // For idle-redraw: the pad's d-pad held down on the panel, the idle loop on. Its repeats come with no event, yet
  // each is drawn: past the 1.3 s a press keeps drawing for, the picture still follows the selection.
  S_.push_back([this] {
    st_->idle_test = true;
    st_->hold_t0 = SDL_GetTicksNS();
    st_->hold_moves = 0;
    st_->hold_last_sel = ui_->selection(Page::kGameData);
    if (st_->pad) SDL_SetJoystickVirtualButton(st_->pad, SDL_GAMEPAD_BUTTON_DPAD_DOWN, true);
    return true;
  });
  auto count_moves = [this] {
    const int sel = ui_->selection(Page::kGameData);
    st_->hold_moves += sel != st_->hold_last_sel;
    st_->hold_last_sel = sel;
  };
  S_.push_back([=, this] {
    count_moves();
    if (SDL_GetTicksNS() - st_->hold_t0 < 1'700'000'000ull) return false;
    st_->hold_draws_a = draws_;
    st_->hold_moves_a = st_->hold_moves;
    return true;
  });
  S_.push_back([=, this] {
    count_moves();
    if (SDL_GetTicksNS() - st_->hold_t0 < 2'500'000'000ull) return false;
    st_->hold_draws_b = draws_;
    st_->hold_moves_b = st_->hold_moves;
    if (st_->pad) SDL_SetJoystickVirtualButton(st_->pad, SDL_GAMEPAD_BUTTON_DPAD_DOWN, false);
    st_->idle_test = false;
    return true;
  });
  S_.push_back(wait(kSettle));
  S_.push_back([this] {
    const uint64_t drawn = st_->hold_draws_b - st_->hold_draws_a;
    const int moved = st_->hold_moves_b - st_->hold_moves_a;
    const bool ok = st_->pad && moved >= 3 && drawn >= 5;
    for (SelftestLog::Step &s : st_->log->steps)
      if (s.name == "idle-redraw") {
        s.ok = s.ok && ok;
        s.note += "; the d-pad held down on the game data panel, from 1.7 s to 2.5 s after the press: the selection moved " +
                  std::to_string(moved) + " times (at least 3) and " + std::to_string(drawn) +
                  " frames were drawn (at least 5)" + (st_->pad ? "" : "; NO virtual pad");
      }
    return true;
  });
  // game-data-check-bad: Change location to a copy of the set with one byte of u24 changed: refused, the file named
  // in the per-file result, the game left on its set.
  S_.push_back([this] {
    const std::filesystem::path bad = opt_.data / "selftest-bad-set";
    std::error_code ec;
    std::filesystem::remove_all(bad, ec);
    std::filesystem::create_directories(bad, ec);
    RomSetResult good = read_rom_set(*opt_.game);
    bool made = good.problems.empty() && good.game;
    for (size_t i = 0; made && i < std::size(good.game->files); ++i) {
      std::vector<uint8_t> &d = good.files.data[i];
      if (std::string_view(good.game->files[i].name) == "u24" && d.size() > 0x1234) d[0x1234] ^= 0x01;
      std::ofstream out(bad / good.game->files[i].name, std::ios::binary);
      out.write(reinterpret_cast<const char *>(d.data()), static_cast<std::streamsize>(d.size()));
      made = static_cast<bool>(out);
    }
    if (made) st_->planted_pick = bad;
    st_->set_before = settings_.rom_set[game_->id];
    st_->check_done = false;
    return true;
  });
  select_entry(1);  // Change location
  press(SDL_SCANCODE_RETURN);
  S_.push_back(mark());
  S_.push_back(until([this] { return st_->check_done; }, 60));
  S_.push_back(wait(kSettle));
  S_.push_back([=, this] {
    const GameDataView v = game_data_view();
    std::string named, others;
    for (const auto &[file, what] : v.files) {
      if (file == "u24") named = what;
      else if (!what.empty()) others += file + " ";
    }
    const bool kept = settings_.rom_set[game_->id] == st_->set_before && machine_ && v.in_use;
    const bool ok = ui_->page() == Page::kGameData && st_->check_done && v.checked && !v.check_ok &&
                    !v.verdict.empty() && !named.empty() && others.empty() && kept;
    std::string note = std::string(st_->check_done ? "the set with u24 changed was checked" : "the check did NOT finish") +
                       ": " + (v.check_ok ? "PASSED" : v.verdict) + "; u24: " + (named.empty() ? "NOT NAMED" : named) +
                       (others.empty() ? "; the other files match" : "; also named: " + others) + "; the game " +
                       (kept ? "stays on its set" : "did NOT stay on its set");
    const bool wrote = shoot("game-data-check-bad.png", note);
    step("game-data-check-bad", ok && wrote, "game-data-check-bad.png", note);
    std::error_code ec;
    std::filesystem::remove_all(opt_.data / "selftest-bad-set", ec);
    return true;
  });

  // mame-import-roundtrip: Export writes the board's EEPROM as MAME keeps it (nvram/ibara/eeprom); Import reads it
  // back, asking first as scores are kept, and keeps the replaced file beside as a backup; the game's EEPROM is the
  // same bytes. A file of the wrong size is refused with a message.
  S_.push_back([this] {
    st_->mame_dir = opt_.data / "selftest-mame";
    std::error_code ec;
    std::filesystem::remove_all(st_->mame_dir, ec);
    std::filesystem::create_directories(st_->mame_dir / "nvram" / "ibara", ec);
    st_->planted_pick = st_->mame_dir / "nvram" / "ibara";
    return true;
  });
  select_entry(4);  // Export MAME scores
  press(SDL_SCANCODE_RETURN);
  S_.push_back(wait(6));
  S_.push_back([=, this] {
    st_->mame_exported = read_bytes(st_->mame_dir / "nvram" / "ibara" / "eeprom");
    st_->mame_nv_before = read_bytes(eeprom_path(opt_.data, game_->id));
    st_->mame_export_same = st_->mame_exported.size() == 512 && machine_ &&
                            st_->mame_exported == eeprom_bytes(machine_->eeprom()) &&
                            st_->mame_exported == st_->mame_nv_before;
    st_->mame_frame_before = machine_ ? machine_->frame() : 0;
    st_->planted_pick = st_->mame_dir;  // the folder above nvram/: the file is found inside
    return true;
  });
  select_entry(3);  // Import MAME scores
  press(SDL_SCANCODE_RETURN);
  S_.push_back(wait(kSettle));
  S_.push_back([this] {
    st_->mame_asked = ui_->asking() == 2 && ui_->page() == Page::kGameData;
    std::string note;
    shoot("mame-import-ask.png", note);
    return true;
  });
  select_entry(1);  // Replace
  press(SDL_SCANCODE_RETURN);
  S_.push_back(wait(6));
  S_.push_back([=, this] {
    std::error_code ec;
    std::filesystem::path backup;
    for (const auto &f : std::filesystem::directory_iterator(eeprom_path(opt_.data, game_->id).parent_path(), ec))
      if (f.path().filename().string().starts_with("eeprom.nv.") && f.path().extension() == ".bak") backup = f.path();
    const std::vector<char> nv = read_bytes(eeprom_path(opt_.data, game_->id));
    const bool backed_up = !backup.empty() && read_bytes(backup) == st_->mame_nv_before;
    const bool restarted = machine_ && machine_->frame() < st_->mame_frame_before;
    const bool same = machine_ && eeprom_bytes(machine_->eeprom()) == st_->mame_exported && nv == st_->mame_exported;
    // Then a file of the wrong size.
    std::ofstream(st_->mame_dir / "eeprom", std::ios::binary) << std::string(1000, '\x5a');
    st_->planted_pick = st_->mame_dir / "eeprom";
    st_->log->steps.push_back({"mame-import-roundtrip", st_->mame_export_same && st_->mame_asked && backed_up &&
                                                            restarted && same,
                               "", ""});
    std::string &note = st_->log->steps.back().note;
    note = std::string(st_->mame_export_same ? "Export wrote nvram/ibara/eeprom, the board's 512 bytes"
                                             : "Export did NOT write the board's 512 bytes") +
           "; Import " + (st_->mame_asked ? "asked before replacing the kept scores" : "did NOT ask first") + ", " +
           (backed_up ? "kept the replaced file as " + path_to_utf8(backup.filename()) : "kept NO backup") +
           ", the board " + (restarted ? "started again from it" : "did NOT start again") + "; the game's EEPROM " +
           (same ? "is the exported bytes" : "DIFFERS from the exported bytes");
    return true;
  });
  select_entry(3);  // Import MAME scores
  press(SDL_SCANCODE_RETURN);
  S_.push_back(wait(kSettle));
  S_.push_back([=, this] {
    const GameDataView v = game_data_view();
    const bool refused = v.message_bad && v.message.find("512") != std::string::npos && !ui_->asking() &&
                         read_bytes(eeprom_path(opt_.data, game_->id)) == st_->mame_exported;
    std::string note;
    const bool wrote = shoot("mame-import-refused.png", note);
    SelftestLog::Step *s = nullptr;
    for (SelftestLog::Step &x : st_->log->steps)
      if (x.name == "mame-import-roundtrip") s = &x;
    if (s) {
      s->ok = s->ok && refused && wrote;
      s->shot = "mame-import-refused.png";
      s->note += std::string("; a 1,000-byte file ") + (refused ? "was refused: " + v.message : "was NOT refused") + note;
    }
    std::error_code ec;
    std::filesystem::remove_all(st_->mame_dir, ec);
    return true;
  });
  press(SDL_SCANCODE_ESCAPE);  // the game select
  S_.push_back(wait(kSettle));
}

// Each credit's replay is also written to OUT as replay-<group>-<n>.toml, numbered in the order of the group's credits:
// the same group on two systems must record the same file but for its `recorded` line (findings.md, "The self-test on
// a Mac"). Inputs and the EEPROM the board started with, nothing of the ROM set.
void App::selftest_keep_replay(const Replay &r) {
  static int kept = 0;
  const char *group = SDL_getenv("ROSEGARDEN_SELFTEST_GROUP");
  const std::string name = std::string("replay-") + (group && *group ? group : "all") + "-" + std::to_string(++kept) + ".toml";
  std::ofstream out(st_->out / name, std::ios::binary);
  out << replay_text(r, false);
}

void App::selftest_tick() {
  SelfTest &t = *st_;
  if (opt_.selftest_phase == kGadgetSelftestPhase) gadget_tick();
  if (opt_.selftest_phase == kPlayGadgetSelftestPhase) play_gadget_tick();
  ach_tick();   // the achievements' starts' presses (ach_selftest.cpp)
  drop_tick();  // the drop order's pictures, in its credits (drop_selftest.cpp)
  if (machine_ && mode_ == Mode::kGame && opt_.selftest_phase == 1) {
    // The game's inputs, by the machine's frame (the next frame to run is frame() + 1).
    const uint64_t frame = machine_->frame() + 1;
    auto key = [&](uint64_t at, uint64_t hold, SDL_Scancode sc) {
      if (frame == at) push_key(window_, sc, true);
      if (frame == at + hold) push_key(window_, sc, false);
    };
    key(kCoinFrame, 6, SDL_SCANCODE_5);   // coin 1
    key(kStartFrame, 6, SDL_SCANCODE_1);  // start 1
    auto fire = [&](uint64_t at, uint64_t hold) {
      if (!t.pad) return;
      if (frame == at) SDL_SetJoystickVirtualButton(t.pad, SDL_GAMEPAD_BUTTON_SOUTH, true);
      if (frame == at + hold) SDL_SetJoystickVirtualButton(t.pad, SDL_GAMEPAD_BUTTON_SOUTH, false);
    };
    fire(1700, 6);  // confirm the ship
    fire(1800, 6);
    fire(1900, kPlayShotFrame + 1 - 1900);  // and hold fire into the stage
  }
  // A start that does not reach its end in its limit is stopped as hung (selftest_finish reports the stage it was at).
  // The limit is on the start's own clock (its main thread's CPU, SelfTest::spent_ns): a script stuck on a stage while
  // the loop and the board run on spends it as fast as on the wall clock of an idle machine, while other work on a busy
  // machine does not. A start blocked, spending none, is stopped when it has stood still (its script on one stage, the
  // board on one frame) as long on the wall clock; and any start at three times its limit on the wall clock.
  const uint64_t now = SDL_GetTicksNS();
  const uint64_t board_frame = machine_ ? machine_->frame() : 0;
  if (t.stage != t.moved_stage || board_frame != t.moved_frame) {
    t.moved_stage = t.stage;
    t.moved_frame = board_frame;
    t.moved_ns = now;
  }
  const uint64_t limit_ns = selftest::start_share_ns(renderer_, 240);
  const bool spent = t.spent_ns() > limit_ns, still = now - t.moved_ns > limit_ns, wall = now - t.started_ns > 3 * limit_ns;
  if (spent || still || wall) {
    t.stop = spent ? SelfTest::Stop::kSpent : still ? SelfTest::Stop::kStill : SelfTest::Stop::kWall;
    t.timed_out = true;
    quit_ = true;
    return;
  }
  if (t.stage < t.script.size()) {
    if (t.script[t.stage]()) {
      ++t.stage;
      t.stage_frames = 0;
    } else {
      ++t.stage_frames;
    }
  }
}

void App::selftest_after_frame(uint64_t frame) {
  SelfTest &t = *st_;
  const std::array<uint8_t, 3> ports = machine_->input_ports();
  // free-play-start: the coin and Start the program presses for the player, as the board's PORT_C saw them (coin 1
  // is bit 2, start 1 bit 4; low when pressed).
  if (t.free_start_frame && frame >= t.free_start_frame && frame < t.free_start_frame + 120) {
    if (!(ports[0] & 0x04)) {
      if (!t.free_first_coin) t.free_first_coin = frame;
      ++t.free_coin_frames;
    }
    if (!(ports[0] & 0x10) && t.free_first_coin) {
      if (!t.free_first_start) t.free_first_start = frame;
      ++t.free_start_frames;
    }
  }
  // rapid-fire-rate: player 1's shot input (PORT_D bit 4) while the rapid button is held.
  if (t.rapid_frames >= 0 && t.rapid_frames < 120 && mode_ == Mode::kGame) {
    const bool down = !(ports[1] & 0x10);
    t.rapid_presses += down && !t.rapid_last;
    t.rapid_down += down;
    t.rapid_last = down;
    ++t.rapid_frames;
  }
  if (opt_.selftest_phase == kGadgetSelftestPhase) gadget_after_frame(frame);
  if (opt_.selftest_phase == kPlayGadgetSelftestPhase) play_gadget_after_frame(frame);
  if (opt_.selftest_phase != 1) return;
  constexpr size_t kPixels = static_cast<size_t>(ibara::Machine::kScreenWidth) * ibara::Machine::kScreenHeight;
  auto step = [&](const std::string &name, bool ok, const std::string &shot, const std::string &note) {
    t.log->steps.push_back({name, ok, shot, note});
  };

  if (frame == 1) {
    const auto &s = machine_->screen();
    t.blank_at_start = std::all_of(s.begin(), s.end(), [](uint32_t p) { return (p & 0xffffff) == 0; });
  }

  // Sound: silent until the coin (the attract sequence makes none: findings.md), then the coin's sound.
  for (const int16_t v : sound_) {
    if (frame < kCoinFrame) {
      t.loud_before_coin += v != 0;
    } else if (frame <= kSoundCheckFrame) {
      ++t.samples_after_coin;
      t.loud_after_coin += v != 0;
      t.peak_after_coin = std::max(t.peak_after_coin, std::abs(static_cast<int>(v)));
    }
  }

  if (!t.boot_shot && mode_ == Mode::kGame && frame >= kBootShotFrom && frame <= kBootShotTo) {
    t.boot_shot = true;
    const auto &s = machine_->screen();
    const size_t lit = static_cast<size_t>(std::count_if(s.begin(), s.end(), [](uint32_t p) {
      return (p & 0xffffff) != 0;
    }));
    const size_t colours = distinct_colours(s.data(), kPixels, 64);
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    const bool read = read_canvas(rgb, w, h);
    size_t shown_colours = 0;
    if (read) {
      std::set<uint32_t> seen;
      for (int y = static_cast<int>(game_rect_.y); y < static_cast<int>(game_rect_.y + game_rect_.h); y += 3)
        for (int x = static_cast<int>(game_rect_.x); x < static_cast<int>(game_rect_.x + game_rect_.w); x += 3) {
          const uint8_t *p = &rgb[(static_cast<size_t>(y) * w + x) * 3];
          seen.insert((p[0] << 16) | (p[1] << 8) | p[2]);
        }
      shown_colours = seen.size();
    }
    const bool wrote = read && write_png(t.out / "boot-picture.png", rgb, w, h);
    step("boot-picture", t.blank_at_start && lit > 1000 && colours >= 16 && shown_colours >= 16 && wrote,
         "boot-picture.png",
         std::string(t.blank_at_start ? "blank at frame 1" : "NOT blank at frame 1") + "; frame " +
             std::to_string(frame) + " has " + std::to_string(lit) + " lit pixels in " + std::to_string(colours) +
             "+ colours, " + std::to_string(shown_colours) + " colours where the game is drawn on the " +
             std::to_string(w) + "x" + std::to_string(h) + " screen" + (wrote ? "" : "; the picture could not be written"));
  }

  if (frame == kSoundCheckFrame) {
    step("sound-plays",
         audio_.ok() && !t.push_failed && t.loud_before_coin == 0 && t.loud_after_coin >= 1000 &&
             t.peak_after_coin >= 256,
         "",
         std::string(audio_.ok() ? "SDL stream open (dummy driver)" : "NO SDL audio stream") +
             (t.push_failed ? ", SDL refused samples" : "") + "; " + std::to_string(t.loud_before_coin) +
             " non-zero samples before the coin; " + std::to_string(t.loud_after_coin) + " of " +
             std::to_string(t.samples_after_coin) + " non-zero in frames 1500-1800, peak " +
             std::to_string(t.peak_after_coin));
  }

  if (frame == kPlayShotFrame) {
    // Stage 1 is Port Town: the game shows its name while the player is in the stage.
    const HudText hud = read_hud(machine_->work_ram(), "PORTTOWN");
    // Upright: the picture drawn on the screen matches the board's picture turned to stand up, and not the same
    // turned the other way.
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    const bool read = read_canvas(rgb, w, h);
    float err_up = 1e9f, err_flip = 0;
    if (read) {
      constexpr int BX = 24, BY = 32;
      const auto shown = blocks(rgb, w, static_cast<int>(game_rect_.x), static_cast<int>(game_rect_.y),
                                static_cast<int>(game_rect_.w), static_cast<int>(game_rect_.h), BX, BY);
      std::vector<uint8_t> want(static_cast<size_t>(kGameWidth) * kGameHeight * 3);
      for (size_t i = 0; i < upright_.size(); ++i) {
        want[i * 3 + 0] = static_cast<uint8_t>(upright_[i] >> 16);
        want[i * 3 + 1] = static_cast<uint8_t>(upright_[i] >> 8);
        want[i * 3 + 2] = static_cast<uint8_t>(upright_[i]);
      }
      const auto expect = blocks(want, kGameWidth, 0, 0, kGameWidth, kGameHeight, BX, BY);
      std::vector<float> turned(expect.size());
      for (size_t c = 0; c < expect.size() / 3; ++c)
        for (int k = 0; k < 3; ++k) turned[c * 3 + k] = expect[(expect.size() / 3 - 1 - c) * 3 + k];
      err_up = mean_abs_diff(shown, expect);
      err_flip = mean_abs_diff(shown, turned);
    }
    const bool upright = game_rect_.h > game_rect_.w && err_up < 6.0f && err_up * 3 < err_flip;
    const bool wrote = read && write_png(t.out / "coin-start-play.png", rgb, w, h);
    char errs[96];
    std::snprintf(errs, sizeof errs, "%.1f upright vs %.1f turned over", err_up, err_flip);
    step("coin-start-play", t.pad && hud.found && hud.score1 > 0 && hud.credit == 0 && upright && wrote,
         "coin-start-play.png",
         std::string(t.pad ? "" : "NO virtual pad; ") +
             (hud.found ? "the game shows stage 1's name PORTTOWN" : "PORTTOWN NOT on screen") + ", 1P score " +
             std::to_string(hud.score1) + ", credits " + std::to_string(hud.credit) + "; game drawn " +
             std::to_string(static_cast<int>(game_rect_.w)) + "x" + std::to_string(static_cast<int>(game_rect_.h)) +
             ", mean block difference " + errs + (wrote ? "" : "; the picture could not be written") + "; text: " +
             hud.around.substr(0, 56));
  }
}

void App::selftest_finish() {
  SelfTest &t = *st_;
  if ((t.stage < t.script.size() || t.timed_out) && opt_.selftest_phase != 0) {
    const std::string limit = std::to_string(selftest::start_limit_seconds(renderer_));
    std::string why = "the start ended early";
    if (t.timed_out && t.stop == SelfTest::Stop::kSpent)
      why = "the start was stopped after " + limit + " s of its own (its main thread's CPU)";
    else if (t.timed_out && t.stop == SelfTest::Stop::kStill)
      why = "the start was stopped, standing still for " + limit + " s";
    else if (t.timed_out)
      why = "the start was stopped after " + std::to_string(3 * selftest::start_limit_seconds(renderer_)) + " s";
    t.log->steps.push_back({"selftest-phase-" + std::to_string(opt_.selftest_phase), false, "",
                            why + " at its script's stage " + std::to_string(t.stage) + " of " +
                                std::to_string(t.script.size())});
  }
  if (!t.settings_error.empty())
    t.log->steps.push_back({"settings-written", false, "", "settings.toml could not be written: " + t.settings_error});
  // The second start plays a credit (free-play-start), so the EEPROM the third start is given is the one it saved.
  if (opt_.selftest_phase == 2) t.log->saved_at_exit = t.saved_at_exit;
  if (opt_.selftest_phase != 1) return;
  t.log->saved_at_exit = t.saved_at_exit;
  if (!t.boot_shot) t.log->steps.push_back({"boot-picture", false, "", "the game was not on screen in frames 700-1150"});
  // The pictures of the message screens below are in English.
  set_language("en");

  // bad-romset-message: the same set with one byte of u24 changed gives the message screen naming u24.
  {
    SelftestLog::Step step{"bad-romset-message", false, "", ""};
    const std::filesystem::path bad = opt_.data / "selftest-bad-set";
    std::error_code ec;
    std::filesystem::remove_all(bad, ec);
    std::filesystem::create_directories(bad, ec);
    RomSetResult good = read_rom_set(*opt_.game);
    bool made = good.problems.empty();
    for (int i = 0; i < 4 && made; ++i) {
      std::vector<uint8_t> &d = good.files.data[i];
      if (i == 3) d[0x1234] ^= 0x01;
      std::ofstream out(bad / good.game->files[i].name, std::ios::binary);
      out.write(reinterpret_cast<const char *>(d.data()), static_cast<std::streamsize>(d.size()));
      made = static_cast<bool>(out);
    }
    good = RomSetResult{};
    machine_.reset();
    const bool started = made && open_rom_set(bad);
    std::filesystem::remove_all(bad, ec);
    const std::vector<const Message::File *> faults = message_.faults();
    const bool names_it = mode_ == Mode::kMessage && message_.files.size() == 4 && faults.size() == 1 &&
                          faults[0]->spec->name == std::string("u24") && faults[0]->mark == RomMark::kBad &&
                          faults[0]->notes.size() == 1;
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    render();
    const bool read = read_canvas(rgb, w, h);
    present();
    const std::string trouble = read ? board_problems(rgb, w, h, message_, false) : "no picture";
    count_rows("the damaged set (bad-romset-message.png)", rgb, w, h, message_, false);
    t.log->rows_damaged = true;
    const bool wrote = read && write_png(t.out / "bad-romset-message.png", rgb, w, h);
    step.ok = made && !started && names_it && text_.ok() && trouble.empty() && message_fit_ && wrote;
    step.note = std::string(made ? "" : "could not make the corrupted set; ") +
                (started ? "the corrupted set STARTED the game" : "the corrupted set was refused") + "; " +
                (names_it ? "the screen marks u24 bad (" + faults[0]->notes[0] + ") and the other three OK"
                          : "the screen does NOT mark u24 alone") +
                (trouble.empty() ? "" : "; " + trouble) + (text_.ok() ? "" : "; fonts missing") +
                (wrote ? " (bad-romset-message.png)" : "; the picture could not be written");
    t.log->steps.push_back(step);
  }

  // bad-romset-many-problems: the worst screen a wrong set gives, Black Label's file names (two rows that wrap)
  // and two files of the wrong size, in a folder with a very long path: everything stays whole and above the keys.
  {
    SelftestLog::Step step{"bad-romset-many-problems", false, "", ""};
    // Longer than a screen line whatever the data folder's own path is (a short one, /data, is padded with words).
    std::string deep = "a-rom-set-kept-somewhere-deep-inside-a-folder-whose-name-is-much-longer-than-any-screen-"
                       "line-can-hold-so-the-path-must-be-shortened";
    while (path_to_utf8(opt_.data / deep / "ibarablk").size() < 200) deep += "-and-longer-still";
    const std::filesystem::path other = opt_.data / deep / "ibarablk";
    std::error_code ec;
    std::filesystem::remove_all(other.parent_path(), ec);
    std::filesystem::create_directories(other, ec);
    bool made = !ec;
    for (const char *name : {"ibarablk_u4", "ibarablk_u2", "u23", "u24"}) {
      std::ofstream out(other / name, std::ios::binary);
      const std::vector<char> bytes(1000, '\x5a');
      out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
      made = made && static_cast<bool>(out);
    }
    const bool started = made && open_rom_set(other);
    std::filesystem::remove_all(other.parent_path(), ec);
    const std::vector<const Message::File *> faults = message_.faults();
    auto notes = [&](size_t i, const char *what) {
      return i < faults.size() && faults[i]->notes.size() == 1 && faults[i]->notes[0].find(what) != std::string::npos;
    };
    const bool rows_ok = mode_ == Mode::kMessage && faults.size() == 4 && faults[0]->mark == RomMark::kMissing &&
                         notes(0, "ibarablk_u4") && faults[1]->mark == RomMark::kMissing && notes(1, "ibarablk_u2") &&
                         faults[2]->mark == RomMark::kBad && notes(2, "1,000") && faults[3]->mark == RomMark::kBad;
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    render();
    const bool fit = message_fit_;
    const bool read = read_canvas(rgb, w, h);
    present();
    const bool wrote = read && write_png(t.out / "bad-romset-many-problems.png", rgb, w, h);
    const std::string trouble = read ? board_problems(rgb, w, h, message_, false) : "no picture";
    count_rows("many problems (bad-romset-many-problems.png)", rgb, w, h, message_, false);
    t.log->rows_many = true;
    step.ok = made && !started && rows_ok && message_.context.size() > 160 && fit && trouble.empty() && wrote;
    step.note = std::string(made ? "" : "could not make the set; ") +
                (started ? "the set STARTED the game" : "the set was refused") + " with " +
                std::to_string(faults.size()) + " problems" + (rows_ok ? ", naming Black Label's files" : "") +
                "; a " + std::to_string(message_.context.size()) + "-character path; " +
                (fit ? "everything drawn whole above the keys" : "the screen does NOT fit") +
                (trouble.empty() ? "" : "; " + trouble) +
                (wrote ? " (bad-romset-many-problems.png)" : "; the picture could not be written");
    t.log->steps.push_back(step);
  }
}

int App::selftest_bad_set_exit() {
  // The set given cannot be played: picture the message screen, say so, and fail.
  SelftestLog::Step step{"rom-set", false, "", ""};
  render();
  std::vector<uint8_t> rgb;
  int w = 0, h = 0;
  if (read_canvas(rgb, w, h)) write_png(st_->out / "rom-set-message.png", rgb, w, h);
  present();
  for (const std::string &n : message_.set_notes) step.note += n + "; ";
  for (const Message::File *f : message_.faults())
    step.note += std::string(f->spec->name) + ": " + (f->mark == RomMark::kMissing ? tr(S::kMarkMissing) : tr(S::kMarkBad)) +
                 (f->notes.empty() ? "" : ", " + f->notes[0]) + "; ";
  st_->log->steps.push_back(step);
  return 2;
}

int run_selftest(const Options &options) {
  SelftestLog log;
  log.out = *options.selftest;
  std::error_code ec;
  std::filesystem::create_directories(log.out, ec);
  auto write_json = [&] {
    bool all = true;
    std::string json = "{\"steps\": [\n";
    for (size_t i = 0; i < log.steps.size(); ++i) {
      const SelftestLog::Step &s = log.steps[i];
      all = all && s.ok;
      json += "  {\"name\": " + json_text(s.name) + ", \"ok\": " + (s.ok ? "true" : "false") +
              ", \"shot\": " + (s.shot.empty() ? "null" : json_text(s.shot)) + ", \"note\": " + json_text(s.note) +
              "}" + (i + 1 < log.steps.size() ? ",\n" : "\n");
    }
    json += "]}\n";
    std::ofstream out(log.out / "selftest.json", std::ios::binary);
    out << json;
    out.close();
    return all && out;
  };
  // The exit code, from what the run would end with: a start that could not open its window, its renderer or anything
  // else it needs (App::init_sdl) ends the run non-zero and says why, so a run that tested nothing never looks well.
  auto finish = [&](int code) {
    if (log.start_error.empty()) return code;
    std::fprintf(stderr, "RoseGarden: the self-test could not start the program: %s (%zu steps reported)\n",
                 log.start_error.c_str(), log.steps.size());
    return code != 0 ? code : 3;
  };
  // Each start in a folder of its own inside --data, made fresh, so the run repeats whatever the data folder holds
  // (a saved EEPROM changes what the game does: findings.md) and never touches a player's files.
  auto fresh = [&](const char *name) {
    const std::filesystem::path d = options.data / name;
    std::filesystem::remove_all(d, ec);
    std::filesystem::create_directories(d, ec);
    return d;
  };
  auto start = [&](int phase, std::filesystem::path data, bool with_game) {
    Options o = options;
    o.selftest_phase = phase;
    o.log = &log;
    o.data = std::move(data);
    if (!with_game) o.game.reset();
    App app(std::move(o));
    return app.run();
  };

  if (!options.selftest_child.empty()) {  // one start the log's self-test made (log_selftest.cpp)
    const int code = log_selftest_child(log, options);
    return finish(write_json() && code == 0 ? 0 : 1);
  }
  if (selftest_release_child()) {  // one start, from the unpacked release (selftest_packaging.cpp)
    start(7, options.data, true);
    return finish(write_json() ? 0 : 1);
  }
  if (selftest_paths_child()) {  // one start, from another working folder (portable-paths, selftest_packaging.cpp)
    start(kPathsSelftestPhase, options.data, false);
    return finish(write_json() ? 0 : 1);
  }
  const char *only = SDL_getenv("ROSEGARDEN_SELFTEST_GROUP");
  const std::string group = only ? only : "";
  if (!options.game) {
    // With no ROM set: the start that asks for one, or the group `release`, which needs none (the CI workflow's).
    if (group == "release")
      release_selftests(log, options);
    else
      start(4, fresh("selftest-noset"), false);
    return finish(write_json() ? 0 : 1);
  }
  // The self-test in groups (app/selftest-groups.txt names each and the groups it needs before it), so the smoke gate
  // runs them side by side, each a process with an OUT of its own, all on one --data: a group makes its own folders
  // there and only reads those of the groups before it. ROSEGARDEN_SELFTEST_GROUP names the one to run; without it
  // every group runs, one after another.
  // `art`: the group `base`'s folder, where Ibara's art is cut once for every group after it (each copies it, so it is
  // not cut again). `first`: the first start's own (the group `first-starts`).
  const std::filesystem::path art = options.data / "selftest-art";
  const std::filesystem::path first = options.data / "selftest-run";
  const std::filesystem::path one_set = options.data / "selftest-one-set.txt";
  Settings guided;
  guided.first_run_done = true;
  // A data folder of its own with the art cut in `from`.
  auto with_art_from = [&](const std::filesystem::path &from, const char *name) {
    const std::filesystem::path d = fresh(name);
    std::filesystem::create_directories(game_dir(d, "ibara") / "cache", ec);
    for (const auto &f : std::filesystem::directory_iterator(game_dir(from, "ibara") / "cache", ec))
      std::filesystem::copy_file(f.path(), game_dir(d, "ibara") / "cache" / f.path().filename(), ec);
    return d;
  };
  auto with_art = [&](const char *name) { return with_art_from(art, name); };
  int failed_start = 0;
  // `base`: what the other groups read, alone: the art.
  auto base = [&] {
    fresh("selftest-art");
    save_settings(art, guided);
    failed_start = start(kArtSelftestPhase, art, true);
  };
  // `first-starts`: the program's first four starts, one after another (each reads what the one before left).
  auto first_starts = [&] {
    fresh("selftest-run");
    if (failed_start = start(1, first, true); failed_start != 0) return;
    // What title-games-entry (the group `select`) needs of this start.
    std::ofstream(one_set, std::ios::binary) << (log.one_set_games ? "1" : "0") << log.one_set_note;
    start(2, first, true);
    {
      // A data folder as the first versions left it: the EEPROM in saves/, nothing else but what this start needs to
      // skip the guide, and the art.
      const std::filesystem::path legacy = with_art_from(first, "selftest-legacy");
      std::filesystem::create_directories(legacy / "saves", ec);
      std::filesystem::copy_file(eeprom_path(first, "ibara"), legacy_eeprom_path(legacy), ec);
      save_settings(legacy, guided);
      // The first start kept its EEPROM under ibara/saves, never in saves/.
      log.first_start_per_game = std::filesystem::is_regular_file(eeprom_path(first, "ibara")) &&
                                 !std::filesystem::exists(legacy_eeprom_path(first));
      start(3, legacy, true);
    }
    // No set given, and Ibara's to choose on the screen that asks for one.
    const std::filesystem::path noset = with_art_from(first, "selftest-noset");
    log.pick_set = *options.game;
    start(4, noset, false);
    log.pick_set.clear();
  };
  // A start with a factory-fresh EEPROM (as the scenarios' runs), the guide done, the art at hand.
  auto guided_start = [&](int phase, const char *name) {
    const std::filesystem::path d = with_art(name);
    save_settings(d, guided);
    start(phase, d, true);
  };
  auto select = [&] {
    if (log.one_set_note.empty()) {
      std::ifstream in(one_set, std::ios::binary);
      const std::string t{std::istreambuf_iterator<char>(in), {}};
      log.one_set_games = !t.empty() && t[0] == '1';
      log.one_set_note = t.empty() ? "" : t.substr(1);
    }
    select_selftests(log, options, art);
  };
  // In an order that runs each after those it needs, for a run of them all in one process.
  const std::pair<const char *, std::function<void()>> groups[] = {
      {"base", base},
      {"first-starts", first_starts},
      {"gadgets", [&] { guided_start(kGadgetSelftestPhase, "selftest-gadgets"); }},
      {"play-gadgets", [&] { guided_start(kPlayGadgetSelftestPhase, "selftest-play-gadgets"); }},
      {"ach-off", [&] { ach_selftests(log, options, art, kAchOffSelftestPhase); }},
      {"ach-play", [&] { ach_selftests(log, options, art, kAchPlaySelftestPhase); }},
      {"ach-records", [&] { ach_selftests(log, options, art, kAchRecordsSelftestPhase); }},
      {"ach-p2", [&] { ach_selftests(log, options, art, kAchPlayer2SelftestPhase); }},
      {"boss", [&] { versus_selftests(log, options, art, kBossSelftestPhase); }},
      {"pace", [&] { versus_selftests(log, options, art, kPaceSelftestPhase); }},
      {"packaging", [&] { packaging_selftests(log, options, art); }},
      {"release", [&] { release_selftests(log, options); }},
      {"blk", [&] { blk_selftests(log, options, art); }},
      {"pink", [&] { pink_selftests(log, options, art); }},
      {"rank-gauge", [&] { games_gadget_selftests(log, options, art, kRankGaugeSelftestPhase); }},
      {"blk-gadgets", [&] { games_gadget_selftests(log, options, art, kBlkGadgetsSelftestPhase); }},
      {"pink-gadgets", [&] { games_gadget_selftests(log, options, art, kPinkGadgetsSelftestPhase); }},
      {"blk-ach-plain", [&] { games_ach_selftests(log, options, kBlkAchPlainSelftestPhase); }},
      {"blk-ach", [&] { games_ach_selftests(log, options, kBlkAchSelftestPhase); }},
      {"pink-ach-plain", [&] { games_ach_selftests(log, options, kPinkAchPlainSelftestPhase); }},
      {"pink-ach-six", [&] { games_ach_selftests(log, options, kPinkAchSixSelftestPhase); }},
      {"pink-ach", [&] { games_ach_selftests(log, options, kPinkAchSelftestPhase); }},
      {"session-ibara", [&] { session_selftests(log, options, art, kSessionSelftestFirst); }},
      {"session-blk", [&] { session_selftests(log, options, art, kSessionSelftestFirst + 1); }},
      {"session-pink", [&] { session_selftests(log, options, art, kSessionSelftestFirst + 2); }},
      {"session-none", [&] { session_selftests(log, options, art, kSessionSelftestFirst + 3); }},
      {"loudness", [&] { loudness_selftests(log, options, art); }},
      {"select", select},
      {"zip", [&] { zip_selftests(log, options, art); }},
      {"drop-ibara", [&] { drop_selftests(log, options, art, kDropIbaraSelftestPhase); }},
      {"drop-blk", [&] { drop_selftests(log, options, art, kDropBlkSelftestPhase); }},
      {"drop-pink", [&] { drop_selftests(log, options, art, kDropPinkSelftestPhase); }},
      {"drop-replays", [&] { drop_selftests(log, options, art, kDropReplaySelftestPhase); }},
      {"log", [&] { log_selftests(log, options, false); }},
      {"log-crash", [&] { log_selftests(log, options, true); }},
      {"engine-same", [&] { engine_same_selftests(log, options); }},
      {"engine-fallback", [&] { engine_fallback_selftests(log, options, art); }},
      {"screen-picker", [&] { screen_selftests(log, options, art); }},
      {"tall", [&] { tall_selftests(log, options, art, kTallSelftestPhase); }},
      {"tall-blk", [&] { tall_selftests(log, options, art, kTallBlkSelftestPhase); }},
      {"tall-pink", [&] { tall_selftests(log, options, art, kTallPinkSelftestPhase); }},
  };
  bool found = group.empty();
  for (const auto &[name, run] : groups) {
    if (!group.empty() && group != name) continue;
    found = true;
    run();
    if (failed_start != 0) {
      write_json();
      return finish(failed_start);
    }
  }
  if (!found) {
    std::fprintf(stderr, "RoseGarden: the self-test has no group %s\n", group.c_str());
    return 2;
  }
  return finish(write_json() ? 0 : 1);
}

}  // namespace rg
