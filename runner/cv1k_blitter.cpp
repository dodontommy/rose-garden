// license:BSD-3-Clause
// copyright-holders:David Haywood, Luca Elia, MetalliC
// Adapted from MAME 0.289 src/mame/cave/cv1k_v.cpp, cv1k_v.h, cv1k_v_in.ipp, cv1k_v_pixel.ipp and
// cv1k_v_blit0.cpp to cv1k_v_blit8.cpp (see cv1k_blitter.h). MAME builds its 520 draw functions from the .ipp files
// with macros; here they are one template with the same switches.
#include "cv1k_blitter.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <utility>

#include "sh3.h"

namespace ibara {
namespace {

constexpr uint32_t kFirmwareBits = 2323240;
constexpr size_t kFirmwareBytes = 290405;

// cv1k_v.cpp's constants.
constexpr int kVramClkNs = 13;
constexpr int kSramClkNs = 20;
constexpr int kVramHLinePeriodNs = 63600;
constexpr int kVramHLineDurationNs = 2160;
constexpr int kDrawOperationSizeBytes = 20;
constexpr int kClipOperationSizeBytes = 2;
constexpr int kClipMargin = 32;
// cv1k_v.h
constexpr int kOperationChunkSizeBytes = 64;
constexpr int kOperationReadChunkIntervalNs = 700;

constexpr uint32_t kTransparentBit = 0x20000000;

void combine(uint32_t &reg, uint32_t data, uint32_t mask) { reg = (reg & ~mask) | (data & mask); }

// device_reset's tables: colrtable, colrtable_rev and the pre-clamped colrtable_add.
struct Tables {
  uint8_t mul[0x20][0x40];
  uint8_t rev[0x20][0x40];
  uint8_t add[0x20][0x20];
  Tables() : mul{}, rev{}, add{} {
    for (int y = 0; y < 0x40; y++)
      for (int x = 0; x < 0x20; x++) {
        mul[x][y] = static_cast<uint8_t>(std::min((x * y) / 0x1f, 0x1f));
        rev[x ^ 0x1f][y] = static_cast<uint8_t>(std::min((x * y) / 0x1f, 0x1f));
      }
    for (int y = 0; y < 0x20; y++)
      for (int x = 0; x < 0x20; x++) add[x][y] = static_cast<uint8_t>(std::min(x + y, 0x1f));
  }
};
const Tables kTables;

using Clr = Cv1kBlitter::Clr;
using Rect = Cv1kBlitter::Rect;
using DrawParams = Cv1kBlitter::DrawParams;

// pen_to_clr and clr_t::to_pen for the "--t- ---- rrrr r--- gggg g--- bbbb b---" format; the channels are u8.
inline void pen_to_clr(uint32_t pen, Clr &c) {
  c.r = static_cast<uint8_t>(pen >> (16 + 3));
  c.g = static_cast<uint8_t>(pen >> (8 + 3));
  c.b = static_cast<uint8_t>(pen >> 3);
}
inline uint32_t to_pen(const Clr &c) {
  return (static_cast<uint32_t>(c.r) << (16 + 3)) | (static_cast<uint32_t>(c.g) << (8 + 3)) |
         (static_cast<uint32_t>(c.b) << 3);
}

// The destination half of the blend (cv1k_v_pixel.ipp, the part after "smode 0/2 cases are already split up"),
// with clr0 the source half. `s` is both the result and, for modes 1 and 5, an operand, channel by channel.
template <int D>
inline void blend_dest(Clr &s, const Clr &c0, const Clr &d, uint8_t d_alpha) {
  const auto &A = kTables.add;
  const auto &M = kTables.mul;
  const auto &R = kTables.rev;
  if constexpr (D == 0) {  // add_with_clr_mul_fixed(clr0, d_alpha, d)
    s.r = A[c0.r][M[d.r][d_alpha]];
    s.g = A[c0.g][M[d.g][d_alpha]];
    s.b = A[c0.b][M[d.b][d_alpha]];
  } else if constexpr (D == 1) {  // add_with_clr_mul_3param(clr0, d, s)
    s.r = A[c0.r][M[s.r][d.r]];
    s.g = A[c0.g][M[s.g][d.g]];
    s.b = A[c0.b][M[s.b][d.b]];
  } else if constexpr (D == 2) {  // add_with_clr_square(clr0, d): MAME uses clr0.r for all three channels
    s.r = A[c0.r][M[d.r][d.r]];
    s.g = A[c0.r][M[d.g][d.g]];
    s.b = A[c0.r][M[d.b][d.b]];
  } else if constexpr (D == 3 || D == 7) {  // add(clr0, d)
    s.r = A[c0.r][d.r];
    s.g = A[c0.g][d.g];
    s.b = A[c0.b][d.b];
  } else if constexpr (D == 4) {  // add_with_clr_mul_fixed_rev(clr0, d_alpha, d)
    s.r = A[c0.r][R[d_alpha][d.r]];
    s.g = A[c0.g][R[d_alpha][d.g]];
    s.b = A[c0.b][R[d_alpha][d.b]];
  } else if constexpr (D == 5) {  // add_with_clr_mul_rev_3param(clr0, d, s)
    s.r = A[c0.r][R[s.r][d.r]];
    s.g = A[c0.g][R[s.g][d.g]];
    s.b = A[c0.b][R[s.b][d.b]];
  } else {  // 6: add_with_clr_mul_rev_square(clr0, d)
    s.r = A[c0.r][R[d.r][d.r]];
    s.g = A[c0.g][R[d.g][d.g]];
    s.b = A[c0.b][R[d.b][d.b]];
  }
}

// The blended part of cv1k_v_pixel.ipp: source mode S, destination mode D.
template <int S, int D>
inline void blend(Clr &s, const Clr &d, uint8_t s_alpha, uint8_t d_alpha) {
  const auto &A = kTables.add;
  const auto &M = kTables.mul;
  const auto &R = kTables.rev;
  if constexpr (S == 0 && D == 0) {
    s.r = A[M[s_alpha][s.r]][M[d_alpha][d.r]];
    s.g = A[M[s_alpha][s.g]][M[d_alpha][d.g]];
    s.b = A[M[s_alpha][s.b]][M[d_alpha][d.b]];
  } else if constexpr (S == 0 && D == 1) {
    s.r = A[M[s_alpha][s.r]][M[s.r][d.r]];
    s.g = A[M[s_alpha][s.g]][M[s.g][d.g]];
    s.b = A[M[s_alpha][s.b]][M[s.b][d.b]];
  } else if constexpr (S == 0 && D == 5) {
    s.r = A[M[s_alpha][s.r]][R[s.r][d.r]];
    s.g = A[M[s_alpha][s.g]][R[s.g][d.g]];
    s.b = A[M[s_alpha][s.b]][R[s.b][d.b]];
  } else if constexpr (S == 0) {  // clr0.mul_fixed(s_alpha, s), then the destination mode
    const Clr c0{M[s_alpha][s.r], M[s_alpha][s.g], M[s_alpha][s.b]};
    blend_dest<D>(s, c0, d, d_alpha);
  } else if constexpr (S == 2 && D == 0) {
    s.r = A[M[d.r][s.r]][M[d_alpha][d.r]];
    s.g = A[M[d.g][s.g]][M[d_alpha][d.g]];
    s.b = A[M[d.b][s.b]][M[d_alpha][d.b]];
  } else if constexpr (S == 2) {  // clr0.mul_3param(s, d)
    const Clr c0{M[d.r][s.r], M[d.g][s.g], M[d.b][s.b]};
    blend_dest<D>(s, c0, d, d_alpha);
  } else {
    Clr c0;
    if constexpr (S == 1) {  // square(s)
      c0 = {M[s.r][s.r], M[s.g][s.g], M[s.b][s.b]};
    } else if constexpr (S == 3 || S == 7) {  // copy(s)
      c0 = s;
    } else if constexpr (S == 4) {  // mul_fixed_rev(s_alpha, s)
      c0 = {R[s_alpha][s.r], R[s_alpha][s.g], R[s_alpha][s.b]};
    } else if constexpr (S == 5) {  // mul_rev_square(s)
      c0 = {R[s.r][s.r], R[s.g][s.g], R[s.b][s.b]};
    } else {  // 6: mul_rev_3param(s, d)
      c0 = {R[d.r][s.r], R[d.g][s.g], R[d.b][s.b]};
    }
    blend_dest<D>(s, c0, d, d_alpha);
  }
}

constexpr int64_t kVramPixels = int64_t{Cv1kBlitter::kVramWidth} * Cv1kBlitter::kVramHeight;

// cv1k_v_in.ipp with cv1k_v_pixel.ipp: one draw function. MAME writes through a pointer into its 8192-pixel rows
// without a bounds check; GUESS: a pixel that would land outside the video RAM altogether (only possible with a
// clip window near its edge) is not written.
template <bool FlipX, bool Tint, bool Transparent, bool Blended, int SMode, int DMode, bool ReallySimple>
void draw_sprite(uint32_t *vram, const Rect &clip, const DrawParams &p) {
  int src_x = p.src_x, src_y = p.src_y, dimx = p.dimx, dimy = p.dimy;
  const int dst_x_start = p.dst_x_start, dst_y_start = p.dst_y_start;
  int yf;

  if constexpr (FlipX) src_x += (dimx - 1);

  if (p.flipy) {
    yf = -1;
    src_y += (dimy - 1);
  } else {
    yf = +1;
  }

  int starty = 0;
  const int dst_y_end = dst_y_start + dimy;
  if (dst_y_start < clip.min_y) starty = clip.min_y - dst_y_start;
  if (dst_y_end > clip.max_y) dimy -= (dst_y_end - 1) - clip.max_y;

  // If the source would wrap round an edge of the video RAM, MAME draws nothing.
  if constexpr (FlipX) {
    if ((src_x & 0x1fff) < ((src_x - (dimx - 1)) & 0x1fff)) return;
  } else {
    if ((src_x & 0x1fff) > ((src_x + (dimx - 1)) & 0x1fff)) return;
  }

  int startx = 0;
  const int dst_x_end = dst_x_start + dimx;
  if (dst_x_start < clip.min_x) startx = clip.min_x - dst_x_start;
  if (dst_x_end > clip.max_x) dimx -= (dst_x_end - 1) - clip.max_x;

  for (int y = starty; y < dimy; y++) {
    int64_t dst = int64_t{dst_y_start + y} * Cv1kBlitter::kVramWidth + dst_x_start + startx;
    int64_t end = dst + (dimx - startx);
    const int ysrc_index = ((src_y + yf * y) & 0x0fff) * Cv1kBlitter::kVramWidth;
    const uint32_t *gfx2 = vram + ysrc_index + (FlipX ? src_x - startx : src_x + startx);
    // The pixels outside the video RAM are not written (nor are their sources read, which changes nothing): the row's
    // span is cut to it once, rather than each pixel tested.
    if (dst < 0) {
      const int64_t skip = std::min<int64_t>(-dst, std::max<int64_t>(end - dst, 0));
      dst += skip;
      gfx2 += FlipX ? -skip : skip;
    }
    end = std::min(end, kVramPixels);
    for (; dst < end; ++dst, FlipX ? --gfx2 : ++gfx2) {
      const uint32_t pen = *gfx2;
      if constexpr (Transparent) {
        if (!(pen & kTransparentBit)) continue;
      }
      uint32_t &bmp = vram[dst];
      if constexpr (ReallySimple) {
        bmp = pen;
      } else {
        Clr s;
        pen_to_clr(pen, s);
        if constexpr (Tint) {  // s_clr.mul(tint_clr)
          s.r = kTables.mul[s.r][p.tint.r];
          s.g = kTables.mul[s.g][p.tint.g];
          s.b = kTables.mul[s.b][p.tint.b];
        }
        if constexpr (Blended) {
          Clr d;
          pen_to_clr(bmp, d);
          blend<SMode, DMode>(s, d, p.s_alpha, p.d_alpha);
        }
        bmp = to_pen(s) | (pen & kTransparentBit);
      }
    }
  }
}

using DrawFn = void (*)(uint32_t *, const Rect &, const DrawParams &);

// The blended function tables (f0_ti0_tr1_blit_funcs and the rest), indexed by s_mode | (d_mode << 3).
template <bool FlipX, bool Tint, bool Transparent, size_t... I>
constexpr std::array<DrawFn, 64> blend_table(std::index_sequence<I...>) {
  return {&draw_sprite<FlipX, Tint, Transparent, true, static_cast<int>(I & 7), static_cast<int>(I >> 3), false>...};
}
template <bool FlipX, bool Tint, bool Transparent>
constexpr std::array<DrawFn, 64> kBlendTable = blend_table<FlipX, Tint, Transparent>(std::make_index_sequence<64>());

// [flipx][tinted][transparent]
const std::array<DrawFn, 64> *const kBlendTables[2][2][2] = {
    {{&kBlendTable<false, false, false>, &kBlendTable<false, false, true>},
     {&kBlendTable<false, true, false>, &kBlendTable<false, true, true>}},
    {{&kBlendTable<true, false, false>, &kBlendTable<true, false, true>},
     {&kBlendTable<true, true, false>, &kBlendTable<true, true, true>}},
};
// The tinted, unblended functions (draw_sprite_f0_ti1_tr1_plain and the rest): [flipx][transparent].
const DrawFn kTintedPlain[2][2] = {
    {&draw_sprite<false, true, false, false, 0, 0, false>, &draw_sprite<false, true, true, false, 0, 0, false>},
    {&draw_sprite<true, true, false, false, 0, 0, false>, &draw_sprite<true, true, true, false, 0, 0, false>},
};
// The "really simple" functions (cv1k_v_blit8.cpp): [flipx][transparent].
const DrawFn kSimple[2][2] = {
    {&draw_sprite<false, false, false, false, 0, 0, true>, &draw_sprite<false, false, true, false, 0, 0, true>},
    {&draw_sprite<true, false, false, false, 0, 0, true>, &draw_sprite<true, false, true, false, 0, 0, true>},
};

// calculate_vram_accesses: VRAM is laid out in 32 x 32 pixel rows; how many a rectangle touches.
uint16_t calculate_vram_accesses(uint16_t start_x, uint16_t start_y, uint16_t dimx, uint16_t dimy) {
  int x_rows = 0;
  int num_vram_rows = 0;
  for (int x_pixels = dimx; x_pixels > 0; x_pixels -= 32) {
    x_rows++;
    if (((start_x & 31) + std::min(32, x_pixels)) > 32) x_rows++;
  }
  for (int y_pixels = dimy; y_pixels > 0; y_pixels -= 32) {
    num_vram_rows += x_rows;
    if (((start_y & 31) + std::min(32, y_pixels)) > 32) num_vram_rows += x_rows;
  }
  return static_cast<uint16_t>(num_vram_rows);
}

// An int product of two promoted u16 values as x86-64 computes it (MAME's code multiplies them as int).
int32_t int_product(int a, int b) {
  return static_cast<int32_t>(static_cast<uint32_t>(a) * static_cast<uint32_t>(b));
}

}  // namespace

// device_start: the video RAM and the firmware buffer are zeroed (bitmap_t::allocate clears to 0), no version.
Cv1kBlitter::Cv1kBlitter(const std::vector<uint8_t> &ram)
    : ram_(ram), vram_(static_cast<size_t>(kVramPixels), 0), firmware_(kFirmwareBytes, 0) {
  clip_ = {0, kVramWidth - 1, 0, kVramHeight - 1};
}

// device_reset (the colour tables are built once, above). The busy timer keeps its state, as in MAME.
void Cv1kBlitter::reset() { busy_ = false; }

// blitter_r. 0x50 is the DSW port: its four switches default to 0 and the other bits are unused (IP_ACTIVE_HIGH),
// so it reads 0.
uint32_t Cv1kBlitter::read(uint32_t offset) const {
  switch (offset) {
    case 0x10: return busy_ ? 0x00000000 : 0x00000010;  // gfx_ready_r
    case 0x24: return 0xffffffff;
    case 0x28: return 0xffffffff;
    case 0x50: return 0;
    default: return 0;
  }
}

// blitter_w
void Cv1kBlitter::write(uint32_t offset, uint32_t data, uint32_t mask) {
  switch (offset) {
    case 0x04: gfx_exec_w(data, mask); break;
    case 0x08: combine(gfx_addr_, data, mask); break;
    case 0x14: combine(gfx_scroll_x_, data, mask); break;
    case 0x18: combine(gfx_scroll_y_, data, mask); break;
    case 0x40: combine(gfx_clip_x_, data, mask); break;
    case 0x44: combine(gfx_clip_y_, data, mask); break;
    default: break;  // MAME only logs
  }
}

// blitter_delay_callback
void Cv1kBlitter::timer_fire() {
  busy_until_.reset();
  busy_ = false;
}

// READ_NEXT_WORD / COPY_NEXT_WORD: the big-endian word at (addr & ram mask), rounded down to even.
uint16_t Cv1kBlitter::read_word(uint32_t &addr) const {
  const uint32_t a = (addr & static_cast<uint32_t>(ram_.size() - 1)) & ~1u;
  addr += 2;
  return static_cast<uint16_t>((ram_[a] << 8) | ram_[a + 1]);
}

// The clip window both list passes start with, and that a clip operation with a non-zero type restores: the
// 320 x 240 screen at the clip registers' position, with a 32-pixel margin. The u32 registers minus the margin
// become rectangle's ints.
void Cv1kBlitter::set_screen_clip() {
  clip_ = {static_cast<int>(gfx_clip_x_shadow_ - kClipMargin),
           static_cast<int>(gfx_clip_x_shadow_ + 320 - 1 + kClipMargin),
           static_cast<int>(gfx_clip_y_shadow_ - kClipMargin),
           static_cast<int>(gfx_clip_y_shadow_ + 240 - 1 + kClipMargin)};
}

// idle_blitter: operations that draw nothing still cost a 64-byte chunk read now and then.
void Cv1kBlitter::idle_blitter(uint8_t operation_size_bytes) {
  blit_idle_op_bytes_ = static_cast<uint16_t>(blit_idle_op_bytes_ + operation_size_bytes);
  if (blit_idle_op_bytes_ >= kOperationChunkSizeBytes) {
    blit_idle_op_bytes_ = static_cast<uint16_t>(blit_idle_op_bytes_ - kOperationChunkSizeBytes);
    blit_delay_ns_ += kOperationReadChunkIntervalNs;
  }
}

// gfx_upload_shadow_copy: the time an upload takes, from the main RAM it reads.
void Cv1kBlitter::upload_delay(uint32_t &addr) {
  for (int i = 0; i < 6; ++i) read_word(addr);
  const uint32_t dimx = (read_word(addr) & 0x1fffu) + 1;
  const uint32_t dimy = (read_word(addr) & 0x0fffu) + 1;
  addr += 2 * dimx * dimy;
  const int num_sram_clk = static_cast<int>((16 + dimx * dimy * 2) / 4);
  blit_delay_ns_ += static_cast<uint64_t>(static_cast<int64_t>(num_sram_clk * kSramClkNs));
  blit_idle_op_bytes_ = 0;
}

// gfx_draw_shadow_copy: the time a draw takes (buffi's blitter research). The arithmetic keeps MAME's u16 types.
void Cv1kBlitter::draw_delay(uint32_t &addr) {
  read_word(addr);
  read_word(addr);
  const uint16_t src_x_start = read_word(addr);
  const uint16_t src_y_start = read_word(addr);
  uint16_t dst_x_start = read_word(addr);
  uint16_t dst_y_start = read_word(addr);
  uint16_t src_dimx = static_cast<uint16_t>((read_word(addr) & 0x1fff) + 1);
  uint16_t src_dimy = static_cast<uint16_t>((read_word(addr) & 0x0fff) + 1);
  read_word(addr);
  read_word(addr);

  uint16_t dst_x_end = static_cast<uint16_t>(dst_x_start + src_dimx - 1);
  uint16_t dst_y_end = static_cast<uint16_t>(dst_y_start + src_dimy - 1);

  // Sprites fully outside the clipping area are not drawn.
  if (dst_x_start > clip_.max_x || dst_x_end < clip_.min_x || dst_y_start > clip_.max_y ||
      dst_y_end < clip_.min_y) {
    idle_blitter(kDrawOperationSizeBytes);
    return;
  }

  dst_x_start = std::max(dst_x_start, static_cast<uint16_t>(clip_.min_x));
  dst_y_start = std::max(dst_y_start, static_cast<uint16_t>(clip_.min_y));
  dst_x_end = std::min(dst_x_end, static_cast<uint16_t>(clip_.max_x));
  dst_y_end = std::min(dst_y_end, static_cast<uint16_t>(clip_.max_y));
  src_dimx = static_cast<uint16_t>(dst_x_end - dst_x_start + 1);
  src_dimy = static_cast<uint16_t>(dst_y_end - dst_y_start + 1);

  blit_idle_op_bytes_ = 0;  // no longer idle

  const int src_num_vram_rows = calculate_vram_accesses(src_x_start, src_y_start, src_dimx, src_dimy);
  const int dst_num_vram_rows = calculate_vram_accesses(dst_x_start, dst_y_start, src_dimx, src_dimy);

  // Draws are done 4 pixels at a time.
  dst_x_start = static_cast<uint16_t>(dst_x_start - (dst_x_start & 3));
  dst_x_end = static_cast<uint16_t>(dst_x_end + ((4 - ((dst_x_end + 1) & 3)) & 3));
  const uint16_t dst_dimx = static_cast<uint16_t>(dst_x_end - dst_x_start + 1);
  const uint16_t dst_dimy = static_cast<uint16_t>(dst_y_end - dst_y_start + 1);

  const int clk = int_product(src_dimx, src_dimy) / 4 + int_product(dst_dimx, dst_dimy) / 2 +
                  src_num_vram_rows * 6 + dst_num_vram_rows * (20 + 11) + 12;
  const auto num_vram_clk = static_cast<uint32_t>(clk);
  blit_delay_ns_ += static_cast<uint32_t>(num_vram_clk * static_cast<uint32_t>(kVramClkNs));
}

// gfx_create_shadow_copy: walks the list as the blitter will and adds up its delay.
void Cv1kBlitter::list_delay() {
  uint32_t addr = gfx_addr_ & 0x1fffffff;
  set_screen_clip();
  for (;;) {
    const uint16_t data = read_word(addr);
    switch (data & 0xf000) {
      case 0x0000:
      case 0xf000:
        return;
      case 0xc000:
        if (read_word(addr))  // cliptype
          set_screen_clip();
        else
          clip_ = {0, kVramWidth - 1, 0, kVramHeight - 1};
        idle_blitter(kClipOperationSizeBytes);
        break;
      case 0x2000:
        addr -= 2;
        upload_delay(addr);
        break;
      case 0x1000:
        addr -= 2;
        draw_delay(addr);
        break;
      default:
        return;  // MAME shows "GFX op = %04X" and stops
    }
  }
}

// gfx_upload: ARGB1555 pixels from main RAM into the video RAM, as 32-bit pens. GUESS: rows past the bottom of the
// video RAM, which MAME would write out of bounds, are not written.
void Cv1kBlitter::upload(uint32_t &addr) {
  read_word(addr);
  read_word(addr);
  read_word(addr);
  read_word(addr);
  const uint32_t dst_x_start = read_word(addr) & 0x1fffu;
  const uint32_t dst_y_start = read_word(addr) & 0x0fffu;
  const uint32_t dimx = (read_word(addr) & 0x1fffu) + 1;
  const uint32_t dimy = (read_word(addr) & 0x0fffu) + 1;
  for (uint32_t y = 0; y < dimy; y++) {
    int64_t dst = int64_t{dst_y_start + y} * kVramWidth + dst_x_start;
    for (uint32_t x = 0; x < dimx; x++, dst++) {
      const uint32_t pendat = read_word(addr);
      if (dst >= kVramPixels) continue;
      vram_[static_cast<size_t>(dst)] = ((pendat & 0x8000) << 14) | ((pendat & 0x7c00) << 9) |
                                         ((pendat & 0x03e0) << 6) | ((pendat & 0x001f) << 3);
    }
  }
}

// gfx_draw: picks the draw function for the operation's flags.
void Cv1kBlitter::draw(uint32_t &addr) {
  const uint16_t attr = read_word(addr);
  const uint16_t alpha = read_word(addr);
  const uint16_t src_x = read_word(addr);
  const uint16_t src_y = read_word(addr);
  const uint16_t dst_x_start = read_word(addr);
  const uint16_t dst_y_start = read_word(addr);
  const uint16_t w = read_word(addr);
  const uint16_t h = read_word(addr);
  const uint16_t tint_r = read_word(addr);
  const uint16_t tint_gb = read_word(addr);

  const int d_mode = attr & 0x0007;
  const int s_mode = (attr & 0x0070) >> 4;
  const bool trans = (attr >> 8) & 1;
  bool blend = (attr >> 9) & 1;
  const bool flipy = (attr >> 10) & 1;
  const bool flipx = (attr >> 11) & 1;

  DrawParams p{};
  p.d_alpha = static_cast<uint8_t>((alpha & 0x00ff) >> 3);
  p.s_alpha = static_cast<uint8_t>(((alpha & 0xff00) >> 8) >> 3);
  p.src_x = src_x & 0x1fff;
  p.src_y = src_y & 0x0fff;
  p.dst_x_start = static_cast<int16_t>(dst_x_start);
  p.dst_y_start = static_cast<int16_t>(dst_y_start);
  p.dimx = (w & 0x1fff) + 1;
  p.dimy = (h & 0x0fff) + 1;
  p.flipy = flipy;
  // tint_to_clr: biases 0..0x80..0xff become 0..0x20..0x3f; 0x20 is 100%.
  p.tint = {static_cast<uint8_t>((tint_r & 0xff) >> 2), static_cast<uint8_t>(((tint_gb >> 8) & 0xff) >> 2),
            static_cast<uint8_t>((tint_gb & 0xff) >> 2)};
  const bool tinted = p.tint.r != 0x20 || p.tint.g != 0x20 || p.tint.b != 0x20;

  if (s_mode == 0 && p.s_alpha == 0x1f && d_mode == 4 && p.d_alpha == 0x1f) blend = false;

  DrawFn fn;
  if (tinted)
    fn = blend ? (*kBlendTables[flipx][1][trans])[s_mode | (d_mode << 3)] : kTintedPlain[flipx][trans];
  else
    fn = blend ? (*kBlendTables[flipx][0][trans])[s_mode | (d_mode << 3)] : kSimple[flipx][trans];
  fn(vram_.data(), clip_, p);
}

// gfx_exec: runs the list.
void Cv1kBlitter::exec_list() {
  uint32_t addr = gfx_addr_ & 0x1fffffff;
  set_screen_clip();
  for (;;) {
    const uint16_t data = read_word(addr);
    switch (data & 0xf000) {
      case 0x0000:
      case 0xf000:
        return;
      case 0xc000:
        if (read_word(addr))  // cliptype
          set_screen_clip();
        else
          clip_ = {0, kVramWidth - 1, 0, kVramHeight - 1};
        break;
      case 0x2000:
        addr -= 2;
        upload(addr);
        break;
      case 0x1000:
        addr -= 2;
        draw(addr);
        break;
      default:
        return;
    }
  }
}

// gfx_exec_w: bit 0 of the low byte starts the list at gfx_addr. The busy time is the list's delay plus the
// blitter's video-output fetches, one horizontal line every 63.6 us that holds it for 2.16 us.
void Cv1kBlitter::gfx_exec_w(uint32_t data, uint32_t mask) {
  if (!(mask & 0xff) || !(data & 1)) return;
  gfx_clip_x_shadow_ = gfx_clip_x_;
  gfx_clip_y_shadow_ = gfx_clip_y_;
  blit_delay_ns_ = 0;
  list_delay();
  // m_blit_delay_ns += std::floor(m_blit_delay_ns / 63600) * 2160: an integer division, exact in a double.
  blit_delay_ns_ += (blit_delay_ns_ / kVramHLinePeriodNs) * kVramHLineDurationNs;
  busy_ = true;
  // m_blitter_delay_timer->adjust(attotime::from_nsec(delay)): from the CPU's time now. Moving a timer ends the
  // CPU's timeslice when it becomes the earliest; the machine looks for its next event again either way.
  const uint64_t now = cpu_->now();
  busy_until_ = When::after_nanoseconds(now, blit_delay_ns_);
  cpu_->abort_timeslice();
  exec_list();
}

// screen_update: the visible area is the video RAM scrolled by the scroll registers (copyscrollbitmap with
// -scroll), wrapping at its edges.
void Cv1kBlitter::render(std::vector<uint32_t> &picture, int width, int height) const {
  for (int y = 0; y < height; ++y) {
    const uint32_t row = (static_cast<uint32_t>(y) + gfx_scroll_y_) & (kVramHeight - 1);
    const uint32_t *src = vram_.data() + static_cast<size_t>(row) * kVramWidth;
    uint32_t *dst = picture.data() + static_cast<size_t>(y) * width;
    for (int x = 0; x < width; ++x) dst[x] = src[(static_cast<uint32_t>(x) + gfx_scroll_x_) & (kVramWidth - 1)];
  }
}

// fpga_w: the game shifts the FPGA's configuration in one bit per rising clock edge while CE is high.
void Cv1kBlitter::fpga_w(uint8_t data) {
  // data & 0x08 = CE, data & 0x10 = CLK, data & 0x20 = DATA
  if ((data & 0x08) && !(firmware_port_ & 0x10) && (data & 0x10)) {
    if (firmware_pos_ < kFirmwareBits && (data & 0x20))
      firmware_[firmware_pos_ >> 3] |= static_cast<uint8_t>(1 << (firmware_pos_ & 7));
    firmware_pos_++;
  }
  firmware_port_ = data;

  if (firmware_pos_ == kFirmwareBits) {
    uint8_t checksum = 0;
    for (uint8_t c : firmware_) checksum = static_cast<uint8_t>(checksum + c);
    switch (checksum) {
      case 0x03: firmware_version_ = 0; break;  // FW_A
      case 0x3e: firmware_version_ = 1; break;  // FW_B
      case 0xf9: firmware_version_ = 2; break;  // FW_C
      case 0xe1: firmware_version_ = 3; break;  // FW_D
      default: firmware_version_ = -1; break;
    }
  }
}

}  // namespace ibara
