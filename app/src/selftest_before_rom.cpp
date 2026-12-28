// The self-test of what stands before a ROM set and of the way past it (app_selftest.cpp runs these in its starts):
//   before-rom-look: the board's self-check screens (screens.h) drawn at three sizes in both languages and read back
//       dot by dot: one background colour, no colour but the board's, every character standing on the grid as the face
//       has it, and the words the ROM check must say read off the picture;
//   rom-check-rows: those pictures, the first start's damaged-set and many-problems ones, and the screen with the most
//       to say where it has too little room, measured for two lines of text closer than a whole row of the grid;
//   first-run-romset, forget-last-set: a set chosen on the no-set screen, the guide's ROM set page for it, and that
//       screen again once it is forgotten;
//   hold-start-pauses: player 1's pad Start in play, held and short, and with the hold turned off.
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <memory>
#include <set>

#include "app.h"
#include "ink_log.h"
#include "selftest_state.h"
#include "selftest_util.h"
#include "utf8.h"

namespace rg {
namespace {

using namespace selftest;

constexpr int kSettle = 48;  // loops for a page's motion to settle before its picture

// The characters read off a picture of a check screen, by cell, and what is wrong with how they are drawn.
struct BoardRead {
  struct Cell {
    char32_t c = U' ';
    int ink = -1;  // BoardInk
  };
  BoardGrid grid;
  std::vector<Cell> cells;
  int glyphs = 0;
  std::vector<std::string> problems;

  // Where `words` stand (as the face sets them) in one colour: the row, or -1.
  int find(const std::string &words, int ink = -1, int only_row = -1) const {
    std::u32string want;
    const std::string s = board_text(words);
    for (size_t i = 0; i < s.size();) want += next_code_point(s, i);
    const int n = static_cast<int>(want.size());
    for (int row = 0; row < grid.rows; ++row) {
      if (only_row >= 0 && row != only_row) continue;
      for (int col = 0; col + n <= grid.cols; ++col) {
        bool same = n > 0;
        for (int k = 0; same && k < n; ++k) {
          const Cell &x = cells[static_cast<size_t>(row) * grid.cols + col + k];
          same = x.c == want[static_cast<size_t>(k)] && (x.c == U' ' || ink < 0 || x.ink == ink);
        }
        if (same) return row;
      }
    }
    return -1;
  }
};

// `said`: everything on the screen, for the characters that are not in the board's face.
BoardRead read_board(const std::vector<uint8_t> &rgb, int w, int h, const BoardGrid &grid, Text &text,
                     const std::string &said) {
  BoardRead out;
  out.grid = grid;
  out.cells.resize(static_cast<size_t>(grid.cols) * grid.rows);
  if (rgb.size() != static_cast<size_t>(w) * h * 3) {
    out.problems.push_back("no picture");
    return out;
  }
  auto at = [&](int x, int y) {
    const uint8_t *p = &rgb[(static_cast<size_t>(y) * w + x) * 3];
    return static_cast<uint32_t>(p[0]) << 16 | static_cast<uint32_t>(p[1]) << 8 | p[2];
  };
  const int cell = kBoardCell * grid.scale;
  size_t black = 0, stray = 0, outside = 0;
  std::set<uint32_t> strays;
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      const uint32_t c = at(x, y);
      if (c == 0) {
        ++black;
        continue;
      }
      if (std::find(kBoardInk.begin(), kBoardInk.end(), c) == kBoardInk.end()) ++stray, strays.insert(c);
      if (x < grid.x || y < grid.y || x >= grid.x + grid.cols * cell || y >= grid.y + grid.rows * cell) ++outside;
    }
  if (stray)
    out.problems.push_back(std::to_string(stray) + " pixels in " + std::to_string(strays.size()) + " colours not the board's");
  if (outside) out.problems.push_back(std::to_string(outside) + " pixels lit outside the grid");
  if (black * 10 < static_cast<size_t>(w) * h * 7) out.problems.push_back("the ground is not black");

