#include "bullet_view.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>

#include "file_replace.h"
#include "machine.h"
#include "run_ahead.h"

namespace rg {
namespace {

constexpr int kBoardW = ibara::Machine::kScreenWidth, kBoardH = ibara::Machine::kScreenHeight;

double us_since(std::chrono::steady_clock::time_point t) {
  return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t).count();
}

// A log of run-ahead's frames holds a list a frame: the first's alone is kept (the one the frame after shows).
void keep_first_list(std::vector<ibara::Cv1kBlitter::DrawRecord> &log) {
  if (log.empty()) return;
  const uint32_t first = log.front().list;
  log.erase(std::remove_if(log.begin(), log.end(), [first](const auto &d) { return d.list != first; }), log.end());
}

// The still file: a header, then the three pictures (BulletStill::looks), each pixel 4 bytes little-endian. The
// header's version changes with the looks, so a still drawn with other colours is not shown.
constexpr char kStillMagic[4] = {'R', 'G', 'B', 'S'};
uint32_t still_version() {
  return 2u ^ (kOutlineColour * 31u) ^ (kColourColour * 131u) ^ static_cast<uint32_t>(kColourStrength) << 24;
}

void put32(std::vector<uint8_t> &out, uint32_t v) {
  for (int i = 0; i < 4; ++i) out.push_back(static_cast<uint8_t>(v >> (8 * i)));
}
uint32_t get32(const uint8_t *p) {
  return uint32_t{p[0]} | uint32_t{p[1]} << 8 | uint32_t{p[2]} << 16 | uint32_t{p[3]} << 24;
}

}  // namespace

BulletLook bullet_look(EnemyBullets choice) {
  switch (choice) {
    case EnemyBullets::kOutline: return {BulletMarkStyle::kOutline, kOutlineColour, 1, 0};
    case EnemyBullets::kColour: return {BulletMarkStyle::kTint, kColourColour, 1, kColourStrength};
    default: return {};
  }
}

void BulletView::attach(std::string_view game_id) {
  layout_ = bullet_layout(game_id);
  finder_.reset();
  ahead_finder_.reset();
  if (layout_) finder_.emplace(*layout_);
  running_ = false;
  ahead_frames_ = 0;
  ahead_ok_ = false;
}

void BulletView::forget() {
  if (finder_) finder_->forget();
  ahead_ok_ = false;
}

void BulletView::before_frame(ibara::Machine &m, bool on) {
  if (!on || !finder_) {
    if (running_) {
      // Off from here: nothing logged, nothing read, and the bullets of before forgotten.
      m.set_draw_log(nullptr);
      running_ = false;
      forget();
    }
    return;
  }
  // A board that went back or on (a state loaded, a replay restarted) is not the play the finder knows.
  if (!running_ || m.frame() != next_frame_) forget();
  running_ = true;
  finder_->begin_frame();
  m.set_draw_log(&finder_->log());
}

void BulletView::after_frame(const ibara::Machine &m) {
  if (!running_) return;
  const auto t = std::chrono::steady_clock::now();
  finder_->end_frame(m);
  const double us = us_since(t);
  next_frame_ = m.frame();
  ahead_ok_ = false;
  ++cost_.frames;
  cost_.finder_us += us;
  cost_.most_us = std::max(cost_.most_us, us);
}

void BulletView::before_ahead(ibara::Machine &m, int frames) {
  ahead_frames_ = running_ ? frames : 0;
  ahead_ok_ = false;
  // One frame ahead shows the buffer the last list drew (BulletFinder::drawn); two show the next list's, made from
  // the pool as the frame just run left it: a copy of the finder pairs it.
  if (ahead_frames_ < 2) return;
  if (!ahead_finder_) ahead_finder_.emplace(*layout_);
  *ahead_finder_ = *finder_;
  ahead_finder_->begin_frame();
  m.set_draw_log(&ahead_finder_->log());
}

void BulletView::after_ahead(ibara::Machine &m) {
  if (ahead_frames_ < 2) return;
  m.set_draw_log(nullptr);
  const auto t = std::chrono::steady_clock::now();
  keep_first_list(ahead_finder_->log());
  ahead_finder_->end_frame(m);
  cost_.finder_us += us_since(t);
  ahead_ok_ = true;
}

const std::vector<BulletMark> &BulletView::marks(int ahead) const {
  static const std::vector<BulletMark> none;
  if (!running_ || !finder_) return none;
  if (ahead <= 0) return finder_->shown();
  if (ahead == 1) return finder_->drawn();
  return ahead_ok_ && ahead_finder_ ? ahead_finder_->drawn() : none;
}

