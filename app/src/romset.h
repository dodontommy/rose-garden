// The player's ROM set, as a zip or a folder. Which game it is comes from its contents (the files' CRC-32s, else
// their names and sizes) against the descriptor table (games.h); then every file of that game is found by name and
// checked by size and CRC-32 against MAME 0.289's cv1k.cpp.
#pragma once
#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "games.h"
#include "strings.h"

namespace rg {

// One thing wrong with the set: the file it concerns (or the set itself), what is wrong, and the details the
// sentence needs. Turned into words, in the player's language, by describe().
struct RomProblem {
  enum class Kind {
    kNotFound,       // the path does not exist
    kNotZip,         // a file that is not a zip
    kMissing,        // no file of that name
    kMissingOther,   // no file of that name, but `other` from `game` is there in its place
    kWrongSize,      // `size` bytes, `expected` wanted
    kOtherGame,      // its CRC-32 is `game`'s
    kBadCrc,         // damaged or another version: `crc`, `expected`
    kZipDamaged,     // does not unpack to the CRC-32 the zip gives
    kUnpackFailed,   // `detail` says why
    kOpenFailed,
    kReadFailed,
    kLaterGame,      // the whole set is `game`, which a later release plays
    kSetOfOtherGame, // the whole set is `game`'s, offered for the game whose id is `other` (its card)
    kSeveralZips,    // no set's files, but `size` zips inside (named in `detail`): none is guessed
    kInnerUnreadable,  // no set's files, and the one zip inside (`other`) cannot be opened as a zip
  };
  std::string file;
  Kind kind = Kind::kMissing;
  uint64_t size = 0, expected = 0;
  std::string other, game_en, game_ja, detail;
  bool folder = false;  // kSeveralZips: the set given is a folder (it is not unzipped: a zip in it is chosen)
};

// The files as they are stored (not yet byte-swapped), in the descriptor's order.
struct RomFiles {
  std::vector<uint8_t> data[4];
};

// How a file of the set stands, or a game's set as a whole, as the ROM check shows it (screens.h).
enum class RomMark { kUnread, kReading, kOk, kMissing, kBad };
using RomMarks = std::array<RomMark, 4>;  // in the descriptor's order

// Told how the set's files stand before each one is read, and once after the last; `inner` as RomSetResult has it.
using RomProgress = std::function<void(const GameDesc &, const RomMarks &, const std::string &inner)>;

struct RomSetResult {
  const GameDesc *game = nullptr;    // what the set was taken for (the closest match; Ibara when nothing matches)
  std::vector<RomProblem> problems;  // empty when the set is good
  RomFiles files;                    // filled only when the set is good
  std::string inner;                 // the zip inside the one given that was read as the set ("roms/x.zip"), or ""
};

// Reads and checks the set at `path` (a .zip file or a folder). Never throws. With `want` (the set was offered to
// that game's card, or named for it), the set is checked as that game's, file by file; when its files are another
// game's, a first problem (kSetOfOtherGame, for the set itself) says whose. `progress` hears of each file as it is
// read. A zip or folder holding none of a set's files but exactly one zip, at any depth, is read as that zip (held in
// memory, nothing written); one holding several is refused (kSeveralZips), naming them.
RomSetResult read_rom_set(const std::filesystem::path &path, const GameDesc *want = nullptr,
                          const RomProgress &progress = {});

// How `game`'s files stand after a check that found `problems`: all unread when the set itself could not be read.
RomMarks rom_marks(const GameDesc &game, const std::vector<RomProblem> &problems);
// The problem as the ROM check notes it under the file (or the set), whose name, mark, size and CRC-32 it shows
// already: "Found 1,000 bytes". Empty when the mark says it all.
std::string check_note(const RomProblem &p);
// 1,234,567, and a CRC-32 as eight hex digits.
std::string grouped(uint64_t n);
std::string hex8(uint64_t v);

// The problem saying the set is another game's, or null.
const RomProblem *other_game_problem(const std::vector<RomProblem> &problems);
// That in one sentence for a headline, in the language in use: "That is the ROM set for Ibara (MAME ibara). Ibara
// Kuro Black Label needs the MAME ibarablk set."
std::string describe_other_game(const RomProblem &p);

// The problem in words, in the language in use: "is missing", "is 1,000 bytes; it should be 2,097,152".
std::string describe(const RomProblem &p);
// One line for each problem, for stderr (in English): "  <file>: <what>".
std::string describe(const std::vector<RomProblem> &problems);

}  // namespace rg
