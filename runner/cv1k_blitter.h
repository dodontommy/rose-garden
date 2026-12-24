// license:BSD-3-Clause
// copyright-holders:David Haywood, Luca Elia, MetalliC
// The CV1000's blitter (an Altera FPGA) as MAME 0.289 models it: the FPGA configuration port on the SH-3's port J,
// the register window at 0x18000000-0x18000057, the 8192 x 4096 video RAM, the operation lists it runs from work
// RAM (uploads, draws, clip changes), how long each list keeps it busy, and the picture it shows. Adapted from MAME's
// src/mame/cave/cv1k_v.cpp, cv1k_v.h, cv1k_v_in.ipp, cv1k_v_pixel.ipp and cv1k_v_blit0.cpp to cv1k_v_blit8.cpp.
//
// MAME runs a list on a worker thread from a copy of the words it reads, made when the list starts, and waits for
// the thread before it starts another list or draws the screen; nothing else sees the video RAM. So the runner
// runs the list at once, when the game starts it. The busy time is a timer, as in MAME: the game polls the ready
// bit until it fires.
#pragma once
#include <cstdint>
#include <optional>
#include <vector>

#include "event_time.h"

namespace ibara {

class Sh3;
class StateWriter;
class StateReader;

class Cv1kBlitter {
 public:
  static constexpr uint32_t kBase = 0x18000000;
  static constexpr uint32_t kLast = 0x18000057;
  static constexpr int kVramWidth = 0x2000;
  static constexpr int kVramHeight = 0x1000;

  // `ram` is work RAM in address order, which the blitter reads its lists and graphics from (set_rambase).
  explicit Cv1kBlitter(const std::vector<uint8_t> &ram);

  // The CPU whose clock the busy timer is set from. Set once, before the first access.
  void attach(Sh3 &cpu) { cpu_ = &cpu; }
  void reset();

  // The registers are 32-bit handlers (blitter_r / blitter_w): `offset` is the byte offset of the 32-bit word in
  // the window, `mask` the bytes the access covers.
  uint32_t read(uint32_t offset) const;
  void write(uint32_t offset, uint32_t data, uint32_t mask);

  // Port J: fpga_r / fpga_w.
  uint8_t fpga_r() const { return 0xff; }
  void fpga_w(uint8_t data);

  // FW_A..FW_D as 0..3, or -1 while no recognised configuration has been loaded.
  int firmware_version() const { return firmware_version_; }

  // The busy timer (m_blitter_delay_timer): when it fires, if set, and its callback.
  const std::optional<When> &timer_expiry() const { return busy_until_; }
  void timer_fire();

  // screen_update: the visible `width` x `height` picture, one pixel per entry as MAME's bitmap_rgb32 holds it.
  void render(std::vector<uint32_t> &picture, int width, int height) const;

  // Save states (state.h, machine_state.cpp).
  void save(StateWriter &w) const;
  void load(StateReader &r);

  // The video RAM, kVramWidth x kVramHeight pens row by row (bit 29 the opaque bit, then 8-bit R, G, B with the
  // low three bits clear), for a reader outside the machine (the program's art, app/src/art.cpp). Read-only.
  const std::vector<uint32_t> &vram() const { return vram_; }
  // For Machine's quick state (machine.h, quick_save) only: the video RAM to put back, and a flag per kWrittenChunk
  // pixels of it (in its row-by-row order), set by every upload and draw that writes there.
  static constexpr int kWrittenShift = 8;
  std::vector<uint32_t> &vram_for_quick_state() { return vram_; }
  std::vector<uint8_t> &vram_written() { return vram_written_; }

  // The draws the lists ran, for a reader outside the machine (the program's bullet marks, app/src/bullets.h, and
  // ibara-headless --draws). Not in MAME. Recording reads what draw() already read and changes nothing the machine
  // computes; it is off (null) unless asked for. Each draw operation of a list, as its ten words stand, and the
  // origin of the screen clip the list ran with (gfx_clip_x_shadow_, gfx_clip_y_shadow_: the corner of the picture
  // the list draws, which the scroll registers later show).
  struct DrawRecord {
    uint16_t attr, alpha, src_x, src_y;
    int16_t dst_x, dst_y;
    uint16_t w, h, tint_r, tint_gb;
    uint16_t clip_x, clip_y;  // the list's screen clip origin
    uint32_t list;            // the list's number since recording began (each gfx_exec_w is one)
  };
  // Appends each draw run from now on to `log`, which the caller empties when it likes; null stops it. Not state.
  void set_draw_log(std::vector<DrawRecord> *log) { draw_log_ = log; }
  // The scroll registers: the corner of the video RAM the screen shows (render).
  uint32_t scroll_x() const { return gfx_scroll_x_; }
  uint32_t scroll_y() const { return gfx_scroll_y_; }