  // The Japanese letters the screen can hold, as the shipped face gives them at this size.
  int dot = std::max(1, grid.scale / 2);
  while (cell % dot) --dot;
  const int em = cell / dot;
  std::vector<std::pair<char32_t, std::vector<uint8_t>>> shipped;
  const std::string words = board_text(said);
  for (size_t i = 0; i < words.size();) {
    const char32_t c = next_code_point(words, i);
    if (board_glyph(c) || c == U' ' || std::any_of(shipped.begin(), shipped.end(), [&](const auto &s) { return s.first == c; }))
      continue;
    if (const std::vector<uint8_t> *bits = text.cell_glyph(c, Weight::kBold, em)) shipped.emplace_back(c, *bits);
  }
  // A cell as dots of `size` pixels: false when a dot is not one colour through.
  auto dots = [&](int left, int top, int size, std::vector<uint8_t> &lit) {
    const int n = cell / size;
    lit.assign(static_cast<size_t>(n) * n, 0);
    for (int y = 0; y < cell; ++y)
      for (int x = 0; x < cell; ++x) {
        const uint8_t on = at(left + x, top + y) != 0;
        uint8_t &d = lit[static_cast<size_t>(y / size) * n + x / size];
        if (x % size == 0 && y % size == 0) d = on;
        else if (d != on) return false;
      }
    return true;
  };
  int off_grid = 0, mixed = 0;
  std::string where;
  for (int row = 0; row < grid.rows; ++row)
    for (int col = 0; col < grid.cols; ++col) {
      const int left = grid.x + col * cell, top = grid.y + row * cell;
      uint32_t colour = 0;
      bool one = true;
      for (int y = 0; y < cell; ++y)
        for (int x = 0; x < cell; ++x)
          if (const uint32_t c = at(left + x, top + y)) {
            one = one && (!colour || colour == c);
            colour = c;
          }
      if (!colour) continue;
      ++out.glyphs;
      if (!one) ++mixed;
      BoardRead::Cell &got = out.cells[static_cast<size_t>(row) * grid.cols + col];
      for (size_t i = 0; i < kBoardInk.size(); ++i)
        if (kBoardInk[i] == colour) got.ink = static_cast<int>(i);
      std::vector<uint8_t> lit;
      bool known = false;
      if (dots(left, top, grid.scale, lit)) {
        for (char32_t c = 0x21; c < 0x2100 && !known; ++c) {
          const BoardGlyph *g = board_glyph(c);
          if (!g) continue;
          bool same = true;
          for (int y = 0; same && y < kBoardCell; ++y)
            for (int x = 0; same && x < kBoardCell; ++x)
              same = lit[static_cast<size_t>(y) * kBoardCell + x] ==
                     (y < 7 && x < 7 && (*g)[static_cast<size_t>(y)][x] == '#');
          if (same) got.c = c, known = true;
        }
      }
      if (!known && dots(left, top, dot, lit))
        for (const auto &[c, bits] : shipped)
          if (bits == lit) {
            got.c = c;
            known = true;
            break;
          }
      if (!known) {
        ++off_grid;
        if (where.empty()) where = " (the first at column " + std::to_string(col) + ", row " + std::to_string(row) + ")";
      }
    }
  if (mixed) out.problems.push_back(std::to_string(mixed) + " cells in more than one colour");
  if (off_grid) out.problems.push_back(std::to_string(off_grid) + " cells hold no character of the face" + where);
  if (out.glyphs < 60) out.problems.push_back("only " + std::to_string(out.glyphs) + " characters on it");
  return out;
}

// Everything `m` can say.
std::string all_words(const Message &m) {
  std::string s = std::string(tr(S::kCheckHead)) + m.title + m.context + m.inner + m.hint + tr(S::kGdPicking) + tr(S::kCheckGame) +
                  tr(S::kCheckMameSet) + tr(S::kCheckSocket) + tr(S::kCheckFile) + tr(S::kCheckBytes) + tr(S::kMarkOk) +
                  tr(S::kMarkMissing) + tr(S::kMarkBad) + tr(S::kMarkReading) + tr(S::kMarkNoSet) + tr(S::kMarkUnread) +
                  tr(S::kCheckMore);
  for (const GameDesc &g : games()) s += std::string(g.title_en) + g.title_ja;
  for (const std::string &p : m.set_notes) s += p;
  for (const std::string &p : m.paragraphs) s += p;
  for (const auto &[k, what] : m.keys) s += k + what;
  for (const Message::File &f : m.files)
    for (const std::string &n : f.notes) s += n;
  return s;
}

// What the ROM check says, looked for on the picture: the title in its colour, each game and each file with its mark
// on one row, the mark in its colour, the keys.
void check_words(BoardRead &b, const Message &m, bool waiting) {
  auto need = [&](const std::string &words, int ink = -1, int row = -1) {
    const int at = b.find(words, ink, row);
    if (at < 0) b.problems.push_back("\"" + words + "\" is NOT on it" + (row >= 0 ? " beside its name" : ""));
    return at;
  };
  static constexpr int kWhite = 0, kRed = 1, kGreen = 2;  // static: the lambda below takes them by reference
  need("ROSE GARDEN", kWhite);
  need(m.title, m.fault ? kRed : kWhite);
  if (!m.inner.empty()) need(m.inner, kWhite);  // the zip inside the one given, read as the set
  auto mark =[](RomMark k, bool game) -> std::pair<std::string, int> {
    switch (k) {
      case RomMark::kOk: return {tr(S::kMarkOk), kGreen};
      case RomMark::kMissing: return {tr(game ? S::kMarkNoSet : S::kMarkMissing), kRed};
      case RomMark::kBad: return {tr(S::kMarkBad), kRed};
      case RomMark::kReading: return {tr(S::kMarkReading), kWhite};
      default: return {game ? tr(S::kMarkUnread) : "-", kWhite};
    }
  };
  if (m.games.size() != games().size()) b.problems.push_back("the three games are NOT listed");
  for (const Message::Game &g : m.games) {
    // Told by the set's name, which one game's title is the beginning of another's cannot confuse: spaces around it.
    const int row = need(japanese() ? g.game->title_ja : g.game->title_en, kWhite);
    (void)row;
    const int set_row = need(" " + std::string(g.game->mame_set) + " ", kWhite);
    const auto [s, ink] = mark(g.mark, true);
    if (set_row >= 0) need(s, ink, set_row);
  }
  for (const Message::File &f : m.files) {
    const std::string name = f.spec->name, socket = name.substr(name.rfind('_') + 1);
    const int row = need(socket + std::string(7 - socket.size(), ' ') + name + " ", kWhite);
    const auto [s, ink] = mark(f.mark, false);
    if (row >= 0) need(" " + s, ink, row);
  }
  if (waiting) need(tr(S::kGdPicking), kWhite);
  for (const auto &[k, what] : m.keys)
    if (!waiting || k == "Esc") need(k + "=" + what, kWhite);
}

// The most a set can have wrong with it: another game's set, each file with a note, under a path longer than a row.
Message many_problems_message() {
  RomProblem other{"ibara_u4", RomProblem::Kind::kMissingOther}, other2{"u2", RomProblem::Kind::kMissingOther};
  other.other = "ibarablk_u4";
  other2.other = "ibarablk_u2";
  RomProblem set{"ibarablk.zip", RomProblem::Kind::kSetOfOtherGame};
  set.other = "ibara";
  for (RomProblem *p : {&other, &other2, &set}) {
    p->game_en = "Ibara Kuro Black Label (MAME ibarablk)";
    p->game_ja = "鋳薔薇 黒 ブラックレーベル（MAME ibarablk）";
  }
  const RomProblem size{"u23", RomProblem::Kind::kWrongSize, 1000, 4194304};
  const RomProblem crc{"u24", RomProblem::Kind::kBadCrc, 0x1fdb1005, 0xf0aa3cb6};
  const std::string deep = "D:\\Backup\\2019\\Arcade\\Collections\\A folder with a very long name indeed\\MAME\\roms\\ibarablk.zip";
  return bad_rom_set_message(deep, {set, other, other2, size, crc}, &default_game(),
                             std::vector<RomMark>(games().size(), RomMark::kMissing));
}

}  // namespace

