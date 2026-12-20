// license:BSD-3-Clause
// copyright-holders:David Haywood, Luca Elia, MetalliC
// Adapted from MAME 0.289 src/mame/cave/cv1k.cpp (see game.h).
#include "game.h"

namespace ibara {
namespace {

constexpr Game kGames[] = {
    // ROM_START( ibara ); GAME( 2005, ibara, ..., init_ibara, ...): install_speedups(0x022f0, 0xc04a0aa, false).
    {"ibara", "ibara_u4", "u2", {"u23", "u24"}, 0x022f0, 0x0c04a0aa},
    // ROM_START( ibarablk ); GAME( 2006, ibarablk, ..., init_pinkswts, ...): install_speedups(0x02310, 0xc05176a,
    // false).
    {"ibarablk", "ibarablk_u4", "ibarablk_u2", {"u23", "u24"}, 0x02310, 0x0c05176a},
    // ROM_START( pinkswts ); GAME( 2006, pinkswts, ..., init_pinkswts, ...): install_speedups(0x02310, 0xc05176a,
    // false).
    {"pinkswts", "pinkswts_u4", "pinkswts_u2", {"u23", "u24"}, 0x02310, 0x0c05176a},
};

}  // namespace

const Game &game_ibara() { return kGames[0]; }

std::span<const Game> games() { return kGames; }

const Game *find_game(std::string_view id) {
  for (const Game &g : kGames)
    if (g.id == id) return &g;
  return nullptr;
}

}  // namespace ibara