bool BulletView::draw(const std::vector<uint32_t> &board, const std::vector<uint32_t> &vram, EnemyBullets choice,
                      int ahead, std::vector<uint32_t> &out) {
  if (choice == EnemyBullets::kOff) return false;
  const std::vector<BulletMark> &shown = marks(ahead);
  if (shown.empty()) return false;
  const auto t = std::chrono::steady_clock::now();
  out = board;
  draw_bullet_marks(out, vram, shown, bullet_look(choice), scratch_);
  cost_.marks_us += us_since(t);
  ++cost_.drawn;
  return true;
}

bool BulletView::look_ahead(ibara::Machine &m, std::vector<uint32_t> &picture, std::vector<BulletMark> &marks) {
  if (!layout_) return false;
  BulletFinder f(*layout_);
  f.set_hold_back(false);  // one list alone: every bullet's source is new to it
  f.end_frame(m);  // the pool as the board stands: what its next list is made from
  f.begin_frame();
  m.set_draw_log(&f.log());
  ibara::RunAhead ahead;
  const bool ran = ahead.run(m, 2);
  // The finder of play, if it runs, logs the next frame again (before_frame).
  m.set_draw_log(nullptr);
  if (!ran) return false;
  keep_first_list(f.log());
  f.end_frame(m);
  marks = f.drawn();
  picture = ahead.screen();
  return !marks.empty();
}

bool make_bullet_still(const std::vector<uint32_t> &board, const std::vector<uint32_t> &vram,
                       const std::vector<BulletMark> &marks, BulletStill &out, std::vector<uint8_t> &scratch) {
  constexpr int kW = BulletStill::kW, kH = BulletStill::kH;
  constexpr int kUw = kBoardH, kUh = kBoardW;  // the upright picture
  if (board.size() < static_cast<size_t>(kBoardW) * kBoardH) return false;
  // Each bullet's middle, upright (across is the board's y, down the board's x from the right).
  struct P {
    float x, y;
  };
  std::vector<P> at;
  for (const BulletMark &mk : marks) {
    const float bx = mk.x + mk.w * 0.5f, by = mk.y + mk.h * 0.5f;
    if (bx < 0 || bx >= kBoardW || by < 0 || by >= kBoardH) continue;
    at.push_back({by, static_cast<float>(kBoardW - 1) - bx});
  }
  if (at.empty()) return false;
  // Where they are thickest: the bullet with the most others in a window round it; the window on their middle.
  size_t best = 0, best_n = 0;
  for (size_t i = 0; i < at.size(); ++i) {
    size_t n = 0;
    for (const P &q : at) n += std::fabs(q.x - at[i].x) <= kW / 2 - 6 && std::fabs(q.y - at[i].y) <= kH / 2 - 5;
    if (n > best_n) best_n = n, best = i;
  }
  float sx = 0, sy = 0;
  size_t n = 0;
  for (const P &q : at)
    if (std::fabs(q.x - at[best].x) <= kW / 2 - 6 && std::fabs(q.y - at[best].y) <= kH / 2 - 5)
      sx += q.x, sy += q.y, ++n;
  const int x0 = std::clamp(static_cast<int>(std::lround(sx / static_cast<float>(n))) - kW / 2, 0, kUw - kW);
  const int y0 = std::clamp(static_cast<int>(std::lround(sy / static_cast<float>(n))) - kH / 2, 0, kUh - kH);
  size_t inside = 0;
  for (const P &q : at) inside += q.x >= x0 && q.x < x0 + kW && q.y >= y0 && q.y < y0 + kH;
  std::vector<uint32_t> pic;
  for (int look = 0; look < 3; ++look) {
    const std::vector<uint32_t> *src = &board;
    if (look) {
      pic = board;
      draw_bullet_marks(pic, vram, marks, bullet_look(static_cast<EnemyBullets>(look)), scratch);
      src = &pic;
    }
    std::vector<uint32_t> &dst = out.looks[look];
    dst.assign(static_cast<size_t>(kW) * kH, 0);
    for (int y = 0; y < kH; ++y)
      for (int x = 0; x < kW; ++x)
        dst[static_cast<size_t>(y) * kW + x] =
            (*src)[static_cast<size_t>(x0 + x) * kBoardW + (kBoardW - 1 - (y0 + y))] & 0xffffff;
  }
  out.ok = true;
  out.sample = false;
  out.bullets = inside;
  out.cx = x0 + kW / 2;
  out.cy = y0 + kH / 2;
  return true;
}

