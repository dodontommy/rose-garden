// The ghost on the screen: the other run's ship (ghost.h follows it) painted over the board's finished picture, as a
// pale shape of the game's own ship. Nothing here writes to the board: it reads the draws the blitter makes (its
// watcher), the video RAM and the follower, and paints into a copy of the picture the program shows.
//
//   - The shape is the game's own ship, cut from the player's ROM set as the board draws it: the present credit's ship,
//     taken from the draws whose source lies in the part of video RAM the game keeps its ship in (findings.md, "The
//     museum": the one thing drawn from there), once it has flown straight for a moment (its banking pictures lean).
//     Kept for the game while the program runs.
//   - It is pale and see-through, a light outline over a faint body: plainly not a thing to dodge.
//   - It is never over a bullet: it lies above the stage's ground and under every thing the board draws on it (enemies,
//     bullets, shots, the player's own ship, the score), pixel by pixel. findings.md, "The ghost on the screen", says
//     how the ground is told from the things on it.
//   - It stands where the follower says, as the picture shows it: the picture after board frame N holds the draws of
//     frame N - 1, which place things where work RAM had them after frame N - 2 (findings.md), so the ghost is that
//     frame's too. With run-ahead the picture is that many frames on, and so is the ghost.
//   - It is shown only in the same part of the game (GhostNow::Relation::kTogether), its ship flying or coming back.
#pragma once
#include <SDL3/SDL.h>

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "art.h"
#include "cv1k_blitter.h"
#include "ghost.h"
#include "machine.h"

namespace rg {

// One draw onto the screen as the board made it.
struct ScreenDraw {
  int16_t src_x = 0, src_y = 0;  // in video RAM
  int16_t w = 0, h = 0;          // the board's way round
  int16_t x = 0, y = 0;          // its top-left on the board's 320 x 240 screen
  bool transparent = false, blended = false, flip_x = false, flip_y = false;
  // Its box on the upright 240 x 320 picture.
  SDL_Rect upright() const { return {y, ibara::Machine::kScreenWidth - x - w, h, w}; }
};

// Where a game keeps its ship's pictures in video RAM (the board's way round, the end past the last).
struct GhostLook {
  const char *game;
  int x0, y0, x1, y1;
};
const GhostLook *ghost_look(std::string_view game_id);

class GhostView : public ibara::Cv1kBlitter::Watcher {
 public:
  static constexpr int kStraightFor = 8;  // board frames the ship keeps its place across before it is cut
  static constexpr int kStillFor = 3;     // board frames it stands still before its offset from the place is counted
  static constexpr int kNear = 40;        // the ship's draws stand within this of its place

  // A new board (power-on, a replay's, a state loaded): the draws and places of the old one go; the shape stays (the
  // same game's ship), a shape of another game's goes.
  void reset(std::string_view game_id);
  bool known() const { return look_ != nullptr; }

  // Around a board frame the picture comes from (Machine::run_frame): its draws caught.
  void watch(ibara::Machine &m);
  void unwatch(ibara::Machine &m);
  // Around a run-ahead (ibara::RunAhead::run): the frames run ahead's draws caught, the last one's kept.
  void watch_ahead(ibara::Machine &m);
  void unwatch_ahead(ibara::Machine &m, int frames);

  // After the board frame, the follower moved on by it: where the present's ship was drawn, the shape cut when it is
  // straight, and where the ghost stands.
  void after_frame(const ibara::Machine &m, const GhostFollower &follower);

  // The ghost on the picture shown after the last frame (`ahead`: that many frames run ahead).
  struct Plan {
    bool shown = false;
    GhostNow now;      // what the follower said for the frame the picture shows
    int x = 0, y = 0;  // the ghost's place (upright)
    SDL_Rect box{};    // the shape's box on the upright picture (it may stand partly off it)
  };
  Plan plan(int ahead = 0) const;
  // Paints the plan over `upright` (240 x 320, 0x--RRGGBB), the board's own picture. Returns the pixels painted.
  int paint(std::vector<uint32_t> &upright, const std::vector<uint32_t> &vram, int ahead = 0) const;

