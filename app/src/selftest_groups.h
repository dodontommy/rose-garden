// The self-test's groups (app/selftest-groups.txt) and their starts' phases. Each group's file registers what the group
// runs (selftest_group) and the steps of its starts (selftest_steps), so a group added touches its own file and the
// lists in app/*.txt alone; run_selftest (app_selftest.cpp) runs what was registered.
//
// A group's steps in a file of its own, seeing all the App holds:
//
//   namespace { struct MyGroup; }  // a tag of the group's own
//   template <> void App::group_steps<MyGroup>() { ... st_->script.push_back(...) ... }
//   namespace {
//   [[maybe_unused]] const bool kGroupSteps = selftest_steps([](int p) { return p == kMyPhase; }, &App::group_steps<MyGroup>);
//   [[maybe_unused]] const bool kGroup = selftest_group("my-group", 420, [](SelftestRun &r) {
//     r.guided_start(kMyPhase, "selftest-my-group");
//   });
//   }  // namespace
//
// A phase is a number of the start's own: one not taken below nor in another group's file.
#pragma once
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "app.h"

namespace rg {

// What the self-test's starts share (app_selftest.cpp): the steps reported so far and what one start leaves for the
// next to check.
struct SelftestLog {
  struct Step {
    std::string name;
    bool ok = false;
    std::string shot;  // file name in OUT, or empty
    std::string note;
  };
  std::filesystem::path out;
  std::vector<Step> steps;
  // Why a start could not begin: no window, no renderer, no SDL (App::init_sdl). The first one is kept; the self-test
  // then ends non-zero and prints it, so a run that tested nothing never looks well.
  std::string start_error;
  // The last start was stopped by its time limit (App::selftest_tick), rather than ending by itself.
  bool last_start_stopped = false;
  std::optional<Eeprom> saved_at_exit;  // the EEPROM the first start saved as it ended
  int volume_written = -1;              // the master volume the first start set and wrote
  bool first_start_per_game = false;    // its EEPROM in <data>/ibara/saves and not in <data>/saves
  // rebind-persists: what the first start saw of its rebinding in play (the second start reads it back).
  bool rebind_drives_port = false;
  std::string rebind_note;
  // casual-flag: what the first start saw (the second start adds a fresh credit of its own).
  bool casual_after_load = false, casual_before_load = true, casual_replay_marked = false, casual_after_quit = true;
  std::string casual_note;
  std::filesystem::path first_replay;  // the replay the first start's credit left
  bool replays_empty_shown = false;    // the first start showed the empty Replays page before its credit
  // title-games-entry: the first start, which holds one game's set, chose the title menu's Games entry.
  bool one_set_games = false;
  std::string one_set_note;
  std::string start_line;  // start-args-open-select: the command line its start was given
  std::filesystem::path pick_set;  // the set chosen on the no-set screen (the start with no set given)
  // rom-check-rows: the pictures of the screens before a ROM set measured for lines closer than a whole row, the first
  // start's damaged-set and many-problems screens among them (the start with no set given reports the step).
  int rows_pictures = 0, rows_good = 0;
  int rows_closest = -1;  // the least dark between two lines seen, in eighths of a row
  std::string rows_wrong;
  bool rows_damaged = false, rows_many = false;
};

// What run_selftest gives a group.
struct SelftestRun {
  SelftestLog &log;
  const Options &options;
  // The group `base`'s folder, where Ibara's art is cut once for every group after it (each copies it, so it is not
  // cut again); the first start's own (the group `first-starts`); the file where the first start leaves what
  // title-games-entry (the group `select`) needs of it.
  std::filesystem::path art, first, one_set;
  // A settings file with the guide done.
  Settings guided;
  // A start: a new App in `phase` on the data folder `data`, with --game's set or none. Returns its exit code.
  std::function<int(int phase, std::filesystem::path data, bool with_game)> start;
  // A folder of its own inside --data, made fresh; and one with the art cut in `from` in it.
  std::function<std::filesystem::path(const char *name)> fresh;
  std::function<std::filesystem::path(const std::filesystem::path &from, const char *name)> with_art_from;
  // A start with a factory-fresh EEPROM (as the scenarios' runs), the guide done, the art at hand.
  std::function<void(int phase, const char *name)> guided_start;
  // A start of the groups `base` and `first-starts` that failed: its exit code, which ends the run.
  int failed_start = 0;
};

// Registers a group, before main: its name as app/selftest-groups.txt has it, its place in a run of every group in one
// process (`rank`: the lower first, each after the groups it needs), and what it runs. Returns true.
bool selftest_group(const char *name, int rank, void (*run)(SelftestRun &));
// Registers the steps of a start: App::selftest_begin adds them, after its own, for each phase `has` holds for. `add`:
// App::group_steps of a tag of the group's own. Returns true.
bool selftest_steps(bool (*has)(int phase), void (App::*add)());
// The steps registered for the start `app` in `phase` (App::selftest_begin).
void add_registered_steps(App &app, int phase);

// The self-test: every start it makes, then OUT/selftest.json. Returns the exit code.
int run_selftest(const Options &options);
// The group `base`'s one start: Ibara's art cut and kept, for every other group to copy (selftest_first_starts.cpp).
constexpr int kArtSelftestPhase = 50;
// The packaging self-test (selftest_packaging.cpp), after the other starts: --play and --rom as the launcher gives
// them, no game named, the data folder chosen each way. `first`: the folder Ibara's art is copied from rather than
// cut again (the group `base`'s).
void packaging_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first);
// The group `release` (selftest_packaging.cpp): the release the build packed, its manifest and files, and its
// program started as the launcher starts it: the zip on Windows, the tarball and the AppImage on Linux. Runs with no
// ROM set too (then each unpacked program is started with none).
void release_selftests(SelftestLog &log, const Options &options);
// Ibara Kuro Black Label's self-test (selftest_blk.cpp), after those: its starts when ROSEGARDEN_SELFTEST_ROMS holds
// ibarablk.zip, else its steps reported skipped.
void blk_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first);
// Pink Sweets' self-test (selftest_pink.cpp), after those: its starts when ROSEGARDEN_SELFTEST_ROMS holds
// pinkswts.zip, else its steps reported skipped.
void pink_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first);
// The achievements' starts (ach_selftest.cpp), one a group (`phase`): outside the launcher, then three in the library's
// Test Mode. `first`: the folder Ibara's art is copied from.
void ach_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first, int phase);
// The sound's level (loudness_selftest.cpp), after those: a start for each game whose set is at hand.
constexpr int kLoudnessSelftestPhase = 26;
void loudness_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first);
// The game select (selftest_select.cpp), last: the launcher's Play on the release itself, the Games entry of each
// game's title menu, and the three cards measured. `first`: the folder Ibara's art is copied from.
constexpr int kStartArgsSelftestPhase = 27, kGamesEntrySelftestPhase = 28, kBadSetSelftestPhase = 29;
void select_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first);
// The boss and score pace gadgets (gadgets_versus_selftest.cpp), after the achievements': two starts of Ibara. `first`:
// the folder Ibara's art is copied from. `only`: one of the two.
constexpr int kBossSelftestPhase = 30, kPaceSelftestPhase = 31;
void versus_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first, int only = 0);
// Each game's own gadgets (games_gadgets_selftest.cpp), after the games' own starts: Ibara's rank gauge, then a start of
// Black Label and one of Pink Sweets where ROSEGARDEN_SELFTEST_ROMS holds the set, else that step reported skipped.
constexpr int kRankGaugeSelftestPhase = 32, kBlkGadgetsSelftestPhase = 33, kPinkGadgetsSelftestPhase = 34;
void games_gadget_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first, int only = 0);
// Black Label's and Pink Sweets' achievements (games_ach_selftest.cpp): two starts each where ROSEGARDEN_SELFTEST_ROMS
// holds the set (and one more of Pink Sweets, for its endless ships), else its step reported skipped. `only`: the start,
// a group each.
constexpr int kBlkAchPlainSelftestPhase = 35, kBlkAchSelftestPhase = 36, kPinkAchPlainSelftestPhase = 37,
              kPinkAchSelftestPhase = 38, kPinkAchSixSelftestPhase = 39;
