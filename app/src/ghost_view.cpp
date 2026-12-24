// The ghost on the screen (ghost_view.h).
#include "ghost_view.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace rg {
namespace {

constexpr int kW = 240, kH = 320;  // the upright picture
constexpr int kBoardW = ibara::Machine::kScreenWidth, kBoardH = ibara::Machine::kScreenHeight;
constexpr int kVramW = ibara::Cv1kBlitter::kVramWidth, kVramH = ibara::Cv1kBlitter::kVramHeight;
constexpr int kClipMargin = 32;  // the screen's clip reaches this far round it (cv1k_blitter.cpp, set_screen_clip)
constexpr uint32_t kOpaque = 1u << 29;  // a video RAM pen's opaque bit (Cv1kBlitter::vram)

// The ship's part of video RAM, each game's (museum_recipes.cpp: kIbaraShip, kBlkShip, kPinkPlayer).
constexpr GhostLook kLooks[] = {
    {"ibara", 1792, 0, 2048, 256},
    {"ibarablk", 1792, 0, 2048, 256},
    {"pinkswts", 0, 3584, 256, 3840},
};

// The paint: a light outline over a faint body, both cool and pale whatever the ship's own colours.
constexpr int kOutlineAlpha = 200, kBodyAlpha = 92, kRimAlpha = 120;  // of 255
constexpr uint32_t kOutline = 0xF4F0FF, kGoldOutline = 0xFFD98A, kRim = 0x1C1430;
constexpr float kBackFade = 0.55f;  // coming back after a hit: fainter
// The ground (GhostView::ground): tiles this wide, in runs this long; layers this wide.
constexpr int kTile = 32, kWideLayer = 160;
constexpr size_t kTileRun = 12;
// A list of fewer draws adds to the picture its buffer holds (bullets.cpp's kFullList: the field alone takes hundreds);
// a buffer's draws kept at most.
constexpr size_t kFullList = 32, kMostKept = 8192;

uint32_t lerp_rgb(uint32_t under, uint32_t over, int a) {
  auto ch = [&](int s) {
    const int u = static_cast<int>((under >> s) & 0xFF), o = static_cast<int>((over >> s) & 0xFF);
    return static_cast<uint32_t>(u + ((o - u) * a + 127) / 255) << s;
  };
  return ch(16) | ch(8) | ch(0);
}

// The pen a draw puts at its pixel (px, py) (from its top-left, the board's way round), as the blitter reads it.
uint32_t source_pen(const ScreenDraw &d, const std::vector<uint32_t> &vram, int px, int py) {
  const int sx = d.flip_x ? d.src_x + d.w - 1 - px : d.src_x + px;
  const int sy = d.flip_y ? d.src_y + d.h - 1 - py : d.src_y + py;
  if (sx < 0 || sy < 0 || sx >= kVramW || sy >= kVramH) return 0;
  return vram[static_cast<size_t>(sy) * kVramW + static_cast<size_t>(sx)];
}

bool overlaps(const SDL_Rect &a, const SDL_Rect &b) {
  return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}

}  // namespace

const GhostLook *ghost_look(std::string_view game_id) {
  for (const GhostLook &l : kLooks)
    if (game_id == l.game) return &l;
  return nullptr;
}

void GhostView::reset(std::string_view game_id) {
  if (game_id != game_) {
    shape_ = pale_ = pale_gold_ = ArtImage{};
    dx_ = dy_ = 0;
    offsets_.clear();
    offset_samples_ = 0;
  }
  game_ = std::string(game_id);
  look_ = ghost_look(game_id);
  catching_ = nullptr;
  now_.clear();
  buffers_ = {};
  drawn_ = shown_ = -1;
  both_.clear();
  ahead_.clear();
  ahead_catch_.clear();
  ahead_frames_ = 0;
  said_ = {};
  known_ = 0;
  present_ = {};
  samples_ = 0;
  straight_ = 0;
  still_ = 0;
  drawn_box_ = {};
}

void GhostView::watch(ibara::Machine &m) {
  if (!look_) return;
  now_.clear();
  caught_x_ = caught_y_ = -1;
  catching_ = &now_;
  m.set_blit_watcher(this);
}