  // The shape (upright, 0xAARRGGBB), where its top-left stands from the ship's place, and how it was cut.
  bool has_shape() const { return shape_.w > 0; }
  const ArtImage &shape() const { return shape_; }
  int shape_dx() const { return dx_; }
  int shape_dy() const { return dy_; }
  // The present's ship as the board drew it in the frame before the last (what the picture after the last shows):
  // the box of its draws on the upright picture, or w 0 when it was not drawn.
  SDL_Rect present_box() const { return drawn_box_[0]; }
  // The draws that made the picture shown (the self-test's look at the mask): those of the list that drew the buffer
  // the board shows, with any few added to it since; after a frame in which no list ran, the same as before.
  const std::vector<ScreenDraw> &shown_draws(int ahead = 0) const;
  // Whether draw `i` of those is the stage's ground (the ghost goes over it) or a thing on it (the ghost goes under).
  bool ground(const std::vector<ScreenDraw> &draws, size_t i) const;

  void begin(ibara::Cv1kBlitter::Part part, const ibara::Cv1kBlitter::DrawOp *op) override;
  void end(ibara::Cv1kBlitter::Part) override {}

 private:
  bool ship_draw(const ScreenDraw &d) const;
  // The ship's draws among `draws` near the place (x, y), and their box.
  std::vector<size_t> ship_draws(const std::vector<ScreenDraw> &draws, int x, int y, SDL_Rect &box) const;
  void cut(const std::vector<ScreenDraw> &draws, const std::vector<size_t> &mine, const SDL_Rect &box,
           const std::vector<uint32_t> &vram, int x, int y);

  // The frame's list put into the buffer it drew (bx, by: its corner in video RAM): a whole list in place of what the
  // buffer held, a list of a few draws added to it (it draws over the picture there: Pink Sweets' "game over").
  void keep_list(const std::vector<ScreenDraw> &list, int bx, int by);

  const GhostLook *look_ = nullptr;
  std::string game_;
  std::vector<ScreenDraw> *catching_ = nullptr;
  int caught_x_ = -1, caught_y_ = -1;  // the corner of the buffer the draws caught last went to
  std::vector<ScreenDraw> now_, ahead_;  // the draws of this frame, and of the frames run ahead (with what they drew on)
  std::vector<ScreenDraw> ahead_catch_;
  int ahead_frames_ = 0;
  // The board draws each list into one of two buffers in video RAM and shows one (its scroll): what each holds, as the
  // draws that made it; which the last list drew; which is shown after the last frame (-1: none known). A frame in which
  // no list runs (slowdown) leaves them as they were, and the picture shown is the one before, drawn by those draws.
  struct Buffer {
    int x = -1, y = -1;
    bool valid = false;
    std::vector<ScreenDraw> draws;
    size_t whole = 0;  // its draws up to here are the last whole list's; those after, the few lists added to it
  };
  std::array<Buffer, 2> buffers_{};
  int drawn_ = -1, shown_ = -1;
  std::vector<ScreenDraw> both_;  // both buffers' draws: what the ghost goes under when the one shown is not known
  // The follower's word and the present's place, after this frame and the two before ([0] the latest).
  std::array<GhostNow, 3> said_{};
  int known_ = 0;  // how many of said_ are known since the reset (up to 3)
  std::array<GhostSample, 2> present_{};  // the present's sample after this frame and the one before
  int samples_ = 0;
  int straight_ = 0;  // frames the present's ship has kept its across, flying
  int still_ = 0;     // frames it has kept its place, across and up, flying
  std::array<SDL_Rect, 2> drawn_box_{};  // the present's ship as drawn in the frame before ([0]) and this one ([1])
  ArtImage shape_;     // as cut, the ship's own colours
  ArtImage pale_;      // as painted: 0xAARRGGBB, the alpha the paint's
  ArtImage pale_gold_;  // the same while the ghost's bomb goes off
  int dx_ = 0, dy_ = 0;
  // The offsets of the shape from the place seen since the cut, and how many (kOffsetSamples settle it).
  static constexpr int kOffsetSamples = 600;
  std::map<int, int> offsets_;
  int offset_samples_ = 0;
};

}  // namespace rg
