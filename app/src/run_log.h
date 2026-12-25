// The program's log file, for a player to send with a report (README.md, "The log file"):
//
//   {data}/rose-garden.log       this start's, begun anew at each start
//   {data}/rose-garden.old.log   the start before's; no older one is kept
//
// Plain English lines, each with the seconds since the start: what the program is and runs on, each stage of the start
// as it is reached (so a start that failed ends on how far it got), the ROM check, every warning and error the program
// prints on stderr (which still go there too), a crash, and a clean exit. Each line is written to the file as it is
// said, so a crash loses none of them. A line said again straight after itself is counted rather than written again,
// and the file stops growing at 1 MB with a line that says so. Nothing per frame: a game playing never waits on it.
//
// Private things stay out of it: the player's home folder is written as ~ wherever a path is, and their user and
// computer names nowhere. The program never sends it anywhere: the player attaches it to a report if they choose. (What
// the program does send, and when, is README.md's "What goes over the network": the update check and the replay board.)
//
// Without a data folder, or with one that cannot be written, the program goes on without a log and says so on stderr.
#pragma once
#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace rg::runlog {

constexpr const char *kFileName = "rose-garden.log";
constexpr const char *kOldFileName = "rose-garden.old.log";
constexpr size_t kLimit = 1024 * 1024;  // the file stops growing here

// Begins {data}/rose-garden.log for a start, the one there before kept as rose-garden.old.log (and the one that was
// that, dropped), with the lines that say what the program is and what it runs on. A log already open is ended first.
// Returns "" or why there is no log, which it says on stderr too; the program goes on without one.
std::string open(const std::filesystem::path &data_dir);
// Ends the file: a line counted as said again is settled, then `last` is written if given. Nothing is written after
// it until open().
void close(const std::string &last = {});
bool is_open();
// The log being written, or empty.
std::filesystem::path file();
// Why the last open() made no log, or "".
std::string open_problem();

// A line (home folder as ~, user and computer names out).
void line(const std::string &text);
// A line that ends the log (an error that stops the program): written even once the log is full, within its limit.
void end_line(const std::string &text);
// A warning or an error: "RoseGarden: <text>" on stderr as before, and in the log as "warning: <text>"/"error: <text>".
void warn(const std::string &text);
void error(const std::string &text);
// A stage of the start reached: "start: <what>". `key` (settings, window, renderer, sound, menus, game, picture) is
// remembered as how far the start got (a crash line says it) and is what --selftest-child crash-* stops at.
void stage(const char *key, const std::string &what);
// The key of the last stage reached by this start ("" before the first), whether or not there is a file.
std::string last_stage();
// Forgets the stages: a new start in the same process (the self-test's) begins from none.
void reset_stages();

// A path as the log shows it: UTF-8, the home folder as ~, user and computer names out.
std::string shown(const std::filesystem::path &p);
// Text with the home folder as ~ and the user's and the computer's names out (each whole word, as <user> and
// <computer>).
std::string scrub(const std::string &text);
// The names that must never be in the log: the user's (as the system and the environment say it) and the computer's.
std::vector<std::string> private_names();
// The home folder as the log knows it (what it writes as ~), as UTF-8; empty when there is none.
std::string home_folder();

// Copies what the process prints on stderr into the log, once a process (main calls it first): stderr goes through a
// pipe whose every line a thread of its own passes on to the stderr there was, as before, and writes in the open log
// as "printed on stderr: <line>" (the machine's own warnings, which runner/ prints there; the program's own warnings
// and SDL's are in the log already and not written twice). Without a pipe, stderr stays as it was.
void capture_stderr();
// Waits (a moment at most) until every line printed on stderr so far has been passed on and logged. close() and the
// process's exit call it.
void drain_stderr();

// Puts the crash handlers in place, once a process: an exception that ends the program (App::run says it), a call of
// std::terminate, and an unhandled exception (Windows) or a fatal signal (elsewhere), each with its code and the
// address as an offset in its module, and the stage the start had reached. Each handler writes its line with what is
// safe in one (a write to the open file), then lets the system's own crash handling go on.
void install_crash_handlers();
// Remembers the modules loaded now (their names and where they lie), for a crash's address: called at each stage, so
// those loaded since the last (SDL's back ends) are known too. Not in a handler.
void note_modules();

// The self-test's crash on purpose (--selftest-child crash-KIND, app_selftest.cpp): at the stage `key`, `kind` happens
// ("fault": a write through a null pointer, "terminate": std::terminate, "exception": an exception out of the start).
// The system's error dialog is turned off for this process first (the self-test shows no window).
void arm_test_crash(const std::string &kind, const std::string &key);

}  // namespace rg::runlog