void GhostView::keep_list(const std::vector<ScreenDraw> &list, int bx, int by) {
  int k = -1;
  for (int i = 0; i < 2; ++i)
    if (buffers_[static_cast<size_t>(i)].valid && buffers_[static_cast<size_t>(i)].x == bx &&
        buffers_[static_cast<size_t>(i)].y == by)
      k = i;
  if (k >= 0 && list.size() < kFullList) {
    // A few draws over the picture the buffer holds: added to its draws (one already there, as a repeated "game over"
    // is, not again), so the ghost goes under them and under all that picture still shows.
    Buffer &b = buffers_[static_cast<size_t>(k)];
    for (const ScreenDraw &d : list) {
      if (b.draws.size() >= kMostKept) break;
      const auto same = [&](const ScreenDraw &e) {
        return e.src_x == d.src_x && e.src_y == d.src_y && e.w == d.w && e.h == d.h && e.x == d.x && e.y == d.y &&
               e.transparent == d.transparent && e.blended == d.blended && e.flip_x == d.flip_x && e.flip_y == d.flip_y;
      };
      if (std::none_of(b.draws.begin() + static_cast<std::ptrdiff_t>(b.whole), b.draws.end(), same)) b.draws.push_back(d);
    }
    drawn_ = k;
    return;
  }
  // A whole list: the buffer's picture from nothing. Not one of the two known: the one not drawn last.
  if (k < 0) k = !buffers_[0].valid ? 0 : !buffers_[1].valid ? 1 : drawn_ == 0 ? 1 : 0;
  Buffer &b = buffers_[static_cast<size_t>(k)];
  b.x = bx;
  b.y = by;
  b.valid = true;
  b.draws = list;
  b.whole = list.size();
  drawn_ = k;
}

void GhostView::unwatch(ibara::Machine &m) {
  if (!catching_) return;
  m.set_blit_watcher(nullptr);
  catching_ = nullptr;
  // No list ran (slowdown): the buffers hold what they held, and the board shows one of them again.
  if (!now_.empty()) keep_list(now_, caught_x_, caught_y_);
  shown_ = -1;
  for (int i = 0; i < 2; ++i) {
    const Buffer &b = buffers_[static_cast<size_t>(i)];
    if (b.valid && b.x == static_cast<int>(m.scroll_x()) && b.y == static_cast<int>(m.scroll_y())) shown_ = i;
  }
  both_.clear();
  for (const Buffer &b : buffers_)
    if (b.valid) both_.insert(both_.end(), b.draws.begin(), b.draws.end());
}

void GhostView::watch_ahead(ibara::Machine &m) {
  if (!look_) return;
  ahead_catch_.clear();
  catching_ = &ahead_catch_;
  m.set_blit_watcher(this);
}

void GhostView::unwatch_ahead(ibara::Machine &m, int frames) {
  if (!catching_) return;
  m.set_blit_watcher(nullptr);
  catching_ = nullptr;
  // The frames run ahead's draws; where they ran less than a whole list (no list, or a few draws over a picture of
  // before), what both buffers hold too: the picture run ahead to is one of theirs, or drawn over one.
  ahead_ = ahead_catch_;
  if (ahead_catch_.size() < kFullList) ahead_.insert(ahead_.begin(), both_.begin(), both_.end());
  ahead_frames_ = frames;
}

void GhostView::begin(ibara::Cv1kBlitter::Part part, const ibara::Cv1kBlitter::DrawOp *op) {
  if (part != ibara::Cv1kBlitter::Part::draw || !op || !catching_) return;
  // Only the draws onto the screen: its clip is the screen's (set_screen_clip), not the whole of video RAM.
  if (op->clip.max_x - op->clip.min_x != kBoardW - 1 + 2 * kClipMargin) return;
  ScreenDraw d;
  d.src_x = static_cast<int16_t>(op->params.src_x);
  d.src_y = static_cast<int16_t>(op->params.src_y);
  d.w = static_cast<int16_t>(std::min(op->params.dimx, 0x7fff));
  d.h = static_cast<int16_t>(std::min(op->params.dimy, 0x7fff));
  d.x = static_cast<int16_t>(std::clamp(op->params.dst_x_start - (op->clip.min_x + kClipMargin), -0x4000, 0x4000));
  d.y = static_cast<int16_t>(std::clamp(op->params.dst_y_start - (op->clip.min_y + kClipMargin), -0x4000, 0x4000));
  // Wholly off the screen: nothing of it is seen.
  if (d.x >= kBoardW || d.y >= kBoardH || d.x + d.w <= 0 || d.y + d.h <= 0) return;
  d.transparent = op->kind.transparent;
  d.blended = op->kind.blended;
  d.flip_x = op->kind.flipx;
  d.flip_y = op->params.flipy;
  catching_->push_back(d);
  caught_x_ = op->clip.min_x + kClipMargin;  // the corner of the buffer it draws (Cv1kBlitter::set_screen_clip)
  caught_y_ = op->clip.min_y + kClipMargin;
}

