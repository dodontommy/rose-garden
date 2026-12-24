// Settings > Display, Enemy bullets (docs/notes/findings.md, "Enemy bullets"): the marks the program draws over the
// enemy bullets in the picture the player sees, in play, under the pause menu and in replays, and the small picture
// beside the row that shows the choice.
//
// Picture only. The finder (bullets.h) reads the board's work RAM and the blitter's draws as they are logged
// (Machine::set_draw_log, not state); the marks go on a copy of the board's picture. Nothing is written to the board, so
// its memory, video RAM, timing, inputs, the replay, the scores and the achievements are the same with the marks and
// without (the self-test's group bullets-screen plays each game's credit both ways), and a credit with them stays
// plain. The board's own picture (App::upright_) keeps no marks: the screenshot at the board's own size, the states'
// and the replays' pictures are without them. Off costs nothing: no draw is logged, nothing is read.
#pragma once
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string_view>
#include <vector>

#include "bullets.h"
#include "settings.h"

namespace ibara {
class Machine;
}

namespace rg {

// The look of each choice (none for Off). Outline: a ring a pixel wide round each bullet's own shape, never over a
// bullet. Colour: each bullet's own pixels mixed far toward one colour, so its shading still shows. The colours were
// chosen for how far they stand from every ground and bullet the games draw, in plain sight and as each of the three
// kinds of colour blindness sees them (findings.md; the self-test's bullets-screen-colours measures it).
BulletLook bullet_look(EnemyBullets choice);
constexpr uint32_t kOutlineColour = 0xa0ff00;  // lime
constexpr uint32_t kColourColour = 0x8000ff;   // violet
constexpr int kColourStrength = 210;

class BulletView {
 public:
  // The game the board runs (games.h's id): its layout (bullet_layout), or none. Forgets the bullets of before.
  void attach(std::string_view game_id);
  bool offered() const { return layout_ != nullptr; }
  // A state loaded or a new board: no marks until a list after this one is paired and shown.
  void forget();

  // Around each frame the board runs. `on`: the marks are wanted (Settings, and a game that has them); when not, no
  // draw is logged and the finder forgets.
  void before_frame(ibara::Machine &m, bool on);
  void after_frame(const ibara::Machine &m);
  // Around run-ahead's frames (ibara::RunAhead::run, `frames` of them), after after_frame.
  void before_ahead(ibara::Machine &m, int frames);
  void after_ahead(ibara::Machine &m);

  // The bullets in the picture shown: the board's own (`ahead` 0), or that of run-ahead's `ahead` frames.
  const std::vector<BulletMark> &marks(int ahead) const;
  // `out` = `board` (the board's picture, 320 x 240) with the marks of `choice` over it. False, `out` untouched, for
  // Off or with no bullet to mark.
  bool draw(const std::vector<uint32_t> &board, const std::vector<uint32_t> &vram, EnemyBullets choice, int ahead,
            std::vector<uint32_t> &out);

  // The cost: the finder's and the marks' time over the frames since reset_cost(), in microseconds a frame.
  struct Cost {
    uint64_t frames = 0, drawn = 0;
    double finder_us = 0, marks_us = 0, most_us = 0;
  };
  const Cost &cost() const { return cost_; }
  void reset_cost() { cost_ = Cost{}; }

  // The bullets of the picture two frames on from the board as it stands, found by running those frames ahead and
  // putting the board back (ibara::RunAhead, as run-ahead does: the board is the same after), with their picture. For
  // the row's picture under the pause menu when the marks were off in play. False where there are none.
  bool look_ahead(ibara::Machine &m, std::vector<uint32_t> &picture, std::vector<BulletMark> &marks);

 private:
  const BulletLayout *layout_ = nullptr;
  std::optional<BulletFinder> finder_, ahead_finder_;
  bool running_ = false;
  uint64_t next_frame_ = 0;
  int ahead_frames_ = 0;
  bool ahead_ok_ = false;
  uint64_t frame_t0_ = 0;
  std::vector<uint8_t> scratch_;
  Cost cost_;
};

// The picture beside the Enemy bullets row: a part of the game's picture where its bullets are thickest, upright, as it
// is and with each look; or, before the game has shown any, one the program draws (sample_bullet_still).
struct BulletStill {
  static constexpr int kW = 120, kH = 40;  // upright pixels of the board's picture
  bool ok = false;
  bool sample = false;   // drawn by the program, not the game's
  size_t bullets = 0;    // marked in it
  uint64_t frame = 0;    // the board frame it was taken at
  int cx = 0, cy = 0;    // the middle of its part of the upright picture (240 x 320)
  std::vector<uint32_t> looks[3];  // by EnemyBullets: kW x kH, 0x00RRGGBB
};
// From the board's picture, its video RAM and its marks: false where no bullet of them is on the screen.
bool make_bullet_still(const std::vector<uint32_t> &board, const std::vector<uint32_t> &vram,
                       const std::vector<BulletMark> &marks, BulletStill &out, std::vector<uint8_t> &scratch);
// Round bullets on a dark ground, with each look drawn as the marks draw it.
BulletStill sample_bullet_still();
// Kept in the game's cache folder ({data}/<game>/cache/bullet-still.bin), so the row has the game's own picture from
// the menus after a start too. The file is the program's own: a header and the three pictures.
bool save_bullet_still(const std::filesystem::path &file, const BulletStill &still);
bool load_bullet_still(const std::filesystem::path &file, BulletStill &still);

}  // namespace rg
