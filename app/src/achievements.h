// Achievements and leaderboards through Recomp Achievements (github.com/elripalda/RecompAchievements, built from
// source with the program; docs/spec/launcher.md, "Achievements and leaderboards").
//
// The tracker (ach_tracker.h) watches every board frame. What it reports is passed on only from a plain credit: not
// in a replay, not after a state is loaded, not in slow motion or frame advance (the credit's casual flag), and never
// in the attract demo (no credit is on). The library's own casual calls are never made: they would make the whole
// session casual with no way back, where the program's casual flag is per credit.
//
// The program reports in one of three ways, chosen by the environment at start, as the library chooses:
// - Started by RecompLauncher (RL_SESSION set): to the launcher over its pipe, and only while the game on the board is
//   the session's: the one the launcher started the program for (--play, a game's `args` in recomplauncher.json). The
//   launcher opens one achievements session for the tile it started, for the whole run, and its lists share event
//   names and board numbers, so another game's events would count as the session game's. With another game on the
//   board nothing is sent (no event, no leaderboard value, no rl_ach_set_info with its id), and with no --play nothing
//   at all. The library is started once, for the session game's list.
// - RL_ACH_TEST set and no RL_SESSION: the library's Test Mode, which writes every message to its log
//   (RL_ACH_TEST_LOG) and checks the events against the list RL_ACH_TEST names.
// - Neither: nothing is sent and nothing is written; the program plays exactly as without the library.
// When it reports, what this player earned and their best scores are kept in <data>/<game>/saves/records.json too,
// where the Records page reads them, in or out of the launcher.
#pragma once
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "ach_list.h"
#include "ach_tracker.h"
#include "records_view.h"

namespace ibara {
class Machine;
}

namespace rg {

// The self-test's starts for the achievements (ach_selftest.cpp): outside the launcher, a credit in the library's
// Test Mode, the Records page with a replay watched, and a credit player 2 plays alone.
constexpr int kAchOffSelftestPhase = 22, kAchPlaySelftestPhase = 23, kAchRecordsSelftestPhase = 24,
              kAchPlayer2SelftestPhase = 25;

// What a player earned and their best scores, as <data>/<game>/saves/records.json keeps them.
struct AchRecords {
  std::map<uint32_t, std::string> earned;  // achievement id -> when it was earned (local, YYYY-MM-DDTHH:MM:SS)
  std::map<uint32_t, int64_t> best;        // leaderboard id -> the best value sent
  std::map<uint32_t, int64_t> last;        // leaderboard id -> the last value sent
};
std::filesystem::path ach_records_file(const std::filesystem::path &data, const std::string &game_id);
// Reads the file; a missing or unreadable one gives empty records (and `problem` says why, when it was unreadable).
AchRecords load_ach_records(const std::filesystem::path &file, std::string *problem = nullptr);
// Writes it whole (through a temporary file). Returns an error text, or empty.
std::string save_ach_records(const std::filesystem::path &file, const std::string &list_game, const AchRecords &r);

class Achievements {
 public:
  enum class Mode { kOff, kLauncher, kTest };
  ~Achievements();
  // Reads the environment (once, at start): how this run reports. `data`: the data folder; `session_game`: the game
  // the command line names (--play), or empty.
  void open(const std::filesystem::path &data, const std::string &session_game);
  // A board for `game_id` powered on (a player's or a replay's): the tracker starts again, and the library is told
  // the game when it has a list.
  void board(const std::string &game_id);
  // A state loaded or a replay begun on the same game: the tracker forgets the credit it followed.
  void forget();
  // After each board frame. `counts`: a plain credit's frame (the caller's casual flag clear, no replay playing).
  void after_frame(const ibara::Machine &m, bool counts);
  // The library let go (before the program ends).
  void close();

  Mode mode() const { return mode_; }
  bool reporting() const { return mode_ != Mode::kOff; }
  // Started by the launcher: the game whose achievements this session counts (--play), or empty for none.
  const std::string &session_game() const { return session_; }
  // What `game_id` earns is sent: outside the launcher whenever it reports; in it, only for the session's game.
  bool counts_for(const std::string &game_id) const {
    return mode_ == Mode::kTest || (mode_ == Mode::kLauncher && !session_.empty() && game_id == session_);
  }
  // Started by the launcher, and `game_id` is not the session's game: what it earns is not sent (the player is told).
  bool other_game(const std::string &game_id) const { return mode_ == Mode::kLauncher && !counts_for(game_id); }
  const AchTracker &tracker() const { return tracker_; }
  // The Records page's facts for `game_id`: its list beside the program, and what records.json keeps.
  RecordsView view(const std::string &game_id) const;
  const AchList &list() const { return list_; }
  // What happened in the frames run since the board began, and what of it was reported (events on the list fired,
  // leaderboard values sent): the self-test's view.
  const std::vector<AchHappening> &happened() const { return happened_; }
  const std::vector<AchHappening> &reported() const { return reported_; }
  // Every game id rl_ach_set_info was given in this run, in order.
  const std::vector<std::string> &info_sent() const { return info_sent_; }
  void clear_history() {
    happened_.clear();
    reported_.clear();
  }

 private:
  void report(const AchHappening &h);

  Mode mode_ = Mode::kOff;
  std::filesystem::path data_;
  std::string game_;
  AchList list_;
  AchTracker tracker_;
  bool lib_on_ = false;
  std::string lib_game_;  // the list's game the library was started for
  std::string session_;   // the launcher's session game (--play), in launcher mode
  std::vector<std::string> info_sent_;
  std::vector<AchHappening> frame_, happened_, reported_;
};

}  // namespace rg
