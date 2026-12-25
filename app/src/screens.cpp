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
  int item = -1;  // what it is part of that can be left out for room (a note, a paragraph, the hint); -1: always shown
};
using Group = std::vector<Line>;  // lines that stand together; a blank row or more between groups

// Every line stands on a row of its own with a blank row under it, never closer: a note under its file, the lines of
// a paragraph, the keys and the hint under them. What changes with the room is how many blank rows stand above the
// first group, between the groups and above the last; the loosest that has room is used.
struct Spacing {
  int first = 1, between = 1, last = 1;
};
constexpr Spacing kSpacings[] = {{2, 2, 2}, {1, 2, 1}, {1, 1, 1}};
constexpr int kPitch = 2;  // rows from one line to the next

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
  std::vector<std::pair<int, Row>> lines;  // every line shown, with its row
  int left_out = 0;                        // lines not shown for want of room
  bool fits = false;
};

int gap_above(const Spacing &s, size_t group, size_t groups) {
  return group == 0 ? s.first : group + 1 == groups ? s.last : s.between;
}

// The row after the body's last line, from the head on row 1.
int body_end(const std::vector<Group> &body, const Spacing &s) {
  int row = 2;
  for (size_t i = 0; i < body.size(); ++i) {
    row += gap_above(s, i, body.size());
    row += 1 + kPitch * (static_cast<int>(body[i].size()) - 1);
  }
  return row;
}

