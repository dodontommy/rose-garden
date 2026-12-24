#include "bullets.h"

#include <algorithm>
#include <cmath>

#include "machine.h"

namespace rg {
namespace {

// Each game's pool, read in its own program (the player's collision with the bullets walks it) and checked against its
// draws (docs/notes/findings.md, "Enemy bullets").
struct NamedLayout {
  std::string_view id;
  BulletLayout layout;
  bool offered;  // Settings offers its marks (findings.md)
};
// Each is offered (the owner, 2026-12-23: all three games). Over the 60,000-frame credit the self-test's presses play,
// with the marks held back for a source seen in one list alone (BulletPairing::held_back), no bullet that can hit is
// missed and a draw that is not a bullet's is marked in fewer than 2 lists in 1000 (findings.md, "Enemy bullets").
constexpr NamedLayout kLayouts[] = {
    // Ibara: the collision at 0x0C05F460 walks 256 records of 0x54 from 0x0C27E0FC, those with 0x10000000.
    {"ibara", {0x0C27E0FC, 0x54, 256, 0x80000000u, 0x10000000u, 0x10, 0x28, 0x1C, 0x0C3929E0}, true},
    // Black Label: the same routine at 0x0C06EF40, its pool at 0x0C297B40.
    {"ibarablk", {0x0C297B40, 0x54, 256, 0x80000000u, 0x10000000u, 0x10, 0x28, 0x1C, 0x0C3C4048}, true},
    // Pink Sweets: 2048 records of 0x90 from 0x0C4541B4 (cleared at 0x0C088370); the collision at 0x0C076E60 takes
    // those with 0x00800000.
    {"pinkswts", {0x0C4541B4, 0x90, 2048, 0x80000000u, 0x00800000u, 0x10, 0x30, 0x1C, 0x0C5BFF8C}, true},
};

uint32_t be32(const std::vector<uint8_t> &ram, uint32_t address) {
  const size_t a = address - ibara::Machine::kWorkRamBase;
  if (a + 4 > ram.size()) return 0;
  return (static_cast<uint32_t>(ram[a]) << 24) | (static_cast<uint32_t>(ram[a + 1]) << 16) |
         (static_cast<uint32_t>(ram[a + 2]) << 8) | ram[a + 3];
}

float fixed(uint32_t v) { return static_cast<float>(static_cast<int32_t>(v)) / 65536.0f; }

constexpr int kScreenW = ibara::Machine::kScreenWidth, kScreenH = ibara::Machine::kScreenHeight;
// How far a draw may lie outside its frame's box: the corner is the place's whole pixel plus the frame's offset, one
// less to two more (measured: findings.md).
constexpr int kSlack = 1;
constexpr uint32_t kNone = ~0u;
constexpr int kMaxSide = 256;  // a draw larger than this is never a bullet's
constexpr uint32_t kFullList = 32;  // a list of fewer draws adds to the picture before (the field alone takes hundreds)

// The grid the list's draws are sorted into by their corners: 16-pixel squares over the screen and 64 pixels round it.
constexpr int kGridSide = 16, kGridX0 = -64, kGridY0 = -64;
constexpr int kGridW = (kScreenW + 128) / kGridSide, kGridH = (kScreenH + 128) / kGridSide;
constexpr int kGridCells = kGridW * kGridH;

int draw_area(const ibara::Cv1kBlitter::DrawRecord &d) { return ((d.w & 0x1fff) + 1) * ((d.h & 0x0fff) + 1); }

// The grid square of a draw of the list, or -1 (another list's, too big to be a bullet's, or off the grid).
int grid_cell_of(const ibara::Cv1kBlitter::DrawRecord &d, uint32_t list, uint16_t bx, uint16_t by) {
  if (d.list != list) return -1;
  if ((d.w & 0x1fff) + 1 > kMaxSide || (d.h & 0x0fff) + 1 > kMaxSide) return -1;
  const int x = d.dst_x - static_cast<int>(bx) - kGridX0, y = d.dst_y - static_cast<int>(by) - kGridY0;
  if (x < 0 || y < 0 || x >= kGridW * kGridSide || y >= kGridH * kGridSide) return -1;
  return (y / kGridSide) * kGridW + x / kGridSide;
}

}  // namespace

const BulletLayout *bullet_layout(std::string_view game_id) {
  for (const NamedLayout &l : kLayouts)
    if (l.id == game_id && l.offered) return &l.layout;
  return nullptr;
}

const BulletLayout *bullet_layout_found(std::string_view game_id) {
  for (const NamedLayout &l : kLayouts)
    if (l.id == game_id) return &l.layout;
  return nullptr;
}

void read_bullets(const std::vector<uint8_t> &ram, const BulletLayout &layout, std::vector<BulletRecord> &out) {
  out.clear();
  const float pan = fixed(be32(ram, layout.pan));
  for (uint32_t i = 0; i < layout.count; ++i) {
    const uint32_t a = layout.base + i * layout.stride;
    const uint32_t flags = be32(ram, a);
    if (!(flags & layout.live)) continue;
    BulletRecord r;
    r.slot = static_cast<uint16_t>(i);
    r.flags = flags;
    r.kind = be32(ram, a + layout.kind);
    r.x = fixed(be32(ram, a + layout.place));
    r.y = fixed(be32(ram, a + layout.place + 4)) - pan;
    // Until the game first clears the pool, as it boots, the pool's memory holds what was there before (pieces of its
    // program): a record with a kind or a place no bullet has is not one.
    if (r.kind > 0xffff || std::fabs(r.x) > 2048 || std::fabs(r.y) > 2048) continue;
    r.hit = (flags & layout.can_hit) != 0;
    const uint32_t frame = (be32(ram, a + layout.sprite) & 0x0fffffffu) | ibara::Machine::kWorkRamBase;
    if (frame + 10 <= ibara::Machine::kWorkRamBase + ram.size()) {
      const size_t f = frame - ibara::Machine::kWorkRamBase;
      r.framed = true;
      r.cell = static_cast<uint16_t>(ram[f + 2] << 8 | ram[f + 3]);
      r.fx = static_cast<int16_t>(static_cast<int>(std::floor(r.x)) + static_cast<int8_t>(ram[f + 4]));
      r.fy = static_cast<int16_t>(static_cast<int>(std::floor(r.y)) + static_cast<int8_t>(ram[f + 5]));
      r.fw = static_cast<int16_t>(ram[f + 6] + 1);
      r.fh = static_cast<int16_t>(ram[f + 7] + 1);
    }
    out.push_back(r);
  }
}

void BulletFinder::forget() {
  have_prev_ = have_older_ = false;
  prev_.clear();
  now_.clear();
  // The buffers' bullets are the play's before: neither buffer shows any until a list after this pairs it.
  for (Buffer &b : buffers_) b = Buffer{};
  shown_ = drawn_ = -1;
  known_src_.clear();
  seen_src_.clear();
  age_.clear();
  known_next_.clear();
}

const std::vector<BulletMark> &BulletFinder::shown() const {
  static const std::vector<BulletMark> none;
  return shown_ >= 0 ? buffers_[shown_].marks : none;
}

const std::vector<BulletMark> &BulletFinder::drawn() const {
  static const std::vector<BulletMark> none;
  return drawn_ >= 0 ? buffers_[drawn_].marks : none;
}

void BulletFinder::pair(const ibara::Machine &m, uint16_t bx, uint16_t by) {
  (void)m;
  // The buffer this list drew: the one with its corner, or the other.
  int k = buffers_[0].valid && buffers_[0].x == bx && buffers_[0].y == by   ? 0
          : buffers_[1].valid && buffers_[1].x == bx && buffers_[1].y == by ? 1
          : !buffers_[0].valid                                               ? 0
          : !buffers_[1].valid                                               ? 1
          : shown_ == 0                                                      ? 1
                                                                             : 0;
  Buffer &buf = buffers_[k];
  BulletPairing &p = pairing_;
  p.records = static_cast<uint32_t>(prev_.size());
  p.draw_of.assign(prev_.size(), kNone);
  paired_records_ = prev_;
  // A list of a few draws adds to a picture drawn before (Pink Sweets' "game over", over the frozen field): the buffer
  // keeps that picture's bullets.
  if (p.draws < kFullList && buf.valid && buf.x == bx && buf.y == by) {
    p.partial = true;
    drawn_ = k;
    return;
  }
  drawn_ = k;
  buf.x = bx;
  buf.y = by;
  buf.valid = true;
  buf.marks.clear();
  if (!have_prev_) return;
  p.pooled = true;
  // The list's last run of draws (a frame has run one list in every case seen; were there more, the last is shown),
  // sorted into a grid by their corners.
  const uint32_t list = p.list;
  grid_start_.assign(kGridCells + 1, 0);
  for (uint32_t i = 0; i < log_.size(); ++i) {
    const int c = grid_cell_of(log_[i], list, bx, by);
    if (c >= 0) ++grid_start_[c + 1];
  }
  for (int c = 0; c < kGridCells; ++c) grid_start_[c + 1] += grid_start_[c];
  grid_.resize(grid_start_[kGridCells]);
  grid_fill_.assign(grid_start_.begin(), grid_start_.end() - 1);
  for (uint32_t i = 0; i < log_.size(); ++i) {
    const int c = grid_cell_of(log_[i], list, bx, by);
    if (c >= 0) grid_[grid_fill_[c]++] = i;
  }

  // Each record's candidates: the draws inside its frame's box (a pixel before, two after: the game rounds the place
  // its own way and draws most a pixel on), and most of it (the draw may leave out the frame's empty rows).
  cand_.clear();
  cand_start_.assign(prev_.size() + 1, 0);
  for (size_t r = 0; r < prev_.size(); ++r) {
    const BulletRecord &rec = prev_[r];
    const uint32_t first = static_cast<uint32_t>(cand_.size());
    if (rec.framed) {
      const int x0 = rec.fx - kSlack, y0 = rec.fy - kSlack;
      const int x1 = rec.fx + rec.fw + 2 * kSlack, y1 = rec.fy + rec.fh + 2 * kSlack;
      const int gx0 = std::max(0, (x0 - kGridX0) / kGridSide), gx1 = std::min(kGridW - 1, (x1 - kGridX0) / kGridSide);
      const int gy0 = std::max(0, (y0 - kGridY0) / kGridSide), gy1 = std::min(kGridH - 1, (y1 - kGridY0) / kGridSide);
      for (int gy = gy0; gy <= gy1; ++gy)
        for (int gx = gx0; gx <= gx1; ++gx) {
          const int c = gy * kGridW + gx;
          for (uint32_t g = grid_start_[c]; g < grid_start_[c + 1]; ++g) {
            const ibara::Cv1kBlitter::DrawRecord &d = log_[grid_[g]];
            const int w = (d.w & 0x1fff) + 1, h = (d.h & 0x0fff) + 1;
            const int x = d.dst_x - static_cast<int>(bx), y = d.dst_y - static_cast<int>(by);
            if (x >= x0 && y >= y0 && x + w <= x1 && y + h <= y1 && 4 * w * h >= rec.fw * rec.fh)
              cand_.push_back(grid_[g]);
          }
        }
      std::sort(cand_.begin() + first, cand_.end());
    }
    cand_start_[r + 1] = static_cast<uint32_t>(cand_.size());
  }

  // The choice: the game draws its bullets one after the other in the pool's order, so the draws chosen should follow
  // each other in the list, and each be the biggest in its box (the score's digits, 8 by 8, are drawn over bullets near
  // the top). The cheapest such run, by a walk over the records (a step to the very next draw costs nothing, a skip
  // forward 2, one back 4, a draw smaller than the biggest in the box 1; of equals the later draw).
  cost_.assign(cand_.size(), 0);
  back_.assign(cand_.size(), kNone);
  size_t before = SIZE_MAX;  // the last record with candidates
  for (size_t r = 0; r < prev_.size(); ++r) {
    const uint32_t a = cand_start_[r], b = cand_start_[r + 1];
    if (a == b) continue;
    int biggest = 0;
    for (uint32_t c = a; c < b; ++c) biggest = std::max(biggest, draw_area(log_[cand_[c]]));
    for (uint32_t c = a; c < b; ++c) {
      // A draw in the destination modes 1 or 4 (attribute & 7) costs as much as a step back: the bullets were drawn so in
      // a few dozen of 1.4 to 1.9 million pairs a credit, nearly all of those other things in their box (findings.md);
      // where it is the only draw in the box it is still taken.
      const uint32_t mode = log_[cand_[c]].attr & 7u;
      const uint32_t own = (draw_area(log_[cand_[c]]) < biggest ? 1 : 0) + (mode == 1 || mode == 4 ? 4 : 0);
      uint32_t best = own, from = kNone;
      if (before != SIZE_MAX) {
        best = UINT32_MAX;
        for (uint32_t q = cand_start_[before]; q < cand_start_[before + 1]; ++q) {
          const uint32_t step = cand_[c] == cand_[q] + 1 ? 0 : cand_[c] > cand_[q] ? 2 : 4;
          const uint32_t total = cost_[q] + step + own;
          if (total <= best) {
            best = total;
            from = q;
          }
        }
      }
      cost_[c] = best;
      back_[c] = from;
    }
    before = r;
  }
  if (before != SIZE_MAX) {
    uint32_t at = kNone, best = UINT32_MAX;
    for (uint32_t c = cand_start_[before]; c < cand_start_[before + 1]; ++c)
      if (cost_[c] <= best) {
        best = cost_[c];
        at = c;
      }
    // Walk back: each candidate's record is the one whose range holds it.
    size_t r = before;
    while (at != kNone) {
      while (cand_start_[r] > at) --r;
      p.draw_of[r] = cand_[at];
      at = back_[at];
    }
  }

  // The slots in use a frame earlier still (now_ holds that pool until end_frame reads the next one into it): a record
  // not among them is new, and may have been made after the game made the list (Pink Sweets' bosses fire so).
  older_live_.assign(layout_.count, 0);
  if (have_older_)
    for (const BulletRecord &o : now_) older_live_[o.slot] = 1;
  p.fresh.assign(prev_.size(), 0);
  p.held_back.assign(prev_.size(), 0);
  if (seen_src_.size() != layout_.count) {
    known_src_.assign(static_cast<size_t>(layout_.count) * kKnownSources, kNone);
    seen_src_.assign(layout_.count, kNone);
    age_.assign(layout_.count, 0);
    known_next_.assign(layout_.count, 0);
  }

  uint32_t last_index = 0;
  bool any = false;
  for (size_t r = 0; r < prev_.size(); ++r) {
    const BulletRecord &rec = prev_[r];
    const bool on_screen = rec.x >= 0 && rec.x < kScreenW && rec.y >= 0 && rec.y < kScreenH;
    if (rec.hit) ++p.can_hit;
    if (rec.hit && on_screen) ++p.on_screen;
    const uint32_t chosen = p.draw_of[r];
    p.fresh[r] = have_older_ && !older_live_[rec.slot];
    // Its source against its slot's (held_back): a new bullet's slot starts afresh.
    const uint16_t s = rec.slot;
    uint32_t *known = known_src_.data() + static_cast<size_t>(s) * kKnownSources;
    if (p.fresh[r]) {
      std::fill(known, known + kKnownSources, kNone);
      seen_src_[s] = kNone;
      age_[s] = 0;
    }
    // Its lists from when its slot was given out or it could first hit, this one counted: held back only within the
    // first kHoldMost of them, so a bullet that can hit is marked in every list after those whatever its source.
    if (!rec.hit)
      age_[s] = 0;
    else if (age_[s] < 0xffff)
      ++age_[s];
    bool hold = false;
    if (chosen != kNone) {
      const uint32_t src = uint32_t{static_cast<uint8_t>(rec.cell >> 8)} << 16 | (log_[chosen].src_x & 0x1fffu);
      const bool marked_from = std::find(known, known + kKnownSources, src) != known + kKnownSources;
      if (!hold_back_ || marked_from || src == seen_src_[s] || age_[s] > BulletPairing::kHoldMost) {
        if (!marked_from) {
          known[known_next_[s]] = src;
          known_next_[s] = static_cast<uint8_t>((known_next_[s] + 1) % kKnownSources);
        }
      } else {
        hold = true;
      }
      seen_src_[s] = src;
    } else {
      seen_src_[s] = kNone;
    }
    // A new bullet not drawn: not in the picture yet, so not marked.
    if (chosen == kNone && p.fresh[r]) {
      if (rec.hit && on_screen) ++p.unseen;
      continue;
    }
    if (chosen != kNone) {
      if (rec.hit && on_screen) {
        ++p.paired;
        if (cand_start_[r + 1] - cand_start_[r] > 1) ++p.ambiguous;
        if (any && chosen <= last_index) ++p.out_of_order;
      }
      last_index = chosen;
      any = true;
    }
    if (!rec.hit) continue;
    if (hold) {
      p.held_back[r] = 1;
      if (on_screen) ++p.held;
      continue;
    }
    BulletMark mk;
    mk.slot = rec.slot;
    mk.kind = rec.kind;
    if (chosen != kNone) {
      const ibara::Cv1kBlitter::DrawRecord &d = log_[chosen];
      mk.x = static_cast<int16_t>(d.dst_x - static_cast<int>(bx));
      mk.y = static_cast<int16_t>(d.dst_y - static_cast<int>(by));
      mk.w = static_cast<int16_t>((d.w & 0x1fff) + 1);
      mk.h = static_cast<int16_t>((d.h & 0x0fff) + 1);
      mk.src_x = static_cast<uint16_t>(d.src_x & 0x1fff);
      mk.src_y = static_cast<uint16_t>(d.src_y & 0x0fff);
      mk.flip_x = (d.attr >> 11) & 1;
      mk.flip_y = (d.attr >> 10) & 1;
      mk.drawn = true;
    } else {
      if (!on_screen) continue;
      mk.x = static_cast<int16_t>(std::lround(rec.x) - 4);
      mk.y = static_cast<int16_t>(std::lround(rec.y) - 4);
      mk.w = mk.h = 8;
    }
    buf.marks.push_back(mk);
  }
}

void BulletFinder::end_frame(const ibara::Machine &m) {
  pairing_ = BulletPairing{};
  pairing_.frame = m.frame();
  if (!log_.empty()) {
    const ibara::Cv1kBlitter::DrawRecord &last = log_.back();
    pairing_.ran = true;
    pairing_.buffer_x = last.clip_x;
    pairing_.buffer_y = last.clip_y;
    pairing_.list = last.list;
    for (const auto &d : log_) pairing_.draws += d.list == last.list;
    pair(m, last.clip_x, last.clip_y);
  }
  read_bullets(m.work_ram(), layout_, now_);
  std::swap(prev_, now_);
  have_older_ = have_prev_;
  have_prev_ = true;
  shown_ = -1;
  for (int k = 0; k < 2; ++k)
    if (buffers_[k].valid && buffers_[k].x == m.scroll_x() && buffers_[k].y == m.scroll_y()) shown_ = k;
}

void draw_bullet_marks(std::vector<uint32_t> &picture, const std::vector<uint32_t> &video_ram,
                       const std::vector<BulletMark> &marks, const BulletLook &look, std::vector<uint8_t> &scratch) {
  if (picture.size() < static_cast<size_t>(kScreenW) * kScreenH) return;
  const uint32_t colour = look.colour & 0x00ffffff;
  auto put = [&](int x, int y) {
    if (x >= 0 && x < kScreenW && y >= 0 && y < kScreenH) picture[static_cast<size_t>(y) * kScreenW + x] = colour;
  };
  auto box = [&](const BulletMark &mk, int pad) {
    for (int t = 1; t <= pad; ++t) {
      const int x0 = mk.x - t, y0 = mk.y - t, x1 = mk.x + mk.w - 1 + t, y1 = mk.y + mk.h - 1 + t;
      for (int x = x0; x <= x1; ++x) {
        put(x, y0);
        put(x, y1);
      }
      for (int y = y0 + 1; y < y1; ++y) {
        put(x0, y);
        put(x1, y);
      }
    }
  };
  const int width = std::clamp(look.width, 1, 2);
  const bool have_vram =
      video_ram.size() >= static_cast<size_t>(ibara::Cv1kBlitter::kVramWidth) * ibara::Cv1kBlitter::kVramHeight;
  auto shaped = [&](const BulletMark &mk) {
    return mk.w > 0 && mk.h > 0 && mk.w <= kMaxSide && mk.h <= kMaxSide && mk.drawn && have_vram;
  };
  // Calls f(i, j) for each opaque pixel of the bullet's shape: its source pixels' opaque bit, flipped as the draw flips
  // them.
  auto each_opaque = [&](const BulletMark &mk, auto &&f) {
    for (int j = 0; j < mk.h; ++j) {
      const int sy = (mk.src_y + (mk.flip_y ? mk.h - 1 - j : j)) & (ibara::Cv1kBlitter::kVramHeight - 1);
      const uint32_t *row = video_ram.data() + static_cast<size_t>(sy) * ibara::Cv1kBlitter::kVramWidth;
      for (int i = 0; i < mk.w; ++i) {
        const int sx = (mk.src_x + (mk.flip_x ? mk.w - 1 - i : i)) & (ibara::Cv1kBlitter::kVramWidth - 1);
        if (row[sx] & 0x20000000u) f(i, j);
      }
    }
  };
  // The outline goes round each bullet and never over a bullet: first every bullet's opaque pixels on the screen, so a
  // ring is not painted over its neighbours' shapes (a dense burst stays bullets, ringed, and not a block of colour).
  const bool outline = look.style == BulletMarkStyle::kOutline && have_vram;
  const size_t screen = outline ? static_cast<size_t>(kScreenW) * kScreenH : 0;
  if (outline) {
    scratch.assign(screen, 0);
    for (const BulletMark &mk : marks)
      if (shaped(mk))
        each_opaque(mk, [&](int i, int j) {
          const int x = mk.x + i, y = mk.y + j;
          if (x >= 0 && x < kScreenW && y >= 0 && y < kScreenH) scratch[static_cast<size_t>(y) * kScreenW + x] = 1;
        });
  }
  for (const BulletMark &mk : marks) {
    if (mk.w <= 0 || mk.h <= 0 || mk.w > kMaxSide || mk.h > kMaxSide) continue;
    if (!shaped(mk) || look.style == BulletMarkStyle::kBox) {
      box(mk, width);
      continue;
    }
    // The sprite's own shape, with a border of `width`, after the screen's (outline only).
    const int mw = mk.w + 2 * width, mh = mk.h + 2 * width;
    const size_t area = static_cast<size_t>(mw) * mh;
    scratch.resize(screen + 2 * area);  // the shape, then the shape widened across
    std::fill(scratch.begin() + static_cast<std::ptrdiff_t>(screen), scratch.end(), uint8_t{0});
    uint8_t *own = scratch.data() + screen;
    each_opaque(mk, [&](int i, int j) { own[static_cast<size_t>(j + width) * mw + i + width] = 1; });
    if (look.style == BulletMarkStyle::kTint) {
      const int a = std::clamp(look.strength, 0, 255);
      const uint32_t cr = (colour >> 16) & 0xff, cg = (colour >> 8) & 0xff, cb = colour & 0xff;
      for (int j = 0; j < mk.h; ++j)
        for (int i = 0; i < mk.w; ++i) {
          if (!own[static_cast<size_t>(j + width) * mw + i + width]) continue;
          const int x = mk.x + i, y = mk.y + j;
          if (x < 0 || x >= kScreenW || y < 0 || y >= kScreenH) continue;
          uint32_t &p = picture[static_cast<size_t>(y) * kScreenW + x];
          const uint32_t r = ((p >> 16) & 0xff) * (255 - a) / 255 + cr * a / 255;
          const uint32_t g = ((p >> 8) & 0xff) * (255 - a) / 255 + cg * a / 255;
          const uint32_t b = (p & 0xff) * (255 - a) / 255 + cb * a / 255;
          p = (p & 0xff000000u) | (r << 16) | (g << 8) | b;
        }
      continue;
    }
    // The outline: every pixel outside the shape within `width` of it (the square round it: the shape widened across,
    // then down), and in no bullet's shape.
    const uint8_t *shape = own;
    uint8_t *across = own + area;
    const uint8_t *bullets = scratch.data();
    bool any = false;
    for (int j = 0; j < mh; ++j) {
      const uint8_t *row = shape + static_cast<size_t>(j) * mw;
      for (int i = 0; i < mw; ++i) {
        if (!row[i]) continue;
        any = true;
        for (int ii = std::max(0, i - width); ii <= std::min(mw - 1, i + width); ++ii)
          across[static_cast<size_t>(j) * mw + ii] = 1;
      }
    }
    if (!any) {
      box(mk, width);  // a draw with no opaque pixel: its box
      continue;
    }
    for (int j = 0; j < mh; ++j)
      for (int i = 0; i < mw; ++i) {
        if (shape[static_cast<size_t>(j) * mw + i]) continue;
        bool near = false;
        for (int jj = std::max(0, j - width); jj <= std::min(mh - 1, j + width) && !near; ++jj)
          near = across[static_cast<size_t>(jj) * mw + i] != 0;
        if (!near) continue;
        const int x = mk.x - width + i, y = mk.y - width + j;
        if (x >= 0 && x < kScreenW && y >= 0 && y < kScreenH && !bullets[static_cast<size_t>(y) * kScreenW + x])
          picture[static_cast<size_t>(y) * kScreenW + x] = colour;
      }
  }
}

}  // namespace rg
