// The enemy bullets of a frame, and marks drawn over the finished picture to make them easier to see
// (docs/notes/findings.md, "Enemy bullets"). Picture only: nothing here writes the board's memory or its video RAM, presses
// a button or changes what the game does; the marks go on a copy of the picture the board made.
//
// Each game keeps its enemy bullets in a pool of records in work RAM, the one its own collision with the player walks: a
// record's flags, its kind and its place (16.16, the place's "up" across the board's 320 pixels and its "across" in a
// playfield wider than the screen, which pans). Each frame's drawing is one list the blitter runs (runner/
// cv1k_blitter.h), made from the records as they stood at the end of the frame before, and shown at the end of the frame
// after it (the board draws into one of two buffers while it shows the other). A bullet's draw lies inside the box of its
// sprite's frame (its place, plus the frame's corner), and the game draws its bullets one after the other in the pool's
// order: of the draws in each box the finder takes the run that best follows that order. So a BulletFinder keeps the
// pool of the last frame, pairs it with the next list as that runs, and keeps each buffer's bullets until the board
// shows it. Its cost: about 15 us a frame, a few hundred with Pink Sweets' heaviest patterns (findings.md).
#pragma once
#include <cstdint>
#include <string_view>
#include <vector>

#include "cv1k_blitter.h"

namespace ibara {
class Machine;
}

namespace rg {

// Where a game keeps its enemy bullets: what its collision with the player reads (findings.md).
struct BulletLayout {
  uint32_t base = 0, stride = 0, count = 0;  // the pool: `count` records of `stride` bytes from `base`
  uint32_t live = 0x80000000u;               // a record's flags: in use
  uint32_t can_hit = 0;                      // ... and the player's collision takes it
  uint32_t kind = 0x10;                      // where the record holds its kind (a long)
  uint32_t place = 0;                        // where it holds its place: up, then across (16.16 longs)
  uint32_t sprite = 0x1C;                    // where it points to its sprite's frame (the low 28 bits)
  uint32_t pan = 0;                          // a long (16.16): the playfield's across at the screen's edge
};
// The game's layout, or null where its bullets are not known or not told apart well enough to mark: what Settings >
// Display's Enemy bullets offers (bullet_view.h). All three games (the owner, 2026-12-23; findings.md, "Enemy bullets").
const BulletLayout *bullet_layout(std::string_view game_id);
// Any game's layout as found, those left out too: for measuring it (bullet-survey, the self-test).
const BulletLayout *bullet_layout_found(std::string_view game_id);

// One record of the pool as it stood at the end of a frame.
struct BulletRecord {
  uint16_t slot = 0;
  uint32_t flags = 0, kind = 0;
  float x = 0, y = 0;  // its place on the board's picture (320 x 240, the board's own orientation)
  bool can_hit() const { return hit; }
  bool hit = false;
  // Its sprite's frame (10 bytes: a word, the cell, then the corner from the place and the size less one, a byte
  // each): the box its draw lies in (the draw may leave out the frame's empty rows), and the cell.
  bool framed = false;
  uint16_t cell = 0;
  int16_t fx = 0, fy = 0, fw = 0, fh = 0;  // on the board's picture
};
// The live records of the pool in `ram` (work RAM in address order), in the pool's order.
void read_bullets(const std::vector<uint8_t> &ram, const BulletLayout &layout, std::vector<BulletRecord> &out);

// An enemy bullet in a picture: the box of its draw on the board's picture (320 x 240, the board's own orientation; it
// may reach past the edges), and the draw's source in video RAM, so a mark can follow its shape.
struct BulletMark {
  int16_t x = 0, y = 0, w = 0, h = 0;
  uint16_t src_x = 0, src_y = 0;
  bool flip_x = false, flip_y = false;
  bool drawn = false;  // false: no draw was found for it; the box is its place, 8 x 8
  uint16_t slot = 0;   // its record in the pool
  uint32_t kind = 0;   // the record's kind, as the game numbers it
};

// What one list's pairing found (BulletFinder::last).
struct BulletPairing {
  bool ran = false;               // a list ran in the frame
  bool pooled = false;            // ... and the pool of the frame before was at hand to pair it with
  bool partial = false;           // ... or it only added a few draws to its buffer's picture, which keeps its bullets
  uint32_t list = 0;              // its number in the draw log (Cv1kBlitter::DrawRecord::list)
  uint64_t frame = 0;            // the board frame it ran in
  uint16_t buffer_x = 0, buffer_y = 0;  // the corner of the buffer it drew
  uint32_t draws = 0;             // its draws
  uint32_t records = 0;           // live records it was paired with (the pool at the end of the frame before)
  uint32_t can_hit = 0;           // of them, those the player's collision takes
  uint32_t on_screen = 0;         // ... with their place on the screen
  uint32_t paired = 0;            // ... and a draw found
  uint32_t ambiguous = 0;         // ... of which more than one draw was at the place
  uint32_t out_of_order = 0;      // ... of which the draw came before the previous bullet's in the list
  uint32_t unseen = 0;            // ... of which new and no draw found: made after the list (not marked)
  uint32_t held = 0;              // ... of which a draw found but not marked yet (held_back)
  std::vector<uint32_t> draw_of;  // for each live record (in the pool's order), its draw's index, or ~0u
  std::vector<uint8_t> fresh;     // for each live record, 1 where its slot was not in use the frame before
  // For each live record, 1 where its draw is not marked: the list is one of the first kHoldMost of its bullet (from
  // when its slot was given out or it could first hit), and its source (the picture's column of video RAM, and the
  // sprite cell's page) is none of those its bullet was marked from nor the one taken for it in the list before. A thing
  // in a new bullet's box for one list (a glow, a digit of the score, an item) is not marked; a bullet is marked from
  // its second list when its source holds, and in every list from its third.
  std::vector<uint8_t> held_back;
  static constexpr int kHoldMost = 2;
};

class BulletFinder {
 public:
  explicit BulletFinder(const BulletLayout &layout) : layout_(layout) {}
  // Whether a draw from a source new to its bullet is held back (BulletPairing::held_back; on by default). Off for one
  // list paired alone (BulletView::look_ahead), where every source is new.
  void set_hold_back(bool on) { hold_back_ = on; }

