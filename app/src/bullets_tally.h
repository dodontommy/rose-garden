// The measurement behind the bullet marks (bullets.h; docs/notes/findings.md, "Enemy bullets"): over a stretch of play,
// every enemy bullet the game's memory holds against every draw taken for one. The self-test's `bullets` group and the
// research tool bullet-survey (app/tools/bullet_survey.cpp) both count with it.
//
// For each list the board runs:
// - a bullet the player's collision takes, with its place on the screen, is MISSED when no draw is found for it (a new
//   bullet, its slot free the frame before, with no draw is not: the game made it after the list, so it is not in that
//   picture; those are counted apart, as `unseen`);
// - a draw taken for a bullet is WRONGLY TAKEN (every draw the finder marks: of a bullet placed past an edge too, where
//   the draw reaches the screen) when its source in video RAM is not in a bullet's picture. That asks
//   nothing of the places the finder pairs by: a sprite cell is a page (its high byte) and a row (its low byte), and the
//   games draw a page from one column of video RAM, the row that many pixels down, for as long as the stage has it
//   loaded. Where each page lies is learned from the stretch itself: the places (x, y less the row) its draws came from
//   kSeen times or more, at kSeen places on the screen or for kSeen bullets (finish(); a wrong draw taken for a still
//   bullet frame after frame is one bullet's at one place); the page's pictures are that column, as wide as its widest
//   frame, and 256 rows give or take a frame. A draw from anywhere else is another thing's: the score's digits, an item, a spark. (A draw of
//   another bullet's picture, where bullets lie on top of each other, is not counted: it marks a bullet.)
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

#include "bullets.h"

namespace ibara {
class Machine;
}

namespace rg {

struct BulletTally {
  uint64_t frames = 0;              // board frames seen
  uint64_t lists = 0;               // lists paired (a frame with a drawing, the pool of the frame before at hand)
  uint64_t lists_with_bullets = 0;  // ... with a bullet that can hit on the screen
  uint64_t bullets = 0;             // bullets that can hit, on the screen, summed over the lists
  uint64_t paired = 0, missed = 0, lists_missed = 0;
  uint64_t unseen = 0;              // new bullets with no draw: made after the list, not in its picture (not counted)
  uint64_t held = 0;                // paired, but the mark held back (BulletPairing::held_back): not judged
  uint64_t held_long = 0;           // lists a bullet on the screen went unmarked (held back or missed) past its first
                                    // kHoldMost, from when its slot was given out or it could first hit
  uint64_t ambiguous = 0;           // paired where more than one draw was in the box
  uint64_t harmless = 0;            // draws paired with records the collision does not take
  uint64_t edge = 0;                // draws paired with bullets placed past an edge that reach the screen (judged too)
  uint32_t most = 0;                // the most bullets on the screen in one list
  uint64_t most_frame = 0;
  std::unordered_map<uint32_t, uint64_t> kinds;  // kinds (the records' own numbers): bullet-lists each was in

  // By finish():
  uint64_t checked = 0;                   // pairs checked (all, once a page's place is learned)
  uint64_t learned = 0;                   // the places of the bullets' pictures learned
  uint64_t unknown = 0;                   // pairs not checked: no page's place learned at all
  uint64_t wrong = 0, lists_wrong = 0;
  uint64_t edge_wrong = 0;               // of the wrongly taken, draws of bullets placed past an edge
  uint64_t off_run = 0, off_run_wrong = 0;  // pairs off the list's longest run of draws, and of them wrongly taken
  std::vector<uint64_t> wrong_frames;     // the first lists with a draw wrongly taken (at most 64)
  std::vector<std::string> wrong_notes;   // the first such draws (at most 256), a line each
  std::vector<std::string> missed_notes;  // the first bullets missed, a line each
  std::vector<std::string> unmarked_notes;  // the first bullets unmarked past kHoldMost lists (held_long), a line each
  std::vector<std::string> pages;         // the draws' modes (attributes): pairs and wrongly taken, a line each
  static constexpr uint32_t kSeen = 3;

  std::vector<uint64_t> asked;  // lists to picture whatever they show (and without the marks)

  // Pictures: the lists with a bullet missed (boxed red, the marks white, the draws from a place not seen kSeen times
  // so far yellow), at most `pictures_each`; the lists with the most bullets so far ("most", after the same picture
  // without the marks, "plain"); and those `asked`. `picture` is called with the frame the list ran in, what it shows
  // and the board's picture (320 x 240).
  std::function<void(uint64_t frame, const std::string &what, const std::vector<uint32_t> &picture)> picture;
  int pictures_each = 3;

  // After each board frame, once the finder has ended it.
  void add(const ibara::Machine &m, const BulletFinder &finder);
  // After the stretch: judges every pair.
  void finish();
  // A line for the report.
  std::string summary() const;

 private:
  struct Pair {
    uint64_t frame;
    uint16_t cell, slot;
    int16_t dst_x, dst_y;  // the draw's corner in its buffer
    uint16_t src_x, src_y, w, h, fw, fh, attr;
    bool off_run;
    bool edge;  // its bullet placed past an edge
    bool marked;  // false: held back (BulletPairing::held_back), not judged
  };
  struct Pending {
    uint64_t frame = 0;
    uint16_t bx = 0, by = 0;
    std::string what;
    std::vector<BulletMark> missed;
    std::vector<BulletMark> doubtful;  // draws from a place their page has not been drawn from kSeen times so far
    bool most = false;
  };
  std::vector<uint16_t> bullet_age_;  // by slot: its bullet's lists since the slot was given out or it could first hit
  std::vector<int> seg_;
  std::vector<uint32_t> seg_size_;
  std::unordered_map<uint64_t, uint32_t> seen_so_far_;
  std::vector<Pair> pairs_;
  std::vector<Pending> pending_;
  int shots_missed_ = 0;
  uint64_t most_shot_ = 0;
  std::vector<uint8_t> scratch_;
};

// The upright picture (240 x 320) of a board's picture (320 x 240), as the player sees it, `scale` times its size.
std::vector<uint32_t> upright(const std::vector<uint32_t> &board, int scale);

}  // namespace rg