  // A colour channel as the blending code holds it (clr_t): five bits, more while tinting.
  struct Clr {
    uint8_t r = 0, g = 0, b = 0;
  };
  struct Rect {
    int min_x = 0, max_x = 0, min_y = 0, max_y = 0;
  };
  // What a draw function receives (BLIT_PARAMS), but the bitmap, which is the video RAM.
  struct DrawParams {
    int src_x, src_y, dst_x_start, dst_y_start, dimx, dimy;
    bool flipy;
    uint8_t s_alpha, d_alpha;
    Clr tint;
    uint8_t *written;  // vram_written_: the chunks the draw writes are marked
  };
  // Which of MAME's draw functions an operation takes (gfx_draw's choice). Unblended and untinted is the "really
  // simple" copy; s_mode and d_mode (0-7) count only when blended.
  struct DrawKind {
    bool flipx = false, tinted = false, transparent = false, blended = false;
    uint8_t s_mode = 0, d_mode = 0;
  };

  // One draw into `vram` (kVramWidth x kVramHeight pens). `plain`: MAME's loop, a pixel at a time through the colour
  // tables, kept as the reference; otherwise the fast path (several pixels at a time where the processor allows it,
  // cv1k_blit_simd.h), which computes the same thing for every pen the video RAM can hold. `ibara-blit prove`
  // (blit_tool.cpp) compares the two.
  static void draw_sprite(uint32_t *vram, const Rect &clip, const DrawParams &p, const DrawKind &k, bool plain = false);
  // Which fast path this build has: "SSE2", "NEON" or "none" (the plain loop everywhere).
  static const char *fast_path_name();

  // For a developer's measurement (ibara-blit kinds), not for play: told when each part of the blitter's work
  // begins and ends. Not state; null (the default) for none. A draw's begin names the draw, with the video RAM.
  enum class Part : uint8_t { exec, delay, upload, draw, render };
  struct DrawOp {
    uint32_t *vram;
    Rect clip;
    DrawParams params;
    DrawKind kind;
  };
  class Watcher {
   public:
    virtual ~Watcher() = default;
    virtual void begin(Part part, const DrawOp *draw) = 0;
    virtual void end(Part part) = 0;
    // True: the draws take the plain path (to time it).
    virtual bool plain() const { return false; }
  };
  void set_watcher(Watcher *w) { watcher_ = w; }

 private:
  uint16_t read_word(uint32_t &addr) const;
  void set_screen_clip();
  void idle_blitter(uint8_t operation_size_bytes);
  void upload_delay(uint32_t &addr);
  void draw_delay(uint32_t &addr);
  void list_delay();
  void upload(uint32_t &addr);
  void draw(uint32_t &addr);
  void exec_list();
  void gfx_exec_w(uint32_t data, uint32_t mask);

  const std::vector<uint8_t> &ram_;
  Sh3 *cpu_ = nullptr;
  std::vector<uint32_t> vram_;  // m_bitmaps
  std::vector<uint8_t> vram_written_;
  Rect clip_;                   // m_clip
  uint32_t gfx_addr_ = 0, gfx_scroll_x_ = 0, gfx_scroll_y_ = 0, gfx_clip_x_ = 0, gfx_clip_y_ = 0;
  uint32_t gfx_clip_x_shadow_ = 0, gfx_clip_y_shadow_ = 0;
  bool busy_ = false;
  uint64_t blit_delay_ns_ = 0;
  uint16_t blit_idle_op_bytes_ = 0;
  std::optional<When> busy_until_;
  std::vector<uint8_t> firmware_;
  uint32_t firmware_pos_ = 0;
  uint8_t firmware_port_ = 0;
  int firmware_version_ = -1;
  Watcher *watcher_ = nullptr;
  std::vector<DrawRecord> *draw_log_ = nullptr;  // set_draw_log; not state
  uint32_t draw_log_list_ = 0;
};

}  // namespace ibara
