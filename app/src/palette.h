// The menus' colours (docs/spec/app.md, "Menus": the look is shared, colour and art are per game). Every colour the
// program draws its menus, panels and screens with is one of these roles; each game fills them with its own colours
// (games.cpp), and the menus are drawn in the palette of the game being shown. The roles are named for Ibara's 2005
// arcade poster, whose colours they hold for Ibara: crimson and navy lead, the grey-teal band carries titles and the
// selected item. Pink Sweets fills the same roles with its own pink and white.
#pragma once
#include <cstdint>

namespace rg {

struct Palette {
  uint32_t crimson;       // the strong accent: rules, the mark at a band's end
  uint32_t deep_crimson;  // the plain backdrop's middle
  uint32_t navy;          // panels' lighter ground
  uint32_t deep_navy;     // panels' ground, dimming
  uint32_t pale_rose;     // soft light, faults' words
  uint32_t violet;
  uint32_t cream;         // words
  uint32_t gold;          // keys, checks, small rules
  uint32_t teal;          // the band that carries titles and the selected item
  uint32_t teal_dark;     // the band's foot
  uint32_t teal_light;    // the band's lit top
  uint32_t teal_rule;     // the thin light along the band's top edge
  uint32_t teal_shadow;   // the line along the band's foot
  uint32_t teal_ink;      // the shadow of a title set on the band
  uint32_t night;         // the dark laid over the backdrop where the words are
  uint32_t back_night;    // the plain ground left of the backdrop's picture
  uint32_t steps_night;   // the dark across the first-start guide's steps
  uint32_t dusk;          // the backdrop's foot
  uint32_t shade;         // the backdrop's head, and deep dimming
  uint32_t plate;         // near-black plates: a monitor's bezel, a caption's ground
  uint32_t panel_top;     // the plain side panels' top
  bool operator==(const Palette &) const = default;
};

// Ibara's (and Black Label's): the poster's crimson, navy, pale rose, violet, cream, gold and grey-teal.
inline constexpr Palette kIbaraPalette{0x9e1b32, 0x4a0a18, 0x141c40, 0x0a0e22, 0xf3d8de, 0x7d5ca3, 0xf4ead5,
                                       0xe3b45c, 0x6e8b8e, 0x56716f, 0x7d999b, 0xb9cfcf, 0x2b3a3c, 0x1e2a2c,
                                       0x12040c, 0x260a18, 0x0e0410, 0x0a0612, 0x08060e, 0x090b16, 0x161d3e};

namespace palette_detail {
inline Palette now = kIbaraPalette;
}

// The palette the menus are drawn in now. Changed only on the main thread, between frames.
inline const Palette &current_palette() { return palette_detail::now; }
inline void use_palette(const Palette &p) { palette_detail::now = p; }

}  // namespace rg
