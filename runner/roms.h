// The player's ROM set, as MAME names and sizes its files for each game (docs/notes/findings.md, "The ROM set").
#pragma once
#include <cstdint>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

#include "game.h"

namespace ibara {

// A ROM file that is missing, unreadable or the wrong size. The message is one line naming the file.
struct RomError : std::runtime_error {
  using std::runtime_error::runtime_error;
};

struct Roms {
  const Game *game = &game_ibara();  // the game the set is for (game.h)
  std::vector<uint8_t> program;  // u4, 2 MB, bytes un-swapped so the SH-3 sees big-endian code at offset 0
  std::vector<uint8_t> nand;     // u2, 132 MB of NAND flash as dumped
  std::vector<uint8_t> sound;    // u23 then u24, 4 MB each, bytes un-swapped as for the program (the YMZ770's ROM)

  // The files' sizes as MAME's ROM_START loads them, the same for every game on the board.
  static constexpr size_t kProgramSize = 0x200000;  // u4
  static constexpr size_t kNandSize = 0x8400000;    // u2
  static constexpr size_t kSoundHalf = 0x400000;    // u23, u24

  // Reads the game's four files from `dir`, named as its set names them. Throws RomError.
  static Roms load(const std::filesystem::path &dir, const Game &game = game_ibara());
  // The same from the four files' bytes as they are stored (wherever they were read from), each of its size above.
  // Throws RomError for a wrong size.
  static Roms from_files(std::vector<uint8_t> u4, std::vector<uint8_t> u2, std::vector<uint8_t> u23,
                         const std::vector<uint8_t> &u24, const Game &game = game_ibara());
};

}  // namespace ibara