Layout lay_out(int width, int height, int scale, const Message &m, bool waiting) {
  Layout l;
  l.grid = board_grid(width, height, scale);
  const int block = std::clamp(l.grid.cols - 4, 1, kMaxBlock);
  l.left = (l.grid.cols - block) / 2;
  const int mark_col = block - kMarkCells;
  int items = 0;
  std::vector<int> notes, paragraphs, hint;  // the items, by kind, in the order they stand
  auto add = [](Group &g, Row row) { g.push_back({std::move(row)}); };
  auto wrapped = [](Group &g, const std::string &s, int col, int cells, BoardInk ink, int item = -1) {
    for (const std::string &line : board_wrap(s, cells)) g.push_back({Row{{col, line, ink}}, item});
  };

  std::vector<Group> body;
  {
    Group g;
    wrapped(g, m.title, 0, block, m.fault ? BoardInk::kRed : BoardInk::kWhite);
    if (!m.context.empty()) add(g, {{0, board_elide(m.context, block)}});
    if (!m.inner.empty()) add(g, {{0, board_elide(m.inner, block)}});
    for (const std::string &n : m.set_notes) {
      notes.push_back(items);
      wrapped(g, n, 0, block, BoardInk::kRed, items++);
    }
    body.push_back(std::move(g));
  }
  if (!m.games.empty()) {
    Group g;
    add(g, {{0, tr(S::kCheckGame)}, {kMameSetCol, tr(S::kCheckMameSet)}});
    for (const Message::Game &game : m.games) {
      const Mark mark = mark_words(game.mark, true);
      add(g, {{0, title_of(*game.game)}, {kMameSetCol, game.game->mame_set}, {mark_col, mark.s, mark.ink}});
    }
    body.push_back(std::move(g));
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
      for (const std::string &n : f.notes) {
        notes.push_back(items);
        wrapped(g, n, kFileCol, block - kFileCol, BoardInk::kWhite, items++);
      }
    }
    body.push_back(std::move(g));
  }
  {
    Group g;
    if (waiting)
      wrapped(g, tr(S::kGdPicking), 0, block, BoardInk::kWhite);
    else
      for (const std::string &p : m.paragraphs) {
        paragraphs.push_back(items);
        wrapped(g, p, 0, block, BoardInk::kWhite, items++);
      }
    if (!g.empty()) body.push_back(std::move(g));
  }

  // The keys, as a board gives its own ("ENTER=ZIP FILE"), as many a row as go; with the picker open its keys are the
  // picker's, and the screen says so. What else can be done stands under them.
  std::vector<Line> foot;
  {
    Row row;
    int col = 0;
    for (const auto &[key, what] : m.keys) {
      if (waiting && (key == "Enter" || key == "F" || key == "A" || key == "Y")) continue;
      const std::string s = key + "=" + what;
      const int n = board_cells(s);
      if (col && col + n > block) {
        foot.push_back({std::move(row)});
        row = {};
        col = 0;
      }
      row.push_back({col, s});
      col += n + 3;
    }
    if (!row.empty()) foot.push_back({std::move(row)});
    if (!waiting && !m.hint.empty()) {
      hint.push_back(items);
      for (const std::string &line : board_wrap(m.hint, block)) foot.push_back({{{0, line}}, items});
      ++items;
    }
  }

  // With too little room, what can be left out goes in this order (the hint, the paragraphs from the last, the notes
  // from the last), and a line at the body's end says how many lines are not shown.
  std::vector<int> order = hint;
  order.insert(order.end(), paragraphs.rbegin(), paragraphs.rend());
  order.insert(order.end(), notes.rbegin(), notes.rend());
  for (size_t dropped = 0; dropped <= order.size(); ++dropped) {
    std::vector<bool> out(static_cast<size_t>(items), false);
    for (size_t i = 0; i < dropped; ++i) out[static_cast<size_t>(order[i])] = true;
    auto shown = [&](const Line &x) { return x.item < 0 || !out[static_cast<size_t>(x.item)]; };
    int left_out = 0;
    std::vector<Group> b;
    for (const Group &g : body) {
      Group kept;
      for (const Line &x : g)
        if (shown(x))
          kept.push_back(x);
        else
          ++left_out;
      if (!kept.empty()) b.push_back(std::move(kept));
    }
    std::vector<Line> f;
    for (const Line &x : foot)
      if (shown(x))
        f.push_back(x);
      else
        ++left_out;
    if (left_out) {
      const Seg more{0, format(tr(S::kCheckMore), {std::to_string(left_out)})};
      b.push_back(Group{Line{Row{more}}});
    }

    // The head on row 1, the body under it, the foot's last line on the second row from the bottom: a margin of one
    // row above and below.
    const int foot_top = l.grid.rows - kPitch * static_cast<int>(f.size());
    const Spacing *s = nullptr;
    for (const Spacing &k : kSpacings)
      if (body_end(b, k) + 1 <= foot_top) {
        s = &k;
        break;
      }
    if (!s) continue;
    l.fits = block >= kMinBlock;
    l.left_out = left_out;
    int row = 1;
    for (size_t i = 0; i < b.size(); ++i) {
      row += gap_above(*s, i, b.size()) - kPitch + 1;
      for (const Line &x : b[i]) l.lines.emplace_back(row += kPitch, x.row);
    }
    for (size_t i = 0; i < f.size(); ++i) l.lines.emplace_back(foot_top + kPitch * static_cast<int>(i), f[i].row);
    return l;
  }
  return l;  // not even what is always shown has room at this size
}

// The dots' size every one of these screens starts from: 53 columns or more, and 33 rows, enough to stand a set with a
// bad file in it on every second row; on a small screen, where that would leave tiny letters, 30.
int board_scale(int width, int height) {
  const int by_width = width / (53 * kBoardCell);
  const int roomy = std::min(height / (33 * kBoardCell), by_width);
  return roomy >= 4 ? roomy : std::max(1, std::min(height / (30 * kBoardCell), by_width));
}

// A screen that says more than its first size holds is set smaller, to no more than 48 rows (letters still large),
// before anything is left out of it; only when even that holds too little are lines left out, at that size. Smaller
// still only if what is always shown does not fit.
Layout best_layout(int width, int height, const Message &m, bool waiting) {
  const int first = board_scale(width, height);
  const int least = std::min(first, std::max(1, (height + 48 * kBoardCell - 1) / (48 * kBoardCell)));
  Layout l;
  for (int scale = first; scale >= least; --scale) {
    l = lay_out(width, height, scale, m, waiting);
    if (l.fits && l.left_out == 0) return l;
  }
  for (int scale = least; scale >= 1; --scale) {
    l = lay_out(width, height, scale, m, waiting);
    if (l.fits) return l;
  }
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
  for (const auto &[row, segs] : l.lines) put(row, segs);
  pen.draw();
  return l.fits && inside;
}

