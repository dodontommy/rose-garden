// The player's ROM set, as a zip or a folder. Which game it is comes from its contents (the files' CRC-32s, else
// their names and sizes) against the descriptor table (games.h); then every file of that game is found by name and
// checked by size and CRC-32 against MAME 0.289's cv1k.cpp.
#pragma once
#include <cstdint>
#include <filesystem>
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
  };
  std::string file;
  Kind kind = Kind::kMissing;
  uint64_t size = 0, expected = 0;
  std::string other, game_en, game_ja, detail;
};

// The files as they are stored (not yet byte-swapped), in the descriptor's order.
struct RomFiles {
  std::vector<uint8_t> data[4];
};

struct RomSetResult {
  const GameDesc *game = nullptr;    // what the set was taken for (the closest match; Ibara when nothing matches)
  std::vector<RomProblem> problems;  // empty when the set is good
  RomFiles files;                    // filled only when the set is good
};

// Reads and checks the set at `path` (a .zip file or a folder). Never throws. With `want` (the set was offered to
// that game's card, or named for it), the set is checked as that game's, file by file; when its files are another
// game's, a first problem (kSetOfOtherGame, for the set itself) says whose.
RomSetResult read_rom_set(const std::filesystem::path &path, const GameDesc *want = nullptr);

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