void games_ach_selftests(SelftestLog &log, const Options &options, int only);
// The launcher's session (ach_session_selftest.cpp), after those: started for one game with RL_SESSION naming a pipe the
// self-test serves as the launcher, or with no game named (`phase`: which start, a group each); where
// ROSEGARDEN_SELFTEST_ROMS holds the other games' sets, else its steps reported skipped. `first`: the folder Ibara's art
// is copied from.
constexpr int kSessionSelftestFirst = 42, kSessionSelftestLast = 45;
void session_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first, int phase);
// zip-in-zip (selftest_zip.cpp), after the game select's: the self-test's own set wrapped in a zip or a folder, dropped
// on the no-set screen, then each loaded again on a start of its own from settings.toml. `first`: the folder Ibara's
// art is copied from.
constexpr int kZipSelftestPhase = 40, kZipAgainSelftestPhase = 41;
void zip_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first);
// The drop order's panel (drop_selftest.cpp), a group for each of these: a credit to stage 1's boss of Ibara, of Black
// Label and of Pink Sweets (each other game's where ROSEGARDEN_SELFTEST_ROMS holds its set, else its step reported
// skipped), and a start for each game's owner's replay where one is found (else that game reported skipped). `phase`:
// which. `first`: the folder Ibara's art is copied from (the group `base`'s; the other games' from their groups' folders).
constexpr int kDropIbaraSelftestPhase = 46, kDropReplaySelftestPhase = 47, kDropBlkSelftestPhase = 48,
              kDropPinkSelftestPhase = 49;
