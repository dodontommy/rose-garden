#include "games.h"

#include <array>

namespace rg {
namespace {

using B = ibara::Button;

// Ibara's art, from the blitter's video RAM (docs/notes/findings.md, "The menu's art"). Coin, start and a press of
// fire to choose the ship, as scenarios/long-play.toml does; by frame 1740 the video RAM holds the title screen's
// pictures and the Rose sisters' illustration, unchanged to frame 1800.
constexpr ArtInput kIbaraInputs[] = {
    {1500, B::coin1, 6},
    {1560, B::start1, 6},
    {1700, B::p1_b1, 6},
};

constexpr ArtPieceSpec kIbaraPieces[] = {
    // The title screen's sky: a huge pale rose over crimson cloud (the 2005 poster's composition).
    {"sky", 528, 1792, 240, 240, 0, 0.99f},
    // The grey-teal band with the round rose emblem the title screen carries its menu on, and the emblem alone.
    {"band", 800, 1792, 56, 240, 0, 0.5f},
    {"emblem", 800, 1881, 56, 58, 0, 0.6f},
    // The six Rose sisters as silhouettes, each with her rose, outlined in white.
    {"silhouettes", 860, 1803, 83, 220, 0, 0.4f},
    // The framed card of the warning screen: the sisters' silhouettes over a rose, in a riveted frame.
    {"card", 1040, 1810, 224, 205, 0, 0.99f},
    // The logo 鋳薔薇 with its small italic I BA RA, and the large italic IBARA. The texture page around them is
    // filled with opaque blue (0x0000F8), which is not part of the art.
    {"logo", 1393, 1793, 63, 215, 0x0000F8, 0.3f},
    {"logo_latin", 1329, 1799, 61, 199, 0x0000F8, 0.3f},
    // The Rose sisters' group illustration, cut out along its outline: the 224 rows the game shows (the texture's
    // first 37 rows, above them, hold a separate blade that the game never shows with it).
    {"sisters", 288, 2048, 224, 240, 0, 0.75f, 18},
    // A silver rose over dark ground (a stage backdrop).
    {"metal_rose", 800, 2048, 224, 240, 0, 0.99f},
    // The game's lettering: one texture page holding the small face of the play screen (score, CREDIT, the stage
    // name), the gold numerals and the large chrome face of the score table (findings.md, "The game's lettering").
    {"type", 1536, 0, 256, 256, 0, 0.4f},
};

// In both faces the cells of $ @ \ ~ hold other signs, as the game's character set has them.
constexpr CodeSwap kIbaraSwaps[] = {{U'$', U'♪'}, {U'@', U'©'}, {U'\\', U'¥'}, {U'~', U'‾'}};

// The large face's small letters stand on row 16 of their cell with their tops at row 5 (a, n, o, u, x). Its p, q and
// g start their bodies at row 1, y its arms at row 2 and j its stem at row 4 (i's at row 6, under the same dot): each
// is set as far down as brings its body to row 5 (j's stem to i's), so the bowls sit on the line and the tails hang
// below it.
constexpr GlyphDrop kIbaraLargeDrops[] = {{U'g', 4}, {U'j', 2}, {U'p', 4}, {U'q', 4}, {U'y', 3}};

constexpr TypeFaceSpec kIbaraFaces[] = {
    // 8 x 8 cells, codes 0x20-0x7F in three rows of 32 from upright row 8, white, with a one-pixel black shadow.
    {Face::kSmall, "type", 0, 8, 8, 8, 32, 0x20, 96, 4, 0, true, kIbaraSwaps},
    // 16 x 16 cells, codes 0x20-0x7F in six rows of 16 from upright row 80, chrome.
    {Face::kLarge, "type", 0, 80, 16, 16, 16, 0x20, 96, 7, 1, false, kIbaraSwaps, kIbaraLargeDrops},
    // 16 x 16 cells, 0-9 in one row at upright row 32, gold.
    {Face::kNumerals, "type", 0, 32, 16, 16, 16, U'0', 10, 8, 0, false, {}},
};

constexpr uint32_t kSound = 0x400000;
constexpr uint32_t kNand = 0x8400000;
constexpr uint32_t kProgram = 0x200000;

const std::array<GameDesc, 3> kGames = {{
    {"ibara", "ibara", "Ibara", "鋳薔薇", "Cave · 2005", "ケイブ · 2005",
     // MAME 0.289, src/mame/cave/cv1k.cpp, ROM_START( ibara ).
     {{"ibara_u4", kProgram, 0xd5fb6657}, {"u2", kNand, 0x55840976}, {"u23", kSound, 0xee5e585d},
      {"u24", kSound, 0xf0aa3cb6}},
     true, 0x022f0, 0x0c04a0aa, 1500, ArtRecipe{kIbaraInputs, 1770, kIbaraPieces, 3, kIbaraFaces}, 0x9e1b32, 0x141c40},
    {"ibarablk", "ibarablk", "Ibara Kuro Black Label", "鋳薔薇 黒 ブラックレーベル", "Cave · 2006", "ケイブ · 2006",
     // ROM_START( ibarablk ).
     {{"ibarablk_u4", kProgram, 0xee1f1f77}, {"ibarablk_u2", kNand, 0x5e46be44}, {"u23", kSound, 0xa436bb22},
      {"u24", kSound, 0xd11ab6b6}},
     false, 0x02310, 0x0c05176a, 1500, ArtRecipe{}, 0x5a5a66, 0x0c0c10},
    {"pinkswts", "pinkswts", "Pink Sweets: Ibara Sorekara", "ピンクスゥイーツ 〜鋳薔薇それから〜", "Cave · 2006",
     "ケイブ · 2006",
     // ROM_START( pinkswts ).
     {{"pinkswts_u4", kProgram, 0x5d812c9e}, {"pinkswts_u2", kNand, 0xa2fa5363}, {"u23", kSound, 0x4b82d250},
      {"u24", kSound, 0xe93f0627}},
     false, 0x02310, 0x0c05176a, 1500, ArtRecipe{}, 0xd4638f, 0x2a1024},
}};

}  // namespace

std::span<const GameDesc> games() { return kGames; }

const GameDesc *game_by_id(std::string_view id) {
  for (const GameDesc &g : kGames)
    if (id == g.id) return &g;
  return nullptr;
}

const GameDesc &default_game() { return kGames[0]; }

}  // namespace rg