std::string App::board_problems(const std::vector<uint8_t> &rgb, int w, int h, const Message &m, bool waiting) {
  BoardRead b = read_board(rgb, w, h, message_grid(text_, w, h, m, waiting), text_, all_words(m));
  check_words(b, m, waiting);
  std::string out;
  for (const std::string &p : b.problems) out += (out.empty() ? "" : "; ") + p;
  return out;
}

std::string App::count_rows(const std::string &what, const std::vector<uint8_t> &rgb, int w, int h, const Message &m,
                            bool waiting, int *line_count) {
  SelftestLog &log = *st_->log;
  ++log.rows_pictures;
  std::vector<std::string> problems;
  if (w <= 0 || h <= 0 || rgb.size() != static_cast<size_t>(w) * h * 3) {
    problems.push_back("no picture");
  } else {
    const BoardGrid g = message_grid(text_, w, h, m, waiting);
    const int cell = kBoardCell * g.scale;
    // The picture's rows of pixels with anything lit in them, in runs; the runs in one row of the grid are one line.
    std::vector<uint8_t> lit(static_cast<size_t>(h), 0);
    for (int y = 0; y < h; ++y) {
      const uint8_t *p = &rgb[static_cast<size_t>(y) * w * 3];
      lit[static_cast<size_t>(y)] = std::any_of(p, p + static_cast<size_t>(w) * 3, [](uint8_t v) { return v != 0; });
    }
    struct Band {
      int top, bottom, row;
    };
    std::vector<Band> lines;
    auto row_of = [&](int y) { return y < g.y ? -1 : (y - g.y) / cell; };
    for (int y = 0; y < h;) {
      if (!lit[static_cast<size_t>(y)]) {
        ++y;
        continue;
      }
      const int top = y;
      while (y < h && lit[static_cast<size_t>(y)]) ++y;
      const int bottom = y - 1, row = row_of(top);
      if (row < 0 || row_of(bottom) != row)
        problems.push_back("lit without a break from y " + std::to_string(top) + " to " + std::to_string(bottom) +
                           ", across rows " + std::to_string(row) + " and " + std::to_string(row_of(bottom)) +
                           " of the grid");
      if (!lines.empty() && lines.back().row == row)
        lines.back().bottom = bottom;
      else
        lines.push_back({top, bottom, row});
    }
    if (line_count) *line_count = static_cast<int>(lines.size());
    if (lines.size() < 8) problems.push_back("only " + std::to_string(lines.size()) + " lines of text on it");
    for (size_t i = 1; i < lines.size(); ++i) {
      const int dark = lines[i].top - lines[i - 1].bottom - 1;
      const int eighths = dark * 8 / cell;
      if (log.rows_closest < 0 || eighths < log.rows_closest) log.rows_closest = eighths;
      if (dark < cell)
        problems.push_back("the lines at y " + std::to_string(lines[i - 1].top) + " and y " + std::to_string(lines[i].top) +
                           " have " + std::to_string(dark) + " dark pixels between them, less than a row (" +
                           std::to_string(cell) + ")");
    }
  }
  std::string out;
  for (size_t i = 0; i < problems.size() && i < 3; ++i) out += (out.empty() ? "" : "; ") + problems[i];
  if (problems.size() > 3) out += "; and " + std::to_string(problems.size() - 3) + " more";
  if (out.empty())
    ++log.rows_good;
  else
    log.rows_wrong += "; " + what + ": " + out;
  return out;
}

