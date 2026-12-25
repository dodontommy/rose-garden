// What the menus are told of the replay board (board.h): the Shared runs page's lists and the run opened, and the
// replays page's Share (ui_board.cpp draws them; app_board.cpp fills this in). Nothing here asks anything: the program
// asks the board only once the page is opened or a share is chosen.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace rg {

// A run as a row shows it. A number not known yet (a run not checked) is -1.
struct BoardRowView {
  std::string code;   // as the board writes it, "ABCD2345"
  std::string name;   // plain text, from a stranger: drawn as text and never read for anything
  std::string state;  // "waiting", "checked" or "failed"
  bool listed = false;
  long long score = -1;
  int stage = -1, continues = -1;
  uint64_t frames = 0;
  std::string day;  // the day it was shared, as shown ("23 Dec 2026")
};

// What a request to the board came to, for a quiet line: under way, failed (in words), switched off with the board's
// own message, or nothing there.
struct BoardAsk {
  bool asking = false;
  bool failed = false;
  bool switched_off = false;
  std::string problem;  // in words, when failed
  std::string message;  // the board's own message when switched off (plain text), or ""
};

struct BoardView {
  // The Shared runs page: the list shown (0 top scores, 1 newest), its rows, and how it stands.
  int list = 0;
  BoardAsk ask;
  std::vector<BoardRowView> rows;
  bool more = false;          // a page after the rows
  bool asking_more = false;   // that page asked for
  // A run opened (by its code, or from a list): being fetched, or its facts once in.
  BoardAsk run_ask;
  bool run_in = false;
  BoardRowView run;
  std::string run_length;    // "4:07"
  bool run_saved = false;    // saved to the player's replays from here
  bool race_making = false;  // its ghost being made for a race
  std::string race_problem;  // why it cannot be raced, or ""
  // The replays page's Share, for the replay `share_for` (an index into UiState::replays): being sent, or its outcome.
  int share_for = -1;
  bool sharing = false;
  bool shared_now = false;      // shared just now: `share_code` is its code, copied to the clipboard
  bool share_failed = false;
  bool share_name_refused = false;  // the board refused the name: the name is asked again
  std::string share_code;
  std::string share_problem;
  bool removing = false;
  std::string remove_problem;
};

}  // namespace rg