BulletStill sample_bullet_still() {
  constexpr int kW = BulletStill::kW, kH = BulletStill::kH;
  BulletStill s;
  s.ok = s.sample = true;
  // A dark ground, crimson low to navy high, and round bullets in the games' own manner: a pale core in a coloured rim.
  struct Disc {
    float x, y, r;
    uint32_t rim;
  };
  // The row shows the middle rows (about 11 to 29 at 1080 lines) with the caption low at the left (Ui::
  // draw_bullet_still): the discs there lie above it, the bigger ones right of it.
  const Disc discs[] = {{14, 14, 3.5f, 0x3a7bff}, {32, 13.5f, 3.5f, 0xb070ff}, {50, 14.5f, 3.5f, 0xff8a3c},
                        {70, 18, 4.5f, 0x3a7bff}, {87, 23, 3.5f, 0xb070ff}, {104, 17, 4.5f, 0xff8a3c}};
  auto ground = [](int x, int y) {
    const float f = static_cast<float>(y) / (kH - 1), w = 0.5f + 0.5f * std::sin(static_cast<float>(x) * 0.09f);
    const int r = static_cast<int>(26 + 40 * f + 10 * w), g = static_cast<int>(18 + 6 * f),
              b = static_cast<int>(52 - 20 * f);
    return static_cast<uint32_t>(r << 16 | g << 8 | b);
  };
  auto mix = [](uint32_t a, uint32_t b, int t) {  // t of 255 toward b
    uint32_t o = 0;
    for (int sh = 0; sh <= 16; sh += 8) {
      const int ca = static_cast<int>(a >> sh & 0xff), cb = static_cast<int>(b >> sh & 0xff);
      o |= static_cast<uint32_t>(ca + (cb - ca) * t / 255) << sh;
    }
    return o;
  };
  for (std::vector<uint32_t> &l : s.looks) l.assign(static_cast<size_t>(kW) * kH, 0);
  for (int y = 0; y < kH; ++y)
    for (int x = 0; x < kW; ++x) {
      uint32_t p = ground(x, y);
      int in = -1;  // the disc it is in, or the ring round it (-2 - disc)
      for (int d = 0; d < static_cast<int>(std::size(discs)); ++d) {
        const float dist = std::hypot(x + 0.5f - discs[d].x, y + 0.5f - discs[d].y);
        if (dist <= discs[d].r) {
          in = d;
          const float k = dist / discs[d].r;
          p = mix(0xfff4fa, discs[d].rim, static_cast<int>(std::clamp(k * k * 255.0f, 0.0f, 255.0f)));
          break;
        }
        if (dist <= discs[d].r + 1.0f && in == -1) in = -2 - d;
      }
      const size_t i = static_cast<size_t>(y) * kW + x;
      s.looks[0][i] = p;
      s.looks[1][i] = in <= -2 ? kOutlineColour : p;
      s.looks[2][i] = in >= 0 ? mix(p, kColourColour, kColourStrength) : p;
    }
  s.bullets = std::size(discs);
  return s;
}

bool save_bullet_still(const std::filesystem::path &file, const BulletStill &still) {
  if (!still.ok || still.sample) return false;
  std::vector<uint8_t> bytes(kStillMagic, kStillMagic + 4);
  put32(bytes, still_version());
  put32(bytes, BulletStill::kW);
  put32(bytes, BulletStill::kH);
  put32(bytes, static_cast<uint32_t>(still.bullets));
  for (const std::vector<uint32_t> &l : still.looks) {
    if (l.size() != static_cast<size_t>(BulletStill::kW) * BulletStill::kH) return false;
    for (const uint32_t p : l) put32(bytes, p);
  }
  std::error_code ec;
  std::filesystem::create_directories(file.parent_path(), ec);
  std::filesystem::path tmp = file;
  tmp += ".tmp";
  {
    std::ofstream o(tmp, std::ios::binary);
    o.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!o) return false;
  }
  replace_file(tmp, file, ec);
  return !ec;
}

bool load_bullet_still(const std::filesystem::path &file, BulletStill &still) {
  constexpr size_t kArea = static_cast<size_t>(BulletStill::kW) * BulletStill::kH;
  std::ifstream in(file, std::ios::binary);
  if (!in) return false;
  std::vector<uint8_t> b((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  if (b.size() != 20 + 3 * kArea * 4 || std::memcmp(b.data(), kStillMagic, 4) != 0) return false;
  if (get32(&b[4]) != still_version() || get32(&b[8]) != BulletStill::kW || get32(&b[12]) != BulletStill::kH)
    return false;
  BulletStill s;
  s.bullets = get32(&b[16]);
  const uint8_t *p = b.data() + 20;
  for (std::vector<uint32_t> &l : s.looks) {
    l.resize(kArea);
    for (uint32_t &px : l) px = get32(p) & 0xffffff, p += 4;
  }
  s.ok = true;
  still = std::move(s);
  return true;
}

}  // namespace rg