bool App::rows_left_out(std::string &note) {
  const std::string keep = language();
  int good = 0, tried = 0;
  for (const char *lang : {"en", "ja"}) {
    set_language(lang);
    const Message m = many_problems_message();
    // At 1920 x 1080 (with room) and 1024 x 600 (without) its block is as wide, so its lines break alike.
    int full = -1, few = -1, said = -1, said_full = -1;
    std::string trouble;
    for (const auto &[w, h] : {std::pair{1920, 1080}, std::pair{1024, 600}}) {
      ++tried;
      SDL_Texture *t = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_TARGET, w, h);
      std::vector<uint8_t> rgb;
      bool fit = false;
      if (t) {
        SDL_SetRenderTarget(renderer_, t);
        fit = draw_message(renderer_, text_, w, h, m, false);
        rgb = target_pixels();
        SDL_SetRenderTarget(renderer_, nullptr);
        SDL_DestroyTexture(t);
      }
      const std::string name = std::string("many problems (") + lang + ", " + std::to_string(w) + "x" + std::to_string(h) + ")";
      int lines = -1;
      std::string wrong = count_rows(name, rgb, w, h, m, false, &lines);
      const std::string read = board_problems(rgb, w, h, m, false);
      if (!read.empty()) wrong += (wrong.empty() ? "" : "; ") + read;
      if (!fit) wrong += (wrong.empty() ? "" : "; ") + std::string("it does NOT fit");
      // How many lines the screen says it leaves out, read off the picture (the largest count first: "1" begins "12").
      int count = -1;
      if (!rgb.empty()) {
        const BoardRead b = read_board(rgb, w, h, message_grid(text_, w, h, m, false), text_, all_words(m));
        for (int n = 60; n >= 1 && count < 0; --n)
          if (b.find(format(tr(S::kCheckMore), {std::to_string(n)})) >= 0) count = n;
      }
      (h == 1080 ? full : few) = lines;
      (h == 1080 ? said_full : said) = count;
      if (h == 600) {
        const std::string file = std::string("before-rom-many-problems") + (lang == std::string("ja") ? "-japanese" : "") +
                                 "-1024x600.png";
        if (rgb.empty() || !write_png(st_->out / file, rgb, w, h)) wrong += "; the picture could not be written";
      }
      if (!wrong.empty()) trouble += "; " + name + ": " + wrong;
    }
    const bool counted = said_full < 0 && said > 0 && full > 0 && few > 0 && few - 1 + said == full;
    if (trouble.empty() && counted) good += 2;
    note += std::string("; ") + lang + ": " + std::to_string(full) + " lines with room, " + std::to_string(few) +
            " in 1024x600 saying " + (said > 0 ? std::to_string(said) : "NOTHING") + " are not shown" +
            (said_full > 0 ? ", and the roomy one ALSO says " + std::to_string(said_full) : "") +
            (counted ? "" : " (the count is NOT what is missing)") + trouble;
  }
  set_language(keep);
  return good == tried;
}

bool App::rows_with_note(std::string &note) {
  const std::string keep = language();
  int good = 0, tried = 0;
  const RomProblem crc{"u24", RomProblem::Kind::kBadCrc, 0x1fdb1005, 0xf0aa3cb6};
  for (const char *lang : {"en", "ja"}) {
    set_language(lang);
    const Message m = bad_rom_set_message("C:\\Games\\Arcade\\roms\\ibara.zip", {crc}, &default_game());
    // A pad come while the screen shows, with a long name, as the program words it.
    std::string said = tr(S::kPadJoined);
    for (const std::string &part : {std::string("1"), std::string("Xbox Series X Controller")})
      if (const size_t at = said.find("%s"); at != std::string::npos) said.replace(at, 2, part);
    for (const auto &[w, h] : {std::pair{1920, 1080}, std::pair{1280, 720}, std::pair{1366, 768}}) {
      ++tried;
      SDL_Texture *t = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_TARGET, w, h);
      std::vector<uint8_t> rgb;
      if (t) {
        SDL_SetRenderTarget(renderer_, t);
        draw_message(renderer_, text_, w, h, m, false);
        draw_board_note(renderer_, text_, w, h, m, false, said);
        rgb = target_pixels();
        SDL_SetRenderTarget(renderer_, nullptr);
        SDL_DestroyTexture(t);
      }
      const std::string name = std::string("a pad's note (") + lang + ", " + std::to_string(w) + "x" + std::to_string(h) + ")";
      std::string wrong = count_rows(name, rgb, w, h, m, false);
      if (!rgb.empty()) {
        BoardRead b = read_board(rgb, w, h, message_grid(text_, w, h, m, false), text_, all_words(m) + said);
        if (b.find(said, 0, 1) < 0) b.problems.push_back("the note is NOT whole in the head's row");
        for (const std::string &p : b.problems) wrong += (wrong.empty() ? "" : "; ") + p;
      }
      if (h == 1080) {
        const std::string file = std::string("before-rom-pad-note") + (lang == std::string("ja") ? "-japanese" : "") + ".png";
        if (rgb.empty() || !write_png(st_->out / file, rgb, w, h)) wrong += "; the picture could not be written";
      }
      if (wrong.empty())
        ++good;
      else
        note += "; " + name + ": " + wrong;
    }
  }
  set_language(keep);
  return good == tried;
}