bool GhostView::ship_draw(const ScreenDraw &d) const {
  return look_ && !d.blended && d.src_x >= look_->x0 && d.src_x < look_->x1 && d.src_y >= look_->y0 && d.src_y < look_->y1;
}

std::vector<size_t> GhostView::ship_draws(const std::vector<ScreenDraw> &draws, int x, int y, SDL_Rect &box) const {
  std::vector<size_t> mine;
  box = {};
  int x0 = kW * 4, y0 = kH * 4, x1 = -kW * 4, y1 = -kH * 4;
  for (size_t i = 0; i < draws.size(); ++i) {
    if (!ship_draw(draws[i])) continue;
    const SDL_Rect r = draws[i].upright();
    const int cx = r.x + r.w / 2, cy = r.y + r.h / 2;
    if (std::abs(cx - x) > kNear || std::abs(cy - y) > kNear) continue;
    mine.push_back(i);
    x0 = std::min(x0, r.x);
    y0 = std::min(y0, r.y);
    x1 = std::max(x1, r.x + r.w);
    y1 = std::max(y1, r.y + r.h);
  }
  if (!mine.empty()) box = {x0, y0, x1 - x0, y1 - y0};
  return mine;
}

void GhostView::cut(const std::vector<ScreenDraw> &draws, const std::vector<size_t> &mine, const SDL_Rect &box,
                    const std::vector<uint32_t> &vram, int x, int y) {
  ArtImage im;
  im.w = box.w;
  im.h = box.h;
  im.px.assign(static_cast<size_t>(im.w) * static_cast<size_t>(im.h), 0);
  int opaque = 0;
  for (const size_t i : mine) {
    const ScreenDraw &d = draws[i];
    for (int py = 0; py < d.h; ++py)
      for (int px = 0; px < d.w; ++px) {
        const uint32_t pen = source_pen(d, vram, px, py);
        if (d.transparent && !(pen & kOpaque)) continue;
        // The board's (x + px, y + py) is the upright picture's (y + py, 319 - x - px).
        const int ux = d.y + py - box.x, uy = kBoardW - 1 - (d.x + px) - box.y;
        if (ux < 0 || uy < 0 || ux >= im.w || uy >= im.h) continue;
        uint32_t &out = im.px[static_cast<size_t>(uy) * static_cast<size_t>(im.w) + static_cast<size_t>(ux)];
        if (!out) ++opaque;
        out = 0xFF000000u | (pen & 0xFFFFFF);
      }
  }
  if (opaque < 24) return;  // a scrap, not the ship
  shape_ = im;
  dx_ = box.x - x;
  dy_ = box.y - y;
  // The paint: the shape's edge (an opaque pixel beside a clear one or the box's edge) as the outline, its inside as
  // the body, the body's light taken from the ship's own shading.
  auto make = [&](uint32_t outline) {
    ArtImage p = im;
    for (int py = 0; py < im.h; ++py)
      for (int px = 0; px < im.w; ++px) {
        const uint32_t s = im.px[static_cast<size_t>(py) * static_cast<size_t>(im.w) + static_cast<size_t>(px)];
        uint32_t &o = p.px[static_cast<size_t>(py) * static_cast<size_t>(im.w) + static_cast<size_t>(px)];
        auto clear = [&](int qx, int qy) {
          return qx < 0 || qy < 0 || qx >= im.w || qy >= im.h ||
                 !im.px[static_cast<size_t>(qy) * static_cast<size_t>(im.w) + static_cast<size_t>(qx)];
        };
        if (!s) {
          // A clear pixel beside the shape: a thin dark rim, so the light outline reads on a light ground too.
          const bool rim = !clear(px - 1, py) || !clear(px + 1, py) || !clear(px, py - 1) || !clear(px, py + 1);
          o = rim ? static_cast<uint32_t>(kRimAlpha) << 24 | kRim : 0;
          continue;
        }
        const bool edge = clear(px - 1, py) || clear(px + 1, py) || clear(px, py - 1) || clear(px, py + 1);
        if (edge) {
          o = static_cast<uint32_t>(kOutlineAlpha) << 24 | outline;
        } else {
          const int r = static_cast<int>((s >> 16) & 0xFF), g = static_cast<int>((s >> 8) & 0xFF), b = static_cast<int>(s & 0xFF);
          const int lum = (r * 77 + g * 150 + b * 29) >> 8;
          // Pale: most of the way to the outline's light, the ship's shading kept as a little of it.
          const int v = 170 + lum * 85 / 255;
          const uint32_t c = static_cast<uint32_t>(std::min(255, v - 8)) << 16 | static_cast<uint32_t>(std::min(255, v - 12)) << 8 |
                             static_cast<uint32_t>(std::min(255, v + 10));
          o = static_cast<uint32_t>(kBodyAlpha) << 24 | c;
        }
      }
    return p;
  };
  pale_ = make(kOutline);
  pale_gold_ = make(kGoldOutline);
}

