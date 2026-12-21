// license:BSD-3-Clause
// copyright-holders:David Haywood, Luca Elia, MetalliC
// The games the CV1000 machine runs, and everything that differs between them. Adapted from MAME 0.289
// src/mame/cave/cv1k.cpp: each game's ROM_START (the file names) and its init function's install_speedups (the
// idle-loop speedup). Every other part of the driver (the memory map, the devices, the cv1ks input ports, the screen
// and its ROT270) is the same for the games here (docs/notes/findings.md, "Ibara Kuro Black Label" and "Pink
// Sweets").
#pragma once
#include <cstdint>
#include <span>
#include <string_view>

namespace ibara {

struct Game {
  std::string_view id;  // MAME's set name, as a scenario's `game` and --game name it
  // The ROM files as the set names them: the program ROM (u4, 2 MB), the NAND (u2, 132 MB) and the sound chip's two
  // halves (u23 then u24, 4 MB each). Their sizes are the same for every game (Roms).
  std::string_view program_file, nand_file, sound_files[2];
  // install_speedups(idleramoff, idlepc, is_typed): reads of the 8 bytes of work RAM at 0x0C000000 + idle_ram_offset
  // spin the CPU for 10 us when its PC is idle_pc or idle_pc + 2; the recompiler stores the PC before idle_pc + 2.
  uint32_t idle_ram_offset, idle_pc;
};

// MAME's `ibara` (init_ibara), the default.
const Game &game_ibara();
// The games known, Ibara first.
std::span<const Game> games();
// The game with that set name, or null.
const Game *find_game(std::string_view id);

}  // namespace ibara
