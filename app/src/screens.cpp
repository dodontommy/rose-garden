#include "screens.h"

#include <algorithm>
#include <iterator>

#include "strings.h"

namespace rg {
namespace {

// The check's columns, in cells from the block's left edge. The block is 49 cells at least (a 1280 x 720 screen's 53
// less its margins) and 52 at most, in the middle of a wider grid; the marks stand at its right edge.
constexpr int kMinBlock = 49, kMaxBlock = 52, kMarkCells = 8;
constexpr int kMameSetCol = 29;                                      // the games' table
constexpr int kFileCol = 7, kBytesEnd = 30, kCrcCol = 32;            // the files'

const char *title_of(const GameDesc &g) { return japanese() ? g.title_ja : g.title_en; }

struct Seg {
  int col = 0;
  std::string s;
  BoardInk ink = BoardInk::kWhite;
};
using Row = std::vector<Seg>;
struct Line {
  Row row;
  bool note = false;  // about the line above, and right under it
};
using Group = std::vector<Line>;  // lines that stand together; a blank row or more between groups

// How the lines stand on the grid: blank rows above the first group, the last and the ones between, and rows a line
// takes in the first group (what the screen says of the set) and in the others.
struct Spacing {
  int first = 1, between = 1, last = 1, head_pitch = 1, pitch = 1;
};
// The loosest that has room is used; the last always has it where the screen fits at all.
constexpr Spacing kSpacings[] = {{2, 2, 2, 2, 2}, {1, 2, 1, 2, 2}, {2, 2, 2, 2, 1},
                                 {1, 2, 1, 2, 1}, {2, 2, 2, 1, 1}, {1, 1, 1, 1, 1}};

struct Mark {
  std::string s;
  BoardInk ink = BoardInk::kWhite;
};
Mark mark_words(RomMark m, bool game) {
  switch (m) {
    case RomMark::kUnread: return {game ? tr(S::kMarkUnread) : "-"};
    case RomMark::kReading: return {tr(S::kMarkReading)};
    case RomMark::kOk: return {tr(S::kMarkOk), BoardInk::kGreen};
    case RomMark::kMissing: return {tr(game ? S::kMarkNoSet : S::kMarkMissing), BoardInk::kRed};
    case RomMark::kBad: return {tr(S::kMarkBad), BoardInk::kRed};
  }
  return {};
}

// "ibarablk_u4" is the file of socket U4.
std::string socket_of(const std::string &file) {
  const size_t us = file.rfind('_');
  return us == std::string::npos ? file : file.substr(us + 1);
}

struct Layout {
  BoardGrid grid;
  int left = 0;
  std::vector<Group> body;
  std::vector<Row> foot;
  bool fits = false;
};

int gap_above(const Spacing &s, size_t group, size_t groups) {
  return group == 0 ? s.first : group + 1 == groups ? s.last : s.between;
}

int pitch_of(const Spacing &s, size_t group) { return group == 0 ? s.head_pitch : s.pitch; }

// The row after the body's last, from the head on row 1.
int body_end(const std::vector<Group> &body, const Spacing &s) {
  int row = 2;
  for (size_t i = 0; i < body.size(); ++i) {
    row += gap_above(s, i, body.size());
    for (size_t k = 0; k < body[i].size(); ++k) row += k == 0 || body[i][k].note ? 1 : pitch_of(s, i);
  }
  return row;
}

Layout lay_out(int width, int height, int scale, const Message &m, bool waiting) {
  Layout l;
  l.grid = board_grid(width, height, scale);
  const int block = std::clamp(l.grid.cols - 4, 1, kMaxBlock);
  l.left = (l.grid.cols - block) / 2;
  const int mark_col = block - kMarkCells;
  auto add = [](Group &g, Row row) { g.push_back({std::move(row)}); };
  auto wrapped = [](Group &g, const std::string &s, int col, int cells, BoardInk ink, bool note = false) {
    for (const std::string &line : board_wrap(s, cells)) g.push_back({Row{{col, line, ink}}, note});
  };

  {
    Group g;
    wrapped(g, m.title, 0, block, m.fault ? BoardInk::kRed : BoardInk::kWhite);
    if (!m.context.empty()) add(g, {{0, board_elide(m.context, block)}});
    for (const std::string &n : m.set_notes) wrapped(g, n, 0, block, BoardInk::kRed, true);
    l.body.push_back(std::move(g));
  }
  if (!m.games.empty()) {
    Group g;
    add(g, {{0, tr(S::kCheckGame)}, {kMameSetCol, tr(S::kCheckMameSet)}});
    for (const Message::Game &game : m.games) {
      const Mark mark = mark_words(game.mark, true);
      add(g, {{0, title_of(*game.game)}, {kMameSetCol, game.game->mame_set}, {mark_col, mark.s, mark.ink}});
    }
    l.body.push_back(std::move(g));
  }
  if (!m.files.empty()) {
    Group g;
    const std::string bytes = tr(S::kCheckBytes);
    add(g, {{0, tr(S::kCheckSocket)}, {kFileCol, tr(S::kCheckFile)}, {kBytesEnd - board_cells(bytes), bytes},
            {kCrcCol, "CRC-32"}});
    for (const Message::File &f : m.files) {
      const Mark mark = mark_words(f.mark, false);
      const std::string size = grouped(f.spec->size);
      add(g, {{0, socket_of(f.spec->name)}, {kFileCol, f.spec->name}, {kBytesEnd - board_cells(size), size},
              {kCrcCol, hex8(f.spec->crc)}, {mark_col, mark.s, mark.ink}});
      for (const std::string &n : f.notes) wrapped(g, n, kFileCol, block - kFileCol, BoardInk::kWhite, true);
    }
    l.body.push_back(std::move(g));
  }
  {
    Group g;
    if (waiting)
      wrapped(g, tr(S::kGdPicking), 0, block, BoardInk::kWhite);
    else
      for (const std::string &p : m.paragraphs) wrapped(g, p, 0, block, BoardInk::kWhite);
    if (!g.empty()) l.body.push_back(std::move(g));
  }

  // The keys, as a board gives its own ("ENTER=ZIP FILE"), as many a row as go; with the picker open its keys are the
  // picker's, and the screen says so.
  {
    Row row;
    int col = 0;
    for (const auto &[key, what] : m.keys) {
      if (waiting && (key == "Enter" || key == "F")) continue;
      const std::string s = key + "=" + what;
      const int n = board_cells(s);
      if (col && col + n > block) {
        l.foot.push_back(std::move(row));
        row = {};
        col = 0;
      }
      row.push_back({col, s});
      col += n + 3;
    }
    if (!row.empty()) l.foot.push_back(std::move(row));
    if (!waiting && !m.hint.empty())
      for (const std::string &line : board_wrap(m.hint, block)) l.foot.push_back({{0, line}});
  }

  // The head, the groups and the foot with a blank row between each, and a margin of one row above and below.
  const int least = body_end(l.body, kSpacings[std::size(kSpacings) - 1]) + 1 + static_cast<int>(l.foot.size()) + 1;
  l.fits = least <= l.grid.rows && block >= kMinBlock;
  return l;
}

// The dots' size every one of these screens starts from: 53 columns or more, and 33 rows, enough to stand a set with a
// bad file in it on every second row; on a small screen, where that would leave tiny letters, 30.
int board_scale(int width, int height) {
  const int by_width = width / (53 * kBoardCell);
  const int roomy = std::min(height / (33 * kBoardCell), by_width);
  return roomy >= 4 ? roomy : std::max(1, std::min(height / (30 * kBoardCell), by_width));
}

Layout best_layout(int width, int height, const Message &m, bool waiting) {
  int scale = board_scale(width, height);  // a smaller one for a screen that says more than that holds
  Layout l = lay_out(width, height, scale, m, waiting);
  while (!l.fits && scale > 1) l = lay_out(width, height, --scale, m, waiting);
  return l;
}

}  // namespace

std::vector<const Message::File *> Message::faults() const {
  std::vector<const File *> out;
  for (const File &f : files)
    if (f.mark == RomMark::kMissing || f.mark == RomMark::kBad) out.push_back(&f);
  return out;
}

BoardGrid message_grid(Text &, int width, int height, const Message &m, bool waiting) {
  return best_layout(width, height, m, waiting).grid;
}

bool draw_message(SDL_Renderer *r, Text &text, int width, int height, const Message &m, bool waiting) {
  const Layout l = best_layout(width, height, m, waiting);
  SDL_SetRenderDrawColor(r, 0, 0, 0, 255);
  SDL_RenderClear(r);
  BoardPen pen(r, text, l.grid);
  bool inside = true;
  auto put = [&](int row, const Row &segs) {
    for (size_t i = 0; i < segs.size(); ++i) {
      const int end = pen.put(l.left + segs[i].col, row, segs[i].s, segs[i].ink);
      // Whole: clear of the next column, or of the screen's edge.
      inside = inside && end <= (i + 1 < segs.size() ? l.left + segs[i + 1].col - 1 : l.grid.cols);
    }
  };
  const int block = l.grid.cols - 2 * l.left;
  const std::string check = tr(S::kCheckHead);
  put(1, {{0, "Rose Garden"}, {block - board_cells(check), check}});
  const int foot = static_cast<int>(l.foot.size());
  int foot_top = l.grid.rows - 1 - foot;
  Spacing s = kSpacings[std::size(kSpacings) - 1];
  for (const Spacing &k : kSpacings)
    if (body_end(l.body, k) + 1 <= foot_top) {
      s = k;
      break;
    }
  const int foot_pitch = s.pitch == 2 && body_end(l.body, s) + 2 <= foot_top - (foot - 1) ? 2 : 1;
  foot_top -= (foot - 1) * (foot_pitch - 1);
  int row = 1;
  for (size_t i = 0; i < l.body.size(); ++i) {
    row += gap_above(s, i, l.body.size());
    for (size_t k = 0; k < l.body[i].size(); ++k) {
      row += k == 0 || l.body[i][k].note ? 1 : pitch_of(s, i);
      put(row, l.body[i][k].row);
    }
  }
  for (size_t i = 0; i < l.foot.size(); ++i) put(foot_top + static_cast<int>(i) * foot_pitch, l.foot[i]);
  pen.draw();
  return l.fits && inside;
}

void draw_board_note(SDL_Renderer *r, Text &text, int width, int height, const std::string &note) {
  const BoardGrid grid = board_grid(width, height, board_scale(width, height));
  const std::string s = board_elide(note, grid.cols);
  BoardPen pen(r, text, grid);
  pen.put((grid.cols - board_cells(s)) / 2, grid.rows - 1, s, BoardInk::kWhite);
  pen.draw();
}

namespace {

// Every game with how its set stands: as `sets` says, but for the one on this screen.
std::vector<Message::Game> game_rows(const std::vector<RomMark> &sets, const GameDesc *here, RomMark mark) {
  std::vector<Message::Game> out;
  for (size_t i = 0; i < games().size(); ++i) {
    const GameDesc *g = &games()[i];
    out.push_back({g, g == here ? mark : i < sets.size() ? sets[i] : RomMark::kMissing});
  }
  return out;
}

std::vector<std::pair<std::string, std::string>> set_keys() {
  return {{"Enter", tr(S::kGdZipKey)}, {"F", tr(S::kGdFolderKey)}, {"Tab", language_name(next_language())},
          {"Esc", tr(S::kQuit)}};
}

}  // namespace

Message no_rom_set_message(const std::vector<RomMark> &sets) {
  Message m;
  m.title = tr(S::kNoSetTitle);
  m.games = game_rows(sets, nullptr, RomMark::kMissing);
  m.paragraphs = {tr(S::kNoSetLead), tr(S::kNoSetHow)};
  m.keys = set_keys();
  m.hint = tr(S::kWaitingForSet);
  return m;
}

Message bad_rom_set_message(const std::string &set_path, const std::vector<RomProblem> &problems,
                            const GameDesc *game, const std::vector<RomMark> &sets) {
  Message m;
  const GameDesc &g = game ? *game : default_game();
  m.title = tr(S::kBadSetTitle);
  m.fault = true;
  m.context = set_path;
  m.games = game_rows(sets, &g, RomMark::kBad);
  const RomMarks marks = rom_marks(g, problems);
  for (size_t i = 0; i < marks.size(); ++i) m.files.push_back({&g.files[i], marks[i], {}});
  for (const RomProblem &p : problems) {
    const std::string note = check_note(p);
    if (note.empty()) continue;
    const auto f = std::find_if(m.files.begin(), m.files.end(),
                                [&](const Message::File &x) { return p.file == x.spec->name && x.mark != RomMark::kUnread; });
    // What is wrong with the set itself stands under its path.
    if (f == m.files.end() || p.kind == RomProblem::Kind::kSetOfOtherGame)
      m.set_notes.push_back(note);
    else
      f->notes.push_back(note);
  }
  m.paragraphs = {format(tr(S::kBadSetLead), {title_of(g), g.mame_set})};
  m.keys = set_keys();
  m.hint = tr(S::kDropToRetry);
  return m;
}

Message reading_message(const std::string &set_path, const GameDesc *game, const RomMarks &files,
                        const std::vector<RomMark> &sets) {
  Message m;
  m.title = tr(S::kReadingTitle);
  m.context = set_path;
  m.games = game_rows(sets, game, RomMark::kReading);
  if (game)
    for (size_t i = 0; i < files.size(); ++i) m.files.push_back({&game->files[i], files[i], {}});
  m.paragraphs = {tr(S::kReadingLead)};
  return m;
}

}  // namespace rg