void draw_board_note(SDL_Renderer *r, Text &text, int width, int height, const Message &m, bool waiting,
                     const std::string &note) {
  // In the head's row, over the head for a moment, the grid's whole width as on its last row before: every other row
  // is a line's or the blank under one, and the rows above and below the head are always blank.
  const Layout l = best_layout(width, height, m, waiting);
  const std::string s = board_elide(note, l.grid.cols);
  const int cell = kBoardCell * l.grid.scale;
  const SDL_FRect clear{static_cast<float>(l.grid.x), static_cast<float>(l.grid.y + cell),
                        static_cast<float>(l.grid.cols * cell), static_cast<float>(cell)};
  SDL_SetRenderDrawColor(r, 0, 0, 0, 255);
  SDL_RenderFillRect(r, &clear);
  BoardPen pen(r, text, l.grid);
  pen.put((l.grid.cols - board_cells(s)) / 2, 1, s, BoardInk::kWhite);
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

void use_pad_keys(Message &m) {
  for (auto &[key, what] : m.keys)
    key = key == "Enter" ? "A" : key == "F" ? "Y" : key == "Tab" ? "X" : key == "Esc" ? "B" : key;
  // Nothing is dropped on a window from a pad (and a handheld's game mode shows no window to drop on).
  if (m.hint == tr(S::kWaitingForSet)) m.hint.clear();
}

Message no_rom_set_message(const std::vector<RomMark> &sets) {
  Message m;
  m.title = tr(S::kNoSetTitle);
  m.games = game_rows(sets, nullptr, RomMark::kMissing);
  m.paragraphs = {tr(S::kNoSetLead), tr(S::kNoSetHow)};
  m.keys = set_keys();
  m.hint = tr(S::kWaitingForSet);
  return m;
}

static std::string inner_line(const std::string &inner) {
  return inner.empty() ? std::string() : format(tr(S::kCheckInner), {inner});
}

Message bad_rom_set_message(const std::string &set_path, const std::vector<RomProblem> &problems,
                            const GameDesc *game, const std::vector<RomMark> &sets, const std::string &inner) {
  Message m;
  const GameDesc &g = game ? *game : default_game();
  m.title = tr(S::kBadSetTitle);
  m.fault = true;
  m.context = set_path;
  m.inner = inner_line(inner);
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
  // Several zips inside: which to take out of it, not a guess between them.
  // A zip is unzipped; from a folder, the set's own zip is chosen.
  const auto several = std::find_if(problems.begin(), problems.end(),
                                    [](const RomProblem &p) { return p.kind == RomProblem::Kind::kSeveralZips; });
  const S lead = several == problems.end() ? S::kBadSetLead
                 : several->folder         ? S::kBadSetSeveralFolderLead
                                           : S::kBadSetSeveralLead;
  m.paragraphs = {format(tr(lead), {title_of(g), g.mame_set})};
  m.keys = set_keys();
  m.hint = tr(S::kDropToRetry);
  return m;
}

Message reading_message(const std::string &set_path, const GameDesc *game, const RomMarks &files,
                        const std::vector<RomMark> &sets, const std::string &inner) {
  Message m;
  m.title = tr(S::kReadingTitle);
  m.context = set_path;
  m.inner = inner_line(inner);
  m.games = game_rows(sets, game, RomMark::kReading);
  if (game)
    for (size_t i = 0; i < files.size(); ++i) m.files.push_back({&game->files[i], files[i], {}});
  m.paragraphs = {tr(S::kReadingLead)};
  return m;
}

}  // namespace rg