bool App::before_rom_look(std::string &note) {
  struct Shot {
    const char *name;
    std::function<Message()> make;
    bool waiting = false;
  };
  const std::string path = "C:\\Games\\Arcade\\roms\\ibara.zip";
  const RomProblem crc{"u24", RomProblem::Kind::kBadCrc, 0x1fdb1005, 0xf0aa3cb6};
  const std::vector<RomMark> none(games().size(), RomMark::kMissing);
  std::vector<RomMark> some = none;
  some[1] = RomMark::kOk;
  some[2] = RomMark::kUnread;
  const Shot shots[] = {
      {"no-set", [] { return no_rom_set_message(); }},
      {"wrong-set", [=] { return bad_rom_set_message(path, {crc}, &default_game(), some); }},
      {"many-problems", [] { return many_problems_message(); }},
      {"not-found", [=] { return bad_rom_set_message(path, {{"ibara.zip", RomProblem::Kind::kNotFound}}, &default_game(), none); }},
      {"reading", [=] {
         return reading_message(path, &default_game(), {RomMark::kOk, RomMark::kReading, RomMark::kUnread, RomMark::kUnread}, some);
       }},
      {"picker", [] { return no_rom_set_message(); }, true},
  };
  const std::string keep = language();
  int pictures = 0, good = 0, scale_1080 = 0;
  std::string wrong;
  for (const Shot &s : shots)
    for (const char *lang : {"en", "ja"})
      for (const auto &[w, h] : {std::pair{1920, 1080}, std::pair{1280, 720}, std::pair{3840, 2160}, std::pair{1366, 768}}) {
        set_language(lang);
        const Message m = s.make();
        ++pictures;
        SDL_Texture *t = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_TARGET, w, h);
        std::vector<uint8_t> rgb;
        bool fit = false;
        if (t) {
          SDL_SetRenderTarget(renderer_, t);
          fit = draw_message(renderer_, text_, w, h, m, s.waiting);
          rgb = target_pixels();
          SDL_SetRenderTarget(renderer_, nullptr);
          SDL_DestroyTexture(t);
        }
        std::string trouble = board_problems(rgb, w, h, m, s.waiting);
        count_rows(std::string(s.name) + " (" + lang + ", " + std::to_string(w) + "x" + std::to_string(h) + ")", rgb, w, h,
                   m, s.waiting);
        if (!fit) trouble += std::string(trouble.empty() ? "" : "; ") + "it does NOT fit";
        if (s.name == std::string("wrong-set") && h >= 1080) {
          const BoardRead b = read_board(rgb, w, h, message_grid(text_, w, h, m, false), text_, all_words(m));
          int last = b.find(m.title);
          bool loose = last >= 0;
          for (const std::string &line : {std::string("C:\\"), std::string(" ibara "), std::string(" ibarablk "), std::string(" pinkswts "),
                                          std::string(" 2,097,152"), std::string("138,412,032"), hex8(0xee5e585d), hex8(0xf0aa3cb6)}) {
            const int at = b.find(line);
            loose = loose && at >= last + 2;
            last = at;
          }
          if (!loose) trouble += std::string(trouble.empty() ? "" : "; ") + "its lines are NOT on every second row";
        }
        const int scale = message_grid(text_, w, h, m, s.waiting).scale;
        if (h == 1080 && scale > scale_1080) scale_1080 = scale;
        // Written to be looked at: every one at 1080p, the fullest at 720p.
        if (h == 1080 || (h == 720 && std::string(s.name) == "many-problems")) {
          const std::string file = std::string("before-rom-") + s.name + (lang == std::string("ja") ? "-japanese" : "") +
                                   (h == 720 ? "-1280x720" : "") + ".png";
          if (rgb.empty() || !write_png(st_->out / file, rgb, w, h)) trouble += "; the picture could not be written";
        }
        if (trouble.empty())
          ++good;
        else
          wrong += std::string("; ") + s.name + " (" + lang + ", " + std::to_string(w) + "x" + std::to_string(h) + "): " + trouble;
      }
  set_language(keep);
  note = std::to_string(good) + " of " + std::to_string(pictures) +
         " pictures of the screens before a ROM set (none, a wrong one, one with everything wrong, one not found, one "
         "being read, the file picker open; English and Japanese; 1920x1080, 1280x720, 3840x2160, 1366x768) are black with "
         "no colour but the board's white, red and green, every cell a character of its face on the grid, and say what "
         "the check found (before-rom-*.png; at 1080p a dot is " + std::to_string(scale_1080) + " pixels)" + wrong;
  return good == pictures && scale_1080 == 4;
}

