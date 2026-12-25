// The game's page in RecompLauncher (recomplauncher.json: `config`, `settings`, and `dumps` on each ROM set's input;
// docs/notes/findings.md, "The launcher's page"). The launcher shows the settings a player sets once and edits
// settings.toml for them while the program is not running, line by line, keeping comments, order and other keys; a
// key in a table is named `display/window`, and a value is written as given (a TOML string with its quotes). A copy
// of a ROM set whose whole zip matches one of `dumps` is marked as verified there; any other still works, checked by
// the program as before (romset.h).
//
// What the page offers is what the program's own Settings offer, in the same words, order and groups (the tabs);
// every choice's value, every slider's limits and every default are the program's own (settings.h). The self-test
// holds the manifest against the program (manifest-valid, and the group `launcher-settings`), so a setting changed
// later cannot leave the page behind.
#pragma once
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "json.h"

namespace rg {

// settings.toml's values by the launcher's key ("display/window" for `window` in [display]), each as written (a string
// with its quotes, a comment after it left out): what the launcher reads to show which choice is set.
std::map<std::string, std::string> launcher_values(const std::string &toml_text);

// `text` with the launcher's `key` set to `value`, the way RecompLauncher edits the file: line by line, the line ends
// it has (CRLF or LF), comments, order and the other keys kept; a key not there is added after the last line of its
// table, a table not there at the end of the file. `keep_comment`: the comment after the old value stays on its line.
std::string launcher_edit(const std::string &text, const std::string &key, const std::string &value, bool keep_comment);

// One setting of the page as the program offers it: what the manifest's row must say.
struct LauncherRow {
  std::string id, key;     // the row's id, and the key it sets ("display/window")
  std::string label;       // the program's words for it (English)
  std::string group;       // its tab's name
  bool advanced = false;
  bool slider = false;
  int lo = 0, hi = 0, step = 0;      // a slider's limits (settings.h)
  std::vector<std::string> values;   // a choice's values, as written in the file; the program's, all it offers
  std::vector<std::string> labels;   // their words
  std::string fallback;              // the default, as written
};

// The page's rows, in their order: the program's settings for it, their values and defaults taken from the program
// itself (settings.h; a whole number's values found by reading the program's own file of each). Needs the program's
// words loaded (load_languages): they are loaded from beside the program when they are not.
std::vector<LauncherRow> launcher_rows();

// What is wrong with the manifest's page for this program: its `config` (the one TOML file, {data}/settings.toml), its
// `settings` against launcher_rows (ids, order, words, groups, choices, slider limits, defaults; each help one plain
// sentence), each value read by the program from a file as meant and written back the same, a slider's ends where the
// program's own are, and each ROM set input's `dumps` (one, named to read well after "Matches the verified"). Each
// problem in words; empty when right.
std::vector<std::string> launcher_page_problems(const json::Value &manifest);

// A file's size and CRC-32, whole, and whether it is a TorrentZip (its comment TORRENTZIPPED-<the CRC-32 of its
// central directory>, which is checked): the same bytes for everyone with the same files. `error`: what went wrong.
struct ZipWhole {
  uint64_t size = 0;
  uint32_t crc = 0;
  bool torrentzip = false;
  std::string error;
};
ZipWhole zip_whole(const std::filesystem::path &file);

}  // namespace rg
