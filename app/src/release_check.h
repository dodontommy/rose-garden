// The release (packaging/make_release.cmake) as the self-test checks it (selftest_packaging.cpp): the zip the build
// made, unpacked; the program's imports; its folder made read-only while the unpacked program runs from it; and
// RecompLauncher's manifest read the way the launcher reads it, against this program's games and command line.
#pragma once
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "json.h"

namespace rg {

struct Options;  // app.h

// The zip the build makes beside the program: <exe dir>/package/RoseGarden-<version>-windows-x64.zip.
std::filesystem::path release_zip(const std::filesystem::path &exe_dir);

// The SHA-256 of the file `p`, in lower-case hex, by Windows' own (CNG) hashing. Returns what went wrong, or "".
std::string file_sha256(const std::filesystem::path &p, std::string &hex);

// Unpacks `zip` into `to` (emptied first). `names`: every file in it, folders joined with '/'. Returns what went
// wrong, or "".
std::string unpack_zip(const std::filesystem::path &zip, const std::filesystem::path &to, std::vector<std::string> &names);

// The DLLs a Windows program names in its import table. Returns what went wrong, or "".
std::string pe_imports(const std::filesystem::path &exe, std::vector<std::string> &dlls);

// Whether Windows itself has the DLL `name` (its system folder, or an API set such as api-ms-win-crt-*).
bool system_dll(const std::string &name);

// Every file and folder under `dir`, by its path from `dir` ('/'): its size and last change (-1 for a folder).
struct FileFacts {
  int64_t size = 0, time = 0;
  bool operator==(const FileFacts &) const = default;
};
std::map<std::string, FileFacts> snapshot(const std::filesystem::path &dir);

// A folder in which this user can make and change nothing (as Program Files is for a player), until unlock(). While
// it is locked, this process's backup and restore privileges are off (an elevated process has them on, and with them
// Windows lets CreateDirectory past the folder's access list), so this process and what it starts meet the folder
// as a player's program would; unlock() turns back on those it turned off.
class ReadOnlyFolder {
 public:
  ReadOnlyFolder() = default;
  ReadOnlyFolder(const ReadOnlyFolder &) = delete;
  ReadOnlyFolder &operator=(const ReadOnlyFolder &) = delete;
  ~ReadOnlyFolder() { unlock(); }
  std::string lock(const std::filesystem::path &dir);  // what went wrong, or ""
  std::string unlock();

 private:
  std::filesystem::path dir_;
  void *old_sd_ = nullptr;  // the folder's security descriptor before (its DACL is put back)
  void *old_dacl_ = nullptr;
  std::vector<std::wstring> privileges_off_;  // the privileges lock() turned off
};

// Runs `exe` with `args`, in the folder `cwd`, with this process's environment and `env` (which replaces a variable
// of the same name; an empty value removes it); no window, below normal priority. Waits at most `seconds`. Returns
// its exit code, or -1 with `error` said.
int run_program(const std::filesystem::path &exe, const std::vector<std::string> &args,
                const std::filesystem::path &cwd, const std::vector<std::pair<std::string, std::string>> &env,
                int seconds, std::string &error);

// The file of this program, running (the self-test starts it again).
std::filesystem::path this_program();

// The arguments the launcher gives the program for `game` (its Play on that game's tile): start.args, then the game's
// args; with no game (""), its Play on the release itself: start.args alone. Each with {install}, {data} and
// {input:<id>} filled in from `inputs`. An argument naming an input not given is left out whole, as the launcher
// leaves it (SETUP-INPUTS.md).
std::vector<std::string> launcher_args(const json::Value &manifest, const std::string &game,
                                       const std::filesystem::path &install, const std::filesystem::path &data,
                                       const std::map<std::string, std::filesystem::path> &inputs);

// `args` read by the program's own parser into `o`: what it refuses, or "". `line`: the arguments, for a message.
std::string read_as_program(const std::vector<std::string> &args, Options &o, std::string &line);

// What is wrong with the manifest for this program, beyond its schema: the games it lists against the program's
// table, each game's own ROM set input and its words, what it calls saves (the settings file; each game's EEPROM and
// replays) against where the program keeps them, and the command lines Play gives, on the release itself and on each
// game's tile, read by the program's own parser. Each problem in words; empty when right.
std::vector<std::string> manifest_problems(const json::Value &manifest);

}  // namespace rg