std::vector<uint8_t> App::target_pixels() {
  std::vector<uint8_t> rgb;
  SDL_Surface *got = SDL_RenderReadPixels(renderer_, nullptr);
  SDL_Surface *conv = got ? SDL_ConvertSurface(got, SDL_PIXELFORMAT_RGB24) : nullptr;
  SDL_DestroySurface(got);
  if (!conv) return rgb;
  const size_t row = static_cast<size_t>(conv->w) * 3;
  rgb.resize(row * conv->h);
  for (int y = 0; y < conv->h; ++y)
    std::copy_n(static_cast<const uint8_t *>(conv->pixels) + static_cast<size_t>(y) * conv->pitch, row,
                rgb.data() + static_cast<size_t>(y) * row);
  SDL_DestroySurface(conv);
  return rgb;
}

std::vector<std::string> App::guide_header() {
  // The guide's steps, along the top of its page: the names and the numerals drawn there, left to right.
  InkLog &log = ink_log();
  log.boxes.clear();
  log.regions.clear();
  log.on = true;
  render();
  log.on = false;
  std::vector<InkBox> top;
  for (const InkBox &b : log.boxes)
    if (b.ink.y + b.ink.h < 124) top.push_back(b);
  log.boxes.clear();
  std::sort(top.begin(), top.end(), [](const InkBox &a, const InkBox &b) { return a.ink.x < b.ink.x; });
  std::vector<std::string> out;
  for (const InkBox &b : top) out.push_back(b.text);
  return out;
}