void drop_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first, int phase);
// The CPU engines (engine_selftest.cpp): the group `engine-same` (each game's credit on the interpreter and on the
// recompiler, the machine alone, no start) and the group `engine-fallback` (three starts: executable memory refused,
// not refused, and cpu_engine = "interpreter"; phases 51 to 53). `first`: the folder Ibara's art is copied from.
void engine_same_selftests(SelftestLog &log, const Options &options);
void engine_fallback_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first);
// The rank story (rank_story_selftest.cpp), the group `rank-story`: each game's scripted credit, its sums and its
// replay; the machine alone, no start.
void rank_story_selftests(SelftestLog &log, const Options &options);
// The ghost (ghost_selftest.cpp), the group `ghost`: boards alone, no start. Each game's two credits as replays, their
// tracks made on worker threads, each credit followed against the first's; and a thousand made-up files refused.
void ghost_selftests(SelftestLog &log, const Options &options);
// The group `ghost-again`: one board, Ibara, two credits one after the other (the first not continued); the track of
// the replay of both, and the ghost followed through both.
void ghost_again_selftests(SelftestLog &log, const Options &options);
// The museum's engine (museum_selftest.cpp), one game a group (`museum` Ibara, `museum-blk`, `museum-pink`): the
// game's catalogue made by the museum's job, the machine alone, no start; checked, and ten of it against what the game
// draws and plays.
void museum_selftests(SelftestLog &log, const Options &options, const std::string &game_id);
// The screen picker (selftest_screens.cpp), the group `screen-picker`: two starts on made-up screens (their window stays
// hidden and is only asked for): one on a remembered screen of two of the same name, with the Screen row, choices kept,
// answered and run out, every window mode, a credit whose screen is pulled out and one whose size changes; then one
// whose remembered screen is not connected. `first`: the folder Ibara's art is copied from.
constexpr int kScreenSelftestPhase = 60, kScreenMissingSelftestPhase = 61;
void screen_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first);
// The upright screen (selftest_tall.cpp), the groups `tall`, `tall-blk` and `tall-pink`: a start of each game on a
// display taller than wide, every page and the game with its gadgets measured (`phase`: which game's). `first`: the
// folder Ibara's art is copied from; the other games' come from their groups' folders.
constexpr int kTallSelftestPhase = 70, kTallBlkSelftestPhase = 71, kTallPinkSelftestPhase = 72;
void tall_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first, int phase);
// This process was started by the release-zip-contents step, from the unpacked release, for one start of its own.
bool selftest_release_child();
// This process was started by the portable-paths step (selftest_packaging.cpp), from another working folder and with
// no ROM set, for one start of its own (this phase) that reports where its files are. Far from the other phases'
// numbers (the next-drop steps' are 46 to 49, the art's 50), which other tasks add to one after another.
constexpr int kPathsSelftestPhase = 90;
bool selftest_paths_child();
// The log file's self-test (log_selftest.cpp): the group `log` (`crash` false: log-start, log-rom-refused, log-kept,
// log-no-folder) or `log-crash`. Its starts: to the first picture and out (kLogSelftestPhase), the same with a data
// folder that cannot be written (kLogNoFolderSelftestPhase).
constexpr int kLogSelftestPhase = 91, kLogNoFolderSelftestPhase = 92;
void log_selftests(SelftestLog &log, const Options &options, bool crash);
// This process is a start the log's self-test made (--selftest-child): its one start. Returns its exit code.
int log_selftest_child(SelftestLog &log, const Options &options);

}  // namespace rg