  // Before each board frame: the draws the frame's list will run go to log() (Machine::set_draw_log(&log())).
  std::vector<ibara::Cv1kBlitter::DrawRecord> &log() { return log_; }
  void begin_frame() { log_.clear(); }
  // After each board frame. Pairs the frame's list, if one ran, with the pool of the frame before, and keeps the
  // bullets of the buffer the board now shows.
  void end_frame(const ibara::Machine &m);
  // The pool as the frame before left it: a state loaded or a machine changed forgets it, and the next list goes
  // unpaired (its buffer shows no bullets until the list after). The bullets kept for each buffer go too: shown() is
  // empty until a list after this one is paired and shown.
  void forget();

  // The bullets in the picture the board shows now (Machine::screen()), in the pool's order.
  const std::vector<BulletMark> &shown() const;
  // The bullets of the buffer the last list drew: the picture the board shows at the end of the next frame (what
  // run-ahead of one frame shows now).
  const std::vector<BulletMark> &drawn() const;
  // The last list's pairing.
  const BulletPairing &last() const { return pairing_; }
  // The records the last list was paired with (the pool as it stood at the end of the frame before it).
  const std::vector<BulletRecord> &records() const { return paired_records_; }
  // The draws the board ran in the last frame (the last list's are those with its number).
  const std::vector<ibara::Cv1kBlitter::DrawRecord> &draws() const { return log_; }

 private:
  struct Buffer {
    uint16_t x = 0, y = 0;
    bool valid = false;
    std::vector<BulletMark> marks;
  };
  void pair(const ibara::Machine &m, uint16_t bx, uint16_t by);

  BulletLayout layout_;
  std::vector<ibara::Cv1kBlitter::DrawRecord> log_;
  std::vector<BulletRecord> prev_, now_, paired_records_;
  bool have_prev_ = false, have_older_ = false;
  std::vector<uint8_t> older_live_;
  Buffer buffers_[2];
  int shown_ = -1, drawn_ = -1;
  // Each slot's sources (BulletPairing::held_back): the last kKnownSources it was marked from (a bullet's animation may
  // take its frames from two or three pages), the one taken for it in the list before (or none), and its bullet's age:
  // the lists since its slot was given out or it could first hit.
  static constexpr int kKnownSources = 4;
  bool hold_back_ = true;
  std::vector<uint32_t> known_src_, seen_src_;
  std::vector<uint8_t> known_next_;
  std::vector<uint16_t> age_;
  BulletPairing pairing_;
  // Scratch, kept between frames: the list's draws in a grid, each record's candidates, and the walk over them.
  std::vector<uint32_t> grid_start_, grid_fill_, grid_;
  std::vector<uint32_t> cand_, cand_start_, cost_, back_;
};

// How the marks look.
enum class BulletMarkStyle : uint8_t {
  kOutline,  // a ring of `colour` round the bullet's own shape, `width` pixels (1 or 2) of the board's picture, never
             // over a bullet's own pixels (its neighbours' too)
  kTint,     // the bullet's own pixels mixed with `colour`, `strength` of 255
  kBox,      // a rectangle round its box
};
struct BulletLook {
  BulletMarkStyle style = BulletMarkStyle::kOutline;
  uint32_t colour = 0x00ffffff;  // 0xRRGGBB
  int width = 1;
  int strength = 160;
};
// Draws the marks over `picture` (the board's picture, 320 x 240 pixels row by row, 0x--RRGGBB, as Machine::screen()
// holds it, or a copy of it), each bullet's shape taken from `video_ram` (Machine::video_ram()) at its draw's source.
// Never touches the video RAM. `scratch` is kept by the caller between frames so nothing is allocated.
void draw_bullet_marks(std::vector<uint32_t> &picture, const std::vector<uint32_t> &video_ram,
                       const std::vector<BulletMark> &marks, const BulletLook &look, std::vector<uint8_t> &scratch);

}  // namespace rg