void App::add_before_rom_steps() {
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
    S_.push_back(wait(6));
  };
  // The picker held open, as it is for a player: the screen as the program itself draws it, then let be.
  auto waited = std::make_shared<std::string>();
  S_.push_back([this] {
    st_->hold_pick = true;
    return true;
  });
  press(SDL_SCANCODE_RETURN);
  S_.push_back([this, waited] {
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    render();
    const bool read = read_canvas(rgb, w, h);
    present();
    *waited = !pick_ ? "the picker is NOT open" : !read ? "no picture" : board_problems(rgb, w, h, message_, true);
    count_rows("the program's own screen with the picker open", rgb, w, h, message_, true);
    st_->hold_pick = false;
    pick_.reset();
    return true;
  });
  S_.push_back(wait(4));
  S_.push_back([=, this] {
    std::string note;
    const bool look = before_rom_look(note);
    step("before-rom-look", look && waited->empty(), "",
         note + "; Enter pressed, the program's own screen " +
             (waited->empty() ? "says it waits for the file picker" : "while the picker is open: " + *waited));
    // rom-check-rows: those pictures, the screen with the most to say short of room, and the first start's of a damaged
    // set and of one with many problems.
    std::string short_note;
    const bool short_ok = rows_left_out(short_note);
    std::string pad_note;
    const bool pad_ok = rows_with_note(pad_note);
    const SelftestLog &log = *st_->log;
    const bool first_start = !log.pick_set.empty();  // a set was given, so the first start made its two
    const int closest = std::max(0, log.rows_closest);
    step("rom-check-rows",
         log.rows_good == log.rows_pictures && log.rows_pictures >= 59 && short_ok && pad_ok &&
             (!first_start || (log.rows_damaged && log.rows_many)),
         "",
         std::to_string(log.rows_good) + " of " + std::to_string(log.rows_pictures) +
             " pictures of the screens before a ROM set (before-rom-look's, the picker open, many problems with and "
             "without room (before-rom-many-problems*-1024x600.png), a pad's note with a long name over a damaged set "
             "(before-rom-pad-note*.png), " + (pad_ok ? "whole in the head's row" : "NOT whole in the head's row") +
             pad_note +
             (first_start ? std::string(", the first start's damaged set ") + (log.rows_damaged ? "" : "(NOT measured) ") +
                                "and many problems" + (log.rows_many ? "" : " (NOT measured)")
                          : std::string()) +
             ") have every line of text in a row of the grid of its own, at least a whole row of dark between any two; "
             "the closest two have " + std::to_string(closest) +
             "/8 of a row of dark between them; short of room, fewer lines and how many are not shown" + short_note +
             log.rows_wrong);
    return true;
  });
  // A file that is no ROM set, chosen there: refused, and no game's mark changed by it.
  const std::filesystem::path stray = opt_.data / "selftest-stray.txt";
  S_.push_back([this, stray] {
    std::ofstream(stray, std::ios::binary) << "not a ROM set";
    st_->planted_pick = stray;
    return true;
  });
  press(SDL_SCANCODE_RETURN);
  S_.push_back([=, this] {
    const bool refused = mode_ == Mode::kMessage && !machine_ && message_.fault && message_.context == shown_path(stray);
    const std::vector<RomMark> none(games().size(), RomMark::kMissing);
    const bool unmarked = game_marks() == none;
    // With a set kept for the default game, which the file was taken for: still the kept one's mark.
    std::string &kept = settings_.rom_set[default_game().id];
    kept = "C:\\Games\\Arcade\\roms\\ibara.zip";
    const bool kept_stands = game_marks()[static_cast<size_t>(&default_game() - games().data())] == RomMark::kUnread;
    settings_.rom_set.erase(default_game().id);
    show_no_set();
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    render();
    const bool read = read_canvas(rgb, w, h);
    present();
    const std::string trouble = read ? board_problems(rgb, w, h, message_, false) : "no picture";
    std::error_code ec;
    std::filesystem::remove(stray, ec);
    step("stray-file-marks-nothing", refused && unmarked && kept_stands && trouble.empty(), "",
         std::string("a text file chosen on the no-set screen ") + (refused ? "was refused" : "was NOT refused") +
             "; after it the ROM check " + (unmarked ? "has all three games at No set" : "MARKS a game by it") +
             ", and a kept set's game " + (kept_stands ? "keeps" : "does NOT keep") + " its own mark" +
             (trouble.empty() ? "" : "; " + trouble));
    return true;
  });
  if (st_->log->pick_set.empty()) return;

  // A set chosen there: the guide has its ROM set page for it.
  S_.push_back([this] {
    st_->planted_pick = st_->log->pick_set;
    return true;
  });
  press(SDL_SCANCODE_RETURN);
  S_.push_back([this] {
    const bool done = art_.ok() || (machine_ && art_job_.done() && !art_job_.running()) || st_->stage_waited(150);
    if (done) st_->waiting_for_art = false;
    return done;
  });
  S_.push_back(wait(70));
  auto welcome = std::make_shared<bool>(false);
  S_.push_back([this, welcome] {
    *welcome = mode_ == Mode::kMenu && ui_->page() == Page::kWelcome;
    return true;
  });
  press(SDL_SCANCODE_RETURN);
  S_.push_back(wait(kSettle));
  S_.push_back([=, this] {
    std::string note;
    const bool on = ui_->page() == Page::kRomCheck && game_ && game_->id == std::string("ibara") &&
                    set_shown_ == shown_path(st_->log->pick_set);
    const std::vector<std::string> head = guide_header();
    const bool four = std::count(head.begin(), head.end(), upper(tr(S::kStepRomSet))) == 1 &&
                      std::count(head.begin(), head.end(), "4") == 1;
    note = std::string("a set chosen on the no-set screen: ") + (*welcome ? "the guide opened" : "the guide did NOT open") +
           ", its second page " +
           (on ? "shows the set's four files, checked, as " + std::string(game_->title_en) : "is NOT the ROM set page") +
           ", one of " + (four ? "four steps" : "steps that do NOT name it");
    const bool wrote = shoot("first-run-romset.png", note);
    step("first-run-romset", *welcome && on && four && wrote, "first-run-romset.png", note);
    return true;
  });
  // forget-last-set: with no set left for any game, the no-set screen again, not menus with nothing in them.
  S_.push_back([this] {
    forget_rom_set(static_cast<int>(game_ - games().data()));
    return true;
  });
  S_.push_back(wait(4));
  S_.push_back([=, this] {
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    render();
    const bool read = read_canvas(rgb, w, h);
    present();
    const bool on = mode_ == Mode::kMessage && !machine_ && !game_ && message_.title == tr(S::kNoSetTitle);
    const std::string trouble = read ? board_problems(rgb, w, h, message_, false) : "no picture";
    std::string warning;
    const bool gone = load_settings(opt_.data, warning).rom_set.empty();
    step("forget-last-set", on && gone && trouble.empty(), "",
         std::string("the only ROM set forgotten: ") + (on ? "the no-set screen came back" : "NOT the no-set screen") +
             (gone ? "" : ", settings.toml STILL holds a set") + (trouble.empty() ? "" : "; " + trouble));
    return true;
  });
}

