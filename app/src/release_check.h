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

// The Linux release packaging/linux/build.py --package makes beside the program, from one folder:
// <exe dir>/package/RoseGarden-<version>-linux-x86_64.tar.gz and RoseGarden-<version>-linux-x86_64.AppImage.
std::filesystem::path release_tarball(const std::filesystem::path &exe_dir);
std::filesystem::path release_appimage(const std::filesystem::path &exe_dir);

// The folder the build packs the release into: package/ beside the program (program_dir()), and on macOS beside
// RoseGarden.app (the program's own folder there is RoseGarden.app/Contents/Resources).
std::filesystem::path package_dir();

// The Mac release the build makes there (make_release.cmake -DSYSTEM=macos), for `word` "arm64" (Apple Silicon) or
// "x64" (Intel): <package_dir>/RoseGarden-<version>-macos-<word>.zip.
std::filesystem::path release_mac_zip(const std::string &word);

// The names of the files in `zip` (not its folders), sorted, and those of the entries that are symbolic links (a
// Unix mode kept in the zip, as ditto keeps it). Returns what went wrong, or "".
std::string zip_names(const std::filesystem::path &zip, std::vector<std::string> &files,
                      std::vector<std::string> &links);

// The SHA-256 of the file `p`, in lower-case hex: by Windows' own (CNG) hashing on Windows, by the program's own
// (FIPS 180-4) elsewhere. Returns what went wrong, or "".
std::string file_sha256(const std::filesystem::path &p, std::string &hex);

// One entry of a tar file: its path ('/'), its type ('0' a file, '2' a symbolic link, '5' a folder), its mode bits and
// a link's target.
struct TarEntry {
  std::string name;
  char type = '0';
  unsigned mode = 0;
  std::string link;
};

// Unpacks the gzip-compressed tar file `tgz` (ustar, as packaging/linux/package.py writes it) into `to` (emptied
// first), files with their mode bits and links as links. `entries`: every entry, folders too, sorted by name. A name
// that would land outside `to`, an entry of another type or a damaged file is refused. Returns what went wrong, or "".
std::string unpack_tar_gz(const std::filesystem::path &tgz, const std::filesystem::path &to,
                          std::vector<TarEntry> &entries);

// What a Linux program (64-bit ELF) needs to start: the shared libraries it names (DT_NEEDED), its interpreter, and
// the newest glibc symbol version it asks for ("GLIBC_2.35"). Returns what went wrong, or "".
struct ElfNeeds {
  std::vector<std::string> libraries;
  std::string interpreter;
  std::string newest_glibc;
};
std::string elf_needs(const std::filesystem::path &exe, ElfNeeds &out);

// Whether every Linux with glibc has the shared library `soname`: glibc's own (libc.so.6, libm.so.6, the x86-64
// loader...). Anything else must be beside the program.
bool stock_library(const std::string &soname);

// Below 0, 0 or above 0 as glibc version name `a` ("GLIBC_2.34") is older than, the same as or newer than `b`.
int compare_glibc(const std::string &a, const std::string &b);

// The entry of the manifest's start.program the launcher runs from a release whose files are `files`, on Windows or
// on Linux and macOS (the launcher's guide, "start"): of the entries in the release, the first made for that system (a
// .exe, .cmd or .bat on Windows, any other elsewhere), else the first in it. A Mac app's entry (RoseGarden.app) is in
// the release when files inside it are. `appimage`: the release is an AppImage, which an .AppImage entry finds under
// any name (and starts its AppRun, unpacked). "" when no entry is in it.
std::string launcher_program(const json::Value &manifest, const std::vector<std::string> &files, bool windows,
                             bool appimage);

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

// Runs `exe` with `args` as run_program does, in this process's folder and environment, and keeps what it printed
// (its standard output and error together, at most a megabyte) in `output`: the self-test's way of asking the
// system's own tools (macOS's codesign, lipo, otool, plutil, ditto). Returns its exit code, or -1 with `error` said;
// on Windows, -1 (it asks no tool there).
int program_output(const std::filesystem::path &exe, const std::vector<std::string> &args, int seconds,
                   std::string &output, std::string &error);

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
