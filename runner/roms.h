// The player's ROM set, as MAME's `ibara` names and sizes its files (docs/notes/findings.md, "The ROM set").
#pragma once
#include <cstdint>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

namespace ibara {

// A ROM file that is missing, unreadable or the wrong size. The message is one line naming the file.
struct RomError : std::runtime_error {
  using std::runtime_error::runtime_error;
};

struct Roms {
  std::vector<uint8_t> program;  // ibara_u4, 2 MB, bytes un-swapped so the SH-3 sees big-endian code at offset 0
  std::vector<uint8_t> nand;     // u2, 132 MB of NAND flash as dumped
  std::vector<uint8_t> sound;    // u23 then u24, 4 MB each, bytes un-swapped as for the program (the YMZ770's ROM)

  // Reads the four files from `dir`. Throws RomError.
  static Roms load(const std::filesystem::path &dir);
};

}  // namespace ibara