void App::add_hold_start_steps() {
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
  struct Seen {
    int held = 0;            // loops Start was held before the menu came
    int game_saw_long = 0;   // frames the game's port had Start in the long press, and until the next
    int early = 0, tap = 0;  // in a short one: while it was down, and after it was let go
    bool paused = false, resumed = false, stayed = false, row = false, off_written = false, off_held = false,
         off_paused = false, on_again = false, shot = false;
  };
  auto s = std::make_shared<Seen>();
  auto start = [this](bool down) {
    if (st_->pad) SDL_SetJoystickVirtualButton(st_->pad, SDL_GAMEPAD_BUTTON_START, down);
  };
  auto on_port = [this] { return !(machine_->input_ports()[0] & 0x10); };  // port C, low when pressed
  auto to_game = [&] {
    S_.push_back([this] {
      if (mode_ == Mode::kGame) return true;
      if (st_->stage_frames % 8 == 0) {
        push_key(window_, SDL_SCANCODE_ESCAPE, true);
        push_key(window_, SDL_SCANCODE_ESCAPE, false);
      }
      return st_->stage_frames > 200;
    });
  };
  // Held: a second later the pause menu, the game none the wiser. (A loop is a sixtieth of a second here.)
  S_.push_back([=] {
    start(true);
    return true;
  });
  S_.push_back([=, this] {
    s->game_saw_long += on_port();
    ++s->held;
    s->paused = mode_ == Mode::kMenu && ui_->page() == Page::kPause;
    return s->paused || s->held > 120;
  });
  S_.push_back([=] {
    start(false);
    return true;
  });
  S_.push_back(wait(6));
  to_game();
  S_.push_back([=, this] {
    s->resumed = mode_ == Mode::kGame;
    s->game_saw_long += on_port();
    return st_->stage_frames >= 12;
  });
  // Short: nothing while it is down, Start once it is let go.
  S_.push_back([=] {
    start(true);
    return true;
  });
  S_.push_back([=, this] {
    s->early += on_port();
    return st_->stage_frames >= 12;
  });
  S_.push_back([=] {
    start(false);
    return true;
  });
  S_.push_back([=, this] {
    s->tap += on_port();
    s->stayed = mode_ == Mode::kGame;
    return st_->stage_frames >= 20;
  });
  // Turned off on the Controls page, in the row under the pause menu's own buttons: Start is the game's as pressed.
  auto to_row = [&] {
    press(SDL_SCANCODE_ESCAPE);
    for (const auto &[page, entry] : {std::pair{Page::kPause, 4}, std::pair{Page::kControls, static_cast<int>(Sys::kPause) + 1}}) {
      if (page == Page::kControls) {
        press(SDL_SCANCODE_RETURN);  // Settings: its Controls page, whichever it opened on, then every key and button
        S_.push_back([this] {
          if (ui_->tab() == 2) return true;
          if (st_->stage_frames % 4 == 0) {
            push_key(window_, SDL_SCANCODE_E, true);
            push_key(window_, SDL_SCANCODE_E, false);
          }
          return st_->stage_frames > 100;
        });
        S_.push_back(wait(4));
        press(SDL_SCANCODE_RETURN);
        S_.push_back([this] {
          if (ui_->controls_tab() == 2) return true;
          if (st_->stage_frames % 4 == 0) {
            push_key(window_, SDL_SCANCODE_E, true);
            push_key(window_, SDL_SCANCODE_E, false);
          }
          return st_->stage_frames > 100;
        });
      }
      S_.push_back([this, entry = entry] {
        const int at = ui_->selection(ui_->page());
        if (at == entry || st_->stage_frames > 200) return true;
        if (st_->stage_frames % 3 == 0) {
          const SDL_Scancode sc = at > entry ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN;
          push_key(window_, sc, true);
          push_key(window_, sc, false);
        }
        return false;
      });
      S_.push_back(wait(3));
    }
  };
  auto written = [this] {
    std::string w;
    return load_settings(opt_.data, w).controls.hold_start_pause;
  };
  to_row();
  S_.push_back(wait(kSettle));
  S_.push_back([=, this] {
    std::string note;
    s->row = ui_->page() == Page::kControls && ui_->controls_tab() == 2 && settings_.controls.hold_start_pause;
    s->shot = shoot("hold-start-pauses.png", note);
    return true;
  });
  press(SDL_SCANCODE_RETURN);
  S_.push_back([=] {
    s->off_written = !written();
    return true;
  });
  to_game();
  S_.push_back(wait(6));
  S_.push_back([=] {
    start(true);
    return true;
  });
  S_.push_back([=, this] {
    if (st_->stage_frames == 8) s->off_held = on_port();
    s->off_paused = mode_ != Mode::kGame;
    return s->off_paused || st_->stage_frames >= 90;
  });
  S_.push_back([=] {
    start(false);
    return true;
  });
  S_.push_back(wait(6));
  to_row();
  press(SDL_SCANCODE_RETURN);
  S_.push_back([=, this] {
    s->on_again = written() && settings_.controls.hold_start_pause;
    return true;
  });
  to_game();
  S_.push_back(wait(6));
  S_.push_back([=, this] {
    const bool second = s->held >= 58 && s->held <= 66;
    const bool ok = s->paused && second && s->game_saw_long == 0 && s->resumed && s->early == 0 && s->tap == 6 && s->stayed &&
                    s->row && s->off_written && s->off_held && !s->off_paused && s->on_again && s->shot && mode_ == Mode::kGame;
    st_->log->steps.push_back(
        {"hold-start-pauses", ok, "hold-start-pauses.png",
         std::string("pad 1's Start held in play: ") +
             (s->paused ? "the pause menu after " + std::to_string(s->held) + " sixtieths of a second" : "NO pause menu") +
             ", Start on the game's port for " + std::to_string(s->game_saw_long) + " frames" +
             (s->resumed ? "" : ", NOT back in play") + "; a short press: " + std::to_string(s->early) +
             " frames while down, " + std::to_string(s->tap) + " once let go" + (s->stayed ? ", play went on" : ", play STOPPED") +
             "; its row on Controls, System " + (s->row ? "is on" : "is NOT found on") + ", turned off (settings.toml " +
             (s->off_written ? "holds it" : "does NOT hold it") + ") Start " +
             (s->off_held ? "reaches the game as pressed" : "does NOT reach the game as pressed") + " and held " +
             (s->off_paused ? "STILL pauses" : "pauses nothing") + (s->on_again ? "; on again" : "; NOT on again")});
    return true;
  });
}

}  // namespace rg
