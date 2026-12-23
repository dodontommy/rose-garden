// The side panels' art (docs/spec/app.md, "The game on screen"): composed from the game's own pictures, cut from the
// player's ROM set at run time with the rest of the menus' art (art.h), never drawn by the program.
//
// The two panels are one picture split by the playfield: the title screen's sky (the huge pale rose in the crimson
// sky), scaled as a whole to cover both panels side by side and the screen's height, so the left panel holds its left
// part and the right panel the rest, as if the game stood in front of the poster. Never stretched (one scale both
// ways), never repeated. The six Rose sisters' silhouettes stand on the screen's foot, three in each panel, at a
// whole-number scale with sharp pixels. All of it is dimmed and darkened toward the outer edges and the foot, so the
// playfield stays the brightest thing on the screen.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace rg {

struct ArtSet;

struct SidePanelArt {
  // Beside the playfield: the two panels' widths and their height. In `bands` (an upright screen, the room above and
  // below the playfield): left_w is the band above's depth, right_w the band below's, and h their width.
  int left_w = 0, right_w = 0, h = 0;
  bool bands = false;
  // (left_w + right_w) x h, 0x00RRGGBB: the left panel's columns, then the right's. In `bands`, h x (left_w + right_w):
  // the band above's rows, then the band below's.
  std::vector<uint32_t> px;
  // How it was made, for the self-test's check of what is shown: the backdrop piece, its scale and the window into
  // the scaled picture (pixel (x, y) of `px` shows the piece at ((x + ox + 0.5) / scale - 0.5, (y + oy + 0.5) / scale
  // - 0.5)), its brightness there, and the silhouettes' scale (0: not drawn).
  std::string base;
  float scale = 0, ox = 0, oy = 0;
  float dim = 0;
  int figures_k = 0;
  // In `bands`: the silhouettes apart from the sky, fig_w x fig_h, 0xAARRGGBB, their top left at (fig_x, fig_y) of
  // the band below; shown only while no gadget stands in that band (they would stand behind it).
  std::vector<uint32_t> fig_px;
  int fig_x = 0, fig_y = 0, fig_w = 0, fig_h = 0;
  bool ok() const { return !px.empty(); }
};

// The backdrop's brightness at (x, y) of the composed picture (before the silhouettes), as a share of the piece's.
float side_panel_dim(const SidePanelArt &a, int x, int y);

// Composes the panels, `left_w` and `right_w` wide and `h` high, from `set`. Empty (not ok) when the set lacks the
// pictures; the program then shows plain panels.
SidePanelArt compose_side_panels(const ArtSet &set, int left_w, int right_w, int h);
// The same for the two bands above and below the playfield on an upright screen, `top_h` and `bottom_h` deep and `w`
// wide: the sky covers both bands stacked as one picture split by the playfield, the six sisters' silhouettes stand
// together on the screen's foot in the band below (apart, in fig_px).
SidePanelArt compose_band_panels(const ArtSet &set, int top_h, int bottom_h, int w);

}  // namespace rg