void GhostView::after_frame(const ibara::Machine &m, const GhostFollower &follower) {
  if (!look_) return;
  said_[2] = said_[1];
  said_[1] = said_[0];
  said_[0] = follower.now();
  known_ = std::min(known_ + 1, 3);
  present_[1] = present_[0];
  present_[0] = follower.present().sample();
  samples_ = std::min(samples_ + 1, 2);
  // Straight: flying, and across where it was the frame before.
  const GhostSample &p = present_[0], &q = present_[1];
  if (samples_ >= 2 && p.frame.ship == GhostShip::kOn && q.frame.ship == GhostShip::kOn && p.frame.across == q.frame.across)
    ++straight_;
  else
    straight_ = 0;
  // Still: flying, and where it was the frame before, across and up.
  if (samples_ >= 2 && p.frame.ship == GhostShip::kOn && q.frame.ship == GhostShip::kOn && p.frame.across == q.frame.across &&
      p.frame.up == q.frame.up && p.pan == q.pan)
    ++still_;
  else
    still_ = 0;
  // This frame's draws place things where work RAM had them after the frame before.
  drawn_box_[0] = drawn_box_[1];
  drawn_box_[1] = {};
  if (samples_ < 2 || q.frame.ship == GhostShip::kOut) return;
  const int x = q.frame.across - q.pan, y = kH - 1 - q.frame.up;
  SDL_Rect box;
  const std::vector<size_t> mine = ship_draws(now_, x, y, box);
  if (mine.empty()) return;
  drawn_box_[1] = box;
  // Cut once it has flown straight (the frame before too: its picture is this frame's draws).
  if (!has_shape() && q.frame.ship == GhostShip::kOn && straight_ > kStraightFor) {
    cut(now_, mine, box, m.video_ram(), x, y);
    offsets_.clear();
    offset_samples_ = 0;
    return;
  }
  // Where the shape stands from the place: the offset seen most often after the cut in frames where the ship stands
  // still, drawn its straight size; the cut's own offset until then. The place is kept in whole pixels (cut down) and
  // the game draws from its fraction, so the ship stands at one offset or the next pixel's as the fraction lies, the
  // ghost's fraction is not known, and the ghost may stand a pixel from where the game would draw it (findings.md,
  // "A pixel off"). While moving, both come as often; standing still, one place's fraction is counted many times.
  if (has_shape() && still_ >= kStillFor && offset_samples_ < kOffsetSamples && box.w == shape_.w && box.h == shape_.h) {
    const int ox = box.x - x, oy = box.y - y;
    ++offset_samples_;
    int &n = offsets_[(ox + 512) * 1024 + (oy + 512)];
    ++n;
    if (n > offsets_[(dx_ + 512) * 1024 + (dy_ + 512)]) {
      dx_ = ox;
      dy_ = oy;
    }
  }
}

const std::vector<ScreenDraw> &GhostView::shown_draws(int ahead) const {
  // The picture after a frame shows the buffer the board scrolls to; one frame on, the buffer the last list drew. Where
  // that is not known (the board's first lists), both buffers' draws: the ghost is hidden under more, never under less.
  if (ahead <= 0) return shown_ >= 0 ? buffers_[static_cast<size_t>(shown_)].draws : both_;
  if (ahead == 1) return drawn_ >= 0 ? buffers_[static_cast<size_t>(drawn_)].draws : both_;
  return ahead_;
}

