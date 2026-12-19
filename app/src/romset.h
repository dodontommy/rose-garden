// The player's ROM set: MAME's `ibara`, as a zip or a folder. Every file is found by name and checked by size and
// CRC-32 against MAME 0.289's ROM_START( ibara ) (src/mame/cave/cv1k.cpp).
#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace rg {

// One thing wrong with the set: the file it concerns (or the set itself) and what is wrong, in a few words.
struct RomProblem {
  std::string file;
  std::string what;
};

// The four files as they are stored (not yet byte-swapped), in the order ibara_u4, u2, u23, u24.
struct RomFiles {
  std::vector<uint8_t> data[4];
};

struct RomSetResult {
  std::vector<RomProblem> problems;  // empty when the set is good
  RomFiles files;                    // filled only when the set is good
};

// The names MAME gives the files, in RomFiles order.
extern const char *const kRomNames[4];

// Reads and checks the set at `path` (a .zip file or a folder). Never throws.
RomSetResult read_rom_set(const std::filesystem::path &path);

// One line for each problem, for stderr: "<file>: <what>".
std::string describe(const std::vector<RomProblem> &problems);

}  // namespace rg