GhostView::Plan GhostView::plan(int ahead) const {
  Plan p;
  const int k = std::clamp(2 - ahead, 0, 2);
  if (!look_ || !has_shape() || known_ <= k) return p;
  p.now = said_[static_cast<size_t>(k)];
  const GhostNow &n = p.now;
  if (n.relation != GhostNow::Relation::kTogether) return p;
  if (n.ship.ship != GhostShip::kOn && n.ship.ship != GhostShip::kBack) return p;
  p.x = n.x;
  p.y = n.y;
  p.box = {n.x + dx_, n.y + dy_, shape_.w, shape_.h};
  p.shown = overlaps(p.box, {0, 0, kW, kH});
  return p;
}

bool GhostView::ground(const std::vector<ScreenDraw> &draws, size_t i) const {
  // GUESS (findings.md, "The ghost on the screen"): the three games draw their ground as layers of tiles 32 wide and
  // 32 or more long, one after another in long runs (a layer a run of some hundred), and the sea's light as lines
  // wider than the screen; everything on the ground (enemies, bullets, shots, items, the score) is drawn in sprites of
  // other sizes, or a few of a size at a time. A run of a dozen tiles counts as ground.
  auto tile = [&](const ScreenDraw &t) { return t.w == kTile && t.h >= kTile && !ship_draw(t); };
  const ScreenDraw &d = draws[i];
  if (ship_draw(d)) return false;
  if (d.w >= kWideLayer) return true;
  if (!tile(d)) return false;
  size_t a = i, b = i;
  while (a > 0 && tile(draws[a - 1])) --a;
  while (b + 1 < draws.size() && tile(draws[b + 1])) ++b;
  return b - a + 1 >= kTileRun;
}

int GhostView::paint(std::vector<uint32_t> &upright, const std::vector<uint32_t> &vram, int ahead) const {
  const Plan p = plan(ahead);
  if (!p.shown || upright.size() != static_cast<size_t>(kW) * kH) return 0;
  // What lies over the ghost: every pixel of a draw on the ground (not the ground itself) inside its box.
  const SDL_Rect box = p.box;
  std::vector<uint8_t> over(static_cast<size_t>(box.w) * static_cast<size_t>(box.h), 0);
  const std::vector<ScreenDraw> &draws = shown_draws(ahead);
  for (size_t i = 0; i < draws.size(); ++i) {
    const ScreenDraw &d = draws[i];
    if (!overlaps(d.upright(), box) || ground(draws, i)) continue;
    for (int py = 0; py < d.h; ++py) {
      const int ux = d.y + py - box.x;
      if (ux < 0 || ux >= box.w) continue;
      for (int px = 0; px < d.w; ++px) {
        const int uy = kBoardW - 1 - (d.x + px) - box.y;
        if (uy < 0 || uy >= box.h) continue;
        if (d.transparent && !(source_pen(d, vram, px, py) & kOpaque)) continue;
        over[static_cast<size_t>(uy) * static_cast<size_t>(box.w) + static_cast<size_t>(ux)] = 1;
      }
    }
  }
  const ArtImage &im = p.now.bombing ? pale_gold_ : pale_;
  const float fade = p.now.ship.ship == GhostShip::kBack ? kBackFade : 1.0f;
  int painted = 0;
  for (int py = 0; py < im.h; ++py) {
    const int y = box.y + py;
    if (y < 0 || y >= kH) continue;
    for (int px = 0; px < im.w; ++px) {
      const int x = box.x + px;
      if (x < 0 || x >= kW) continue;
      const uint32_t c = im.px[static_cast<size_t>(py) * static_cast<size_t>(im.w) + static_cast<size_t>(px)];
      if (!(c >> 24) || over[static_cast<size_t>(py) * static_cast<size_t>(box.w) + static_cast<size_t>(px)]) continue;
      const int a = static_cast<int>(std::lround(static_cast<float>(c >> 24) * fade));
      uint32_t &u = upright[static_cast<size_t>(y) * kW + static_cast<size_t>(x)];
      u = lerp_rgb(u, c & 0xFFFFFF, a);
      ++painted;
    }
  }
  return painted;
}

}  // namespace rg
