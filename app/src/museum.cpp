#include "museum.h"

#include <algorithm>
#include <climits>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <future>
#include <map>
#include <set>

#include "crc32.h"
#include "cv1k_blitter.h"
#include "file_replace.h"
#include "machine_engine.h"
#include "mpeg_audio.h"
#include "state.h"
#include "utf8.h"

namespace rg {
namespace {

constexpr int VW = ibara::Cv1kBlitter::kVramWidth, VH = ibara::Cv1kBlitter::kVramHeight;
constexpr int kScreenW = ibara::Machine::kScreenWidth, kScreenH = ibara::Machine::kScreenHeight;  // board: 320 x 240

uint32_t rom24(const std::vector<uint8_t> &rom, size_t at) {
  return static_cast<uint32_t>(rom[at + 1]) << 16 | static_cast<uint32_t>(rom[at + 2]) << 8 | rom[at + 3];
}

// A phrase decoded as the chip decodes it (Ymz770::sound_stream_update): blocks from the phrase table's offset, with the
// table's parameter index, until a block fails, is empty, or is short (the last). Its samples, unscaled.
std::vector<int16_t> decode_phrase(const std::vector<uint8_t> &rom, int phrase) {
  std::vector<int16_t> out;
  if (rom.size() < 0x800) return out;
  ibara::mpeg_audio dec(rom.data(), ibara::mpeg_audio::AMM, false, 0);
  int pos = static_cast<int>(8 * rom24(rom, 4 * static_cast<size_t>(phrase)));
  const int atbl = rom[4 * static_cast<size_t>(phrase)] >> 4 & 7;
  short block[0x1000];
  for (;;) {
    int n = 0, rate = static_cast<int>(kMuseumSampleRate), channels = 0;
    if (!dec.decode_buffer(pos, static_cast<int>(rom.size() * 8), block, n, rate, channels, atbl) || n <= 0) break;
    out.insert(out.end(), block, block + n);
    if (n < 1152) break;
  }
  return out;
}

// Which phrase each sequence of the chip's ROM keys on (the sequence table at 0x400, findings.md "The sound chip"):
// phrase -> the first sequence that plays it.
std::map<int, int> sequence_phrases(const std::vector<uint8_t> &rom) {
  std::map<int, int> out;
  if (rom.size() < 0x800) return out;
  for (int s = 0; s < 256; ++s) {
    uint32_t at = rom24(rom, 0x400 + 4 * static_cast<size_t>(s));
    int phrase[8] = {-1, -1, -1, -1, -1, -1, -1, -1};
    for (int step = 0; step < 100000 && at + 1 < rom.size(); ++step, at += 2) {
      const uint8_t reg = rom[at], data = rom[at + 1];
      if (reg == 0x0f) break;
      if (reg >= 0x40 && reg < 0x60) {
        const int ch = reg >> 2 & 7;
        if ((reg & 3) == 0) phrase[ch] = data;
        if ((reg & 3) == 3 && (data & 6) == 2 && phrase[ch] >= 0) out.emplace(phrase[ch], s);
      }
    }
  }
  return out;
}

std::string fmt(const char *f, ...) {
  char buf[512];
  va_list a;
  va_start(a, f);
  std::vsnprintf(buf, sizeof buf, f, a);
  va_end(a);
  return buf;
}

}  // namespace

const char *sound_kind_name(SoundKind k) {
  switch (k) {
    case SoundKind::kMusic: return "music";
    case SoundKind::kEffect: return "effect";
    default: return "voice";
  }
}

const char *picture_kind_name(PictureKind k) {
  switch (k) {
    case PictureKind::kCharacter: return "character";
    case PictureKind::kBoss: return "boss";
    case PictureKind::kEnemy: return "enemy";
    case PictureKind::kShip: return "ship";
    default: return "background";
  }
}

// ---- Sounds ----

std::vector<MuseumSound> museum_sounds(const GameDesc &game, const std::vector<uint8_t> &rom) {
  std::vector<MuseumSound> out;
  const MuseumRecipe *recipe = museum_recipe(game);
  if (!recipe || rom.size() < 0x800) return out;
  const std::map<int, int> seq = sequence_phrases(rom);
  std::map<uint32_t, size_t> by_offset;  // the phrase table's offset -> the entry that has it
  std::map<uint32_t, size_t> by_crc;     // its samples' CRC -> the entry that has them
  for (int n = 0; n < 256; ++n) {
    const uint32_t offset = rom24(rom, 4 * static_cast<size_t>(n));
    if (const auto it = by_offset.find(offset); it != by_offset.end()) {
      if (it->second != SIZE_MAX) out[it->second].also.push_back(n);
      continue;
    }
    const std::vector<int16_t> pcm = decode_phrase(rom, n);
    if (pcm.empty()) {
      by_offset[offset] = SIZE_MAX;  // an empty entry (the table's filler)
      continue;
    }
    const uint32_t crc = ibara::crc32(0, pcm.data(), pcm.size() * sizeof(int16_t));
    if (const auto it = by_crc.find(crc); it != by_crc.end() && !seq.count(n)) {
      // The same sound kept twice (a sequence's phrase stays an entry of its own: the game asks for it by that number).
      by_offset[offset] = it->second;
      out[it->second].also.push_back(n);
      continue;
    }
    by_offset[offset] = out.size();
    by_crc.emplace(crc, out.size());
    MuseumSound s;
    s.phrase = n;
    s.samples = static_cast<uint32_t>(pcm.size());
    s.crc = crc;
    if (const auto q = seq.find(n); q != seq.end()) {
      s.kind = SoundKind::kMusic;
      s.sequence = q->second;
      s.volume = recipe->music_volume;
      const MusicUse *use = nullptr;
      for (const MusicUse &u : recipe->music)
        if (u.phrase == n) use = &u;
      if (use) {
        s.title = std::string(use->title) + (use->part == 1 ? " (opening)" : "");
        s.loops = use->loops == 1 || (use->loops < 0 && use->part != 1);
        s.how = fmt("The game asks for it through the chip's sequence %d, which keys it on channel 0 with the loop bit. "
                    "Heard in play: %s%s. %s",
                    q->second, use->title,
                    use->part == 1 ? ", its opening, followed at its end by the next phrase"
                    : use->part == 2 ? ", after its opening"
                                     : "",
                    use->loops == 1   ? "Seen to run on past its end."
                    : use->loops == 0 ? "Seen to end (the game moves on)."
                                      : (use->part == 1 ? "Played once." : "Not heard past its end; taken to loop as the "
                                                                           "game's other pieces after an opening do."));
      } else {
        s.title = fmt("Music %d", n);
        s.loops = true;
        s.how = fmt("The chip's sequence %d keys it on channel 0 with the loop bit, as the game's music is; not heard in "
                    "the credits played for the museum (findings.md), so it has no use to name.",
                    q->second);
      }
    } else {
      s.kind = n >= recipe->voices_from ? SoundKind::kVoice : SoundKind::kEffect;
      s.volume = s.kind == SoundKind::kVoice ? recipe->voice_volume : recipe->effect_volume;
      s.title = fmt("%s %d", s.kind == SoundKind::kVoice ? "Voice" : "Effect", n);
      s.loops = false;
      s.how = fmt("No sequence plays it: the game keys it on itself, on channels 1 to 7, without the loop bit. %s",
                  s.kind == SoundKind::kVoice
                      ? "A voice: GUESS from where the phrase table keeps it, its length and its pitched, speech-like "
                        "sound (findings.md)."
                      : "An effect: where the phrase table keeps the short unpitched sounds (findings.md).");
    }
    out.push_back(std::move(s));
  }
  std::stable_sort(out.begin(), out.end(), [](const MuseumSound &a, const MuseumSound &b) {
    return static_cast<int>(a.kind) < static_cast<int>(b.kind);
  });
  return out;
}

PhrasePlayer::PhrasePlayer(const std::vector<uint8_t> &rom) : chip_(std::make_unique<ibara::Ymz770>(rom)) {
  chip_->set_recording(true);
  // One sample made first, so that every write after it lands before the next sample (Ymz770::write makes the samples
  // up to the one it names before it changes a register).
  chip_->update_through(0);
  std::vector<int16_t> drop;
  chip_->take_speaker(drop);
  sample_ = 1;
  // As all three games set the chip (seen in their play): unmuted, main volume 64, no boost, clip limiter 3.
  write(0x00, 0x00);
  write(0x01, 64);
  write(0x02, 0x30);
}

PhrasePlayer::~PhrasePlayer() = default;

void PhrasePlayer::write(uint8_t reg, uint8_t data) {
  chip_->write(0, reg, sample_ - 1);
  chip_->write(1, data, sample_ - 1);
}

void PhrasePlayer::start(const MuseumSound &s) {
  write(0x43, 0x00);  // key off
  write(0x40, static_cast<uint8_t>(s.phrase));
  write(0x41, static_cast<uint8_t>(std::clamp(s.volume, 0, 255)));
  write(0x42, 0x08);  // pan 64: the middle, as the game sets it
  write(0x43, static_cast<uint8_t>(0x02 | (s.loops ? 1 : 0)));
  playing_ = true;
  loops_ = s.loops;
  end_ = sample_ + s.samples + 1;
}

void PhrasePlayer::stop() {
  write(0x43, 0x00);
  playing_ = false;
}

void PhrasePlayer::render(std::vector<int16_t> &out, uint32_t count) {
  if (!count) return;
  chip_->update_through(sample_ + count - 1);
  chip_->take_speaker(out);
  sample_ += count;
  if (playing_ && !loops_ && sample_ >= end_) playing_ = false;
}

std::vector<int16_t> render_phrase(const std::vector<uint8_t> &rom, const MuseumSound &sound) {
  PhrasePlayer p(rom);
  p.start(sound);
  std::vector<int16_t> out;
  out.reserve(sound.samples + 2);
  p.render(out, sound.samples + 1);
  return out;
}

// ---- Pictures ----

DrawList read_draw_list(const ibara::Machine &machine, ibara::Cv1kBus &bus) {
  DrawList list;
  // The list's address and the screen's clip are the blitter's own registers, read from its state (machine_state.cpp:
  // the video RAM, run-length coded, then the clip, the list's address, the scroll and the clip registers).
  std::vector<uint8_t> st;
  ibara::StateWriter w(st);
  bus.blitter().save(w);
  size_t at = 0;
  auto get = [&](void *p, size_t n) {
    if (at + n > st.size()) return false;
    std::memcpy(p, st.data() + at, n);
    at += n;
    return true;
  };
  uint64_t count = 0;
  if (!get(&count, 8)) return list;
  for (uint64_t done = 0; done < count;) {
    uint32_t lit = 0, run = 0, value = 0;
    if (!get(&lit, 4) || at + size_t{lit} * 4 > st.size()) return list;
    at += size_t{lit} * 4;
    if (!get(&run, 4) || !get(&value, 4)) return list;
    done += uint64_t{lit} + run;
  }
  ibara::Cv1kBlitter::Rect clip{};
  uint32_t addr = 0, scroll[2] = {}, clip_reg[2] = {}, clip_shadow[2] = {};
  if (!get(&clip, sizeof clip) || !get(&addr, 4) || !get(scroll, 8) || !get(clip_reg, 8) || !get(clip_shadow, 8))
    return list;
  list.origin_x = static_cast<int>(clip_shadow[0]);
  list.origin_y = static_cast<int>(clip_shadow[1]);
  const std::vector<uint8_t> &ram = machine.work_ram();
  auto word = [&](uint32_t a) {
    a &= 0x7fffff;
    return static_cast<uint16_t>(ram[a] << 8 | ram[(a + 1) & 0x7fffff]);
  };
  uint32_t a = addr & 0x1fffffff;
  bool screen = true;  // a list starts with the screen's clip (Cv1kBlitter::exec_list)
  for (int n = 0; n < 65536; ++n) {
    const uint16_t op = word(a);
    switch (op & 0xf000) {
      case 0xc000:
        screen = word(a + 2) != 0;
        a += 4;
        continue;
      case 0x2000: {
        const uint32_t w2 = (word(a + 12) & 0x1fffu) + 1, h2 = (word(a + 14) & 0x0fffu) + 1;
        a += 16 + 2 * w2 * h2;
        continue;
      }
      case 0x1000: {
        DrawOp d;
        const uint16_t alpha = word(a + 2), tint_r = word(a + 16), tint_gb = word(a + 18);
        d.src_x = word(a + 4) & 0x1fff;
        d.src_y = word(a + 6) & 0x0fff;
        d.dst_x = static_cast<int16_t>(word(a + 8)) - list.origin_x;
        d.dst_y = static_cast<int16_t>(word(a + 10)) - list.origin_y;
        d.w = (word(a + 12) & 0x1fff) + 1;
        d.h = (word(a + 14) & 0x0fff) + 1;
        d.transparent = (op >> 8) & 1;
        d.flip_y = (op >> 10) & 1;
        d.flip_x = (op >> 11) & 1;
        // As the blitter decides (Cv1kBlitter::draw): blending unless it is the plain mode at full strength.
        const int s_mode = (op >> 4) & 7, d_mode = op & 7, s_alpha = (alpha >> 8) >> 3, d_alpha = (alpha & 0xff) >> 3;
        d.blended = ((op >> 9) & 1) && !(s_mode == 0 && s_alpha == 0x1f && d_mode == 4 && d_alpha == 0x1f);
        if (d.blended && s_mode == 0 && d_mode == 4 && s_alpha >= 0x1c && d_alpha >= 0x1c) {
          d.blended = false;
          d.alpha = static_cast<uint8_t>(s_alpha);
          d.under = static_cast<uint8_t>(0x1f - d_alpha);
        }
        d.tint[0] = static_cast<uint8_t>((tint_r & 0xff) >> 2);
        d.tint[1] = static_cast<uint8_t>((tint_gb >> 8) >> 2);
        d.tint[2] = static_cast<uint8_t>((tint_gb & 0xff) >> 2);
        d.tinted = d.tint[0] != 0x20 || d.tint[1] != 0x20 || d.tint[2] != 0x20;
        d.screen = screen;
        list.ops.push_back(d);
        a += 20;
        continue;
      }
      default:
        return list;  // 0x0000 or 0xF000 end it, as anything else does
    }
  }
  return list;
}

namespace {

bool from_spec(const DrawOp &o, const MuseumPictureSpec &spec) {
  if (!o.screen || o.blended) return false;
  // On the screen at all (the board's 320 x 240 from the origin).
  if (o.dst_x + o.w <= 0 || o.dst_y + o.h <= 0 || o.dst_x >= kScreenW || o.dst_y >= kScreenH) return false;
  for (const VramRect &r : spec.from)
    if (o.src_x >= r.x0 && o.src_y >= r.y0 && o.src_x + o.w <= r.x1 && o.src_y + o.h <= r.y1) return true;
  return false;
}

// A pen through the blitter's tint (Cv1kBlitter: each 5-bit channel times the factor over 0x1f, at most 0x1f).
uint32_t tint_pen(uint32_t pen, const uint8_t tint[3]) {
  uint32_t out = 0;
  for (int c = 0; c < 3; ++c) {
    const int shift = 19 - 8 * c;  // red's five bits at 19, green's at 11, blue's at 3
    const uint32_t v = (pen >> shift) & 0x1f;
    out |= std::min<uint32_t>(v * tint[c] / 0x1f, 0x1f) << shift;
  }
  return out | (pen & 0x20000000u);  // the opaque bit kept, as the blitter keeps it
}

uint32_t pen_argb(uint32_t pen) {
  auto expand = [](uint32_t c) { return c | (c >> 5); };
  return 0xff000000u | (expand((pen >> 16) & 0xf8) << 16) | (expand((pen >> 8) & 0xf8) << 8) | expand(pen & 0xf8);
}

}  // namespace

namespace {

struct Box {
  int x0, y0, x1, y1;  // upright, x1 and y1 past the end
};

// A draw's place on the upright screen: the board's (x, y) is the upright (y, 319 - x).
Box upright_box(const DrawOp &o) { return {o.dst_y, kScreenW - (o.dst_x + o.w), o.dst_y + o.h, kScreenW - o.dst_x}; }

// The draws of one thing: of `ops`, those that touch the one nearest (x, y), and those that touch them, and so on.
std::vector<size_t> one_thing(const DrawList &list, const std::vector<size_t> &ops, int x, int y) {
  const size_t n = ops.size();
  std::vector<size_t> group(n);
  for (size_t i = 0; i < n; ++i) group[i] = i;
  auto root = [&](size_t i) {
    while (group[i] != i) i = group[i] = group[group[i]];
    return i;
  };
  constexpr int kTouch = 2;  // pixels apart that still touch
  for (size_t i = 0; i < n; ++i)
    for (size_t j = i + 1; j < n; ++j) {
      const Box a = upright_box(list.ops[ops[i]]), b = upright_box(list.ops[ops[j]]);
      if (a.x0 <= b.x1 + kTouch && b.x0 <= a.x1 + kTouch && a.y0 <= b.y1 + kTouch && b.y0 <= a.y1 + kTouch)
        group[root(i)] = root(j);
    }
  size_t best = 0;
  int64_t best_d = INT64_MAX;
  for (size_t i = 0; i < n; ++i) {
    const Box b = upright_box(list.ops[ops[i]]);
    const int64_t dx = x < b.x0 ? b.x0 - x : x >= b.x1 ? x - b.x1 + 1 : 0;
    const int64_t dy = y < b.y0 ? b.y0 - y : y >= b.y1 ? y - b.y1 + 1 : 0;
    if (dx * dx + dy * dy < best_d) best_d = dx * dx + dy * dy, best = root(i);
  }
  std::vector<size_t> out;
  for (size_t i = 0; i < n; ++i)
    if (root(i) == best) out.push_back(ops[i]);
  return out;
}

}  // namespace

std::vector<size_t> picture_draws(const DrawList &list, const MuseumPictureSpec &spec, int near_x, int near_y) {
  std::vector<size_t> ops;
  for (size_t i = 0; i < list.ops.size(); ++i)
    if (from_spec(list.ops[i], spec)) ops.push_back(i);
  if (!ops.empty() && near_x >= 0 && near_y >= 0) ops = one_thing(list, ops, near_x, near_y);
  return ops;
}

Composed compose_picture(const DrawList &list, const std::vector<uint32_t> &vram, const MuseumPictureSpec &spec,
                         int near_x, int near_y) {
  Composed c;
  if (vram.size() != static_cast<size_t>(VW) * VH) return c;
  std::vector<const DrawOp *> ops;
  for (const size_t i : picture_draws(list, spec, near_x, near_y)) ops.push_back(&list.ops[i]);
  if (ops.empty()) return c;
  // The picture's box, upright.
  Box box{INT32_MAX, INT32_MAX, INT32_MIN, INT32_MIN};
  for (const DrawOp *o : ops) {
    const Box b = upright_box(*o);
    box = {std::min(box.x0, b.x0), std::min(box.y0, b.y0), std::max(box.x1, b.x1), std::max(box.y1, b.y1)};
  }
  c.anchor_x = upright_box(*ops[0]).x0;
  c.anchor_y = upright_box(*ops[0]).y0;
  c.centre_x = (box.x0 + box.x1) / 2;
  c.centre_y = (box.y0 + box.y1) / 2;
  if (spec.whole_screen) box = {0, 0, kScreenH, kScreenW};
  ArtImage im;
  im.w = box.x1 - box.x0;
  im.h = box.y1 - box.y0;
  im.px.assign(static_cast<size_t>(im.w) * im.h, 0);
  for (const DrawOp *op : ops) {
    const DrawOp &o = *op;
    for (int yy = 0; yy < o.h; ++yy)
      for (int xx = 0; xx < o.w; ++xx) {
        const int sx = o.src_x + (o.flip_x ? o.w - 1 - xx : xx), sy = o.src_y + (o.flip_y ? o.h - 1 - yy : yy);
        if (sx >= VW || sy >= VH) continue;
        uint32_t pen = vram[static_cast<size_t>(sy) * VW + sx];
        if (o.transparent && !((pen >> 29) & 1)) continue;
        if (o.tinted) pen = tint_pen(pen, o.tint);
        if (o.alpha != 0x1f) {
          const uint8_t a[3] = {o.alpha, o.alpha, o.alpha};
          pen = tint_pen(pen, a);
        }
        const int bx = o.dst_x + xx, by = o.dst_y + yy;  // the board's place
        const int ux = by - box.x0, uy = (kScreenW - 1 - bx) - box.y0;
        if (ux < 0 || uy < 0 || ux >= im.w || uy >= im.h) continue;
        im.px[static_cast<size_t>(uy) * im.w + ux] = pen_argb(pen);
      }
  }
  c.screen_x = box.x0;
  c.screen_y = box.y0;
  // Cropped to what is opaque.
  int cx0 = im.w, cy0 = im.h, cx1 = -1, cy1 = -1;
  for (int y = 0; y < im.h; ++y)
    for (int x = 0; x < im.w; ++x)
      if (im.px[static_cast<size_t>(y) * im.w + x] >> 24) {
        cx0 = std::min(cx0, x), cx1 = std::max(cx1, x);
        cy0 = std::min(cy0, y), cy1 = std::max(cy1, y);
      }
  if (cx1 < 0) return c;
  if (spec.whole_screen) {
    c.image = std::move(im);
    return c;
  }
  c.image.w = cx1 - cx0 + 1;
  c.image.h = cy1 - cy0 + 1;
  c.image.px.resize(static_cast<size_t>(c.image.w) * c.image.h);
  for (int y = 0; y < c.image.h; ++y)
    std::memcpy(&c.image.px[static_cast<size_t>(y) * c.image.w], &im.px[static_cast<size_t>(y + cy0) * im.w + cx0],
                static_cast<size_t>(c.image.w) * 4);
  c.screen_x += cx0;
  c.screen_y += cy0;
  return c;
}

// ---- Runs ----

MuseumPresses::MuseumPresses(uint32_t seed, uint32_t frames) {
  uint32_t s = seed ? seed : 1;
  for (uint32_t f0 = 1950; f0 < frames; f0 += 55) {
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    blocks_.push_back(s);
  }
}

bool MuseumPresses::held(ibara::Button b, uint32_t f) const {
  using B = ibara::Button;
  auto in = [f](uint32_t at, uint32_t hold) { return f >= at && f < at + hold; };
  switch (b) {
    case B::coin1:
      if (in(1500, 6)) return true;
      break;
    case B::start1:
      if (in(1560, 6)) return true;
      break;
    case B::p1_b1:
      for (const uint32_t at : {1700u, 1800u, 1850u, 1900u})
        if (in(at, 6)) return true;
      break;
    default:
      break;
  }
  if (f < 1950) return false;
  const uint32_t k = (f - 1950) / 55, f0 = 1950 + 55 * k;
  if (k >= blocks_.size()) return false;
  const uint32_t s = blocks_[k];
  static constexpr B kDirs[4] = {B::p1_left, B::p1_right, B::p1_up, B::p1_down};
  switch (b) {
    case B::p1_b1: return in(f0, 50);
    case B::p1_left:
    case B::p1_right:
    case B::p1_up:
    case B::p1_down: return s % 5 < 4 && kDirs[s % 5] == b && in(f0 + 1, 4 + (s >> 8) % 27);
    case B::p1_b2: return (s >> 16) % 100 < 6 && in(f0 + 10, 4);
    case B::coin1: return k % 9 == 0 && in(f0 + 20, 6);
    case B::start1: return k % 3 == 0 && in(f0 + 35, 6);
    default: return false;
  }
}

void museum_run(ibara::Roms roms, const MuseumRun &run,
                const std::function<bool(ibara::Machine &, ibara::Cv1kBus &)> &each, const std::atomic<bool> *cancel,
                bool keep_sound) {
  // The menus' art's clock and a factory-fresh EEPROM (art.cpp): the same start-up every time, so the pictures are where
  // the recipe says.
  const ibara::RtcTime clock{2026, 12, 18, 6, 12, 0, 0};
  ibara::Machine m(std::move(roms), clock);
  ibara::Cv1kBus *bus = nullptr;
  // The bus, from the parts an engine is given (an engine of none: the interpreter), then the recompiler where it may.
  m.set_cpu_engine([&bus](const ibara::CpuEngineParts &p) -> std::unique_ptr<ibara::CpuEngine> {
    bus = &p.bus;
    return nullptr;
  });
  ibara::recomp::use_recompiler(m);
  if (!bus) return;
  m.set_sound_recording(keep_sound);
  const MuseumPresses presses(run.seed, run.frames);
  for (uint32_t f = 1; f <= run.frames; ++f) {
    if (cancel && *cancel) return;
    if (run.seed)
      for (size_t b = 0; b < static_cast<size_t>(ibara::Button::count); ++b)
        m.set_button(static_cast<ibara::Button>(b), presses.held(static_cast<ibara::Button>(b), f));
    m.run_frame();
    if (!each(m, *bus)) return;
  }
}

// ---- The cache ----

namespace {

constexpr char kMagic[8] = {'R', 'G', 'M', 'U', 'S', '1', 0, 0};

std::filesystem::path cache_file(const std::filesystem::path &dir, const MuseumRecipe &r) {
  return dir / ("museum-" + std::to_string(r.version) + ".bin");
}

uint32_t set_key(const GameDesc &game) {
  return game.files[0].crc ^ game.files[1].crc ^ (game.files[2].crc * 3) ^ (game.files[3].crc * 5);
}

struct Out {
  std::ofstream &f;
  void u32(uint32_t v) { f.write(reinterpret_cast<const char *>(&v), 4); }
  void i32(int32_t v) { u32(static_cast<uint32_t>(v)); }
  void str(const std::string &s) {
    u32(static_cast<uint32_t>(s.size()));
    f.write(s.data(), static_cast<std::streamsize>(s.size()));
  }
};

struct In {
  std::ifstream &f;
  bool ok = true;
  uint32_t u32() {
    uint32_t v = 0;
    f.read(reinterpret_cast<char *>(&v), 4);
    ok = ok && static_cast<bool>(f);
    return v;
  }
  int32_t i32() { return static_cast<int32_t>(u32()); }
  std::string str() {
    const uint32_t n = u32();
    if (!ok || n > 4096) {
      ok = false;
      return {};
    }
    std::string s(n, '\0');
    f.read(s.data(), n);
    ok = ok && static_cast<bool>(f);
    return s;
  }
};

void save_cache(const std::filesystem::path &file, const GameDesc &game, const MuseumCatalogue &c) {
  std::error_code ec;
  std::filesystem::create_directories(file.parent_path(), ec);
  std::filesystem::path temp = file;
  temp += ".new";
  {
    std::ofstream f(temp, std::ios::binary | std::ios::trunc);
    Out o{f};
    f.write(kMagic, 8);
    o.u32(set_key(game));
    o.u32(static_cast<uint32_t>(c.sounds.size()));
    for (const MuseumSound &s : c.sounds) {
      o.i32(s.phrase);
      o.u32(static_cast<uint32_t>(s.also.size()));
      for (const int a : s.also) o.i32(a);
      o.u32(static_cast<uint32_t>(s.kind));
      o.i32(s.volume);
      o.str(s.title);
      o.u32(s.samples);
      o.u32(s.loops ? 1 : 0);
      o.i32(s.sequence);
      o.str(s.how);
      o.u32(s.crc);
    }
    o.u32(static_cast<uint32_t>(c.pictures.size()));
    for (const MuseumPicture &p : c.pictures) {
      o.str(p.id);
      o.u32(static_cast<uint32_t>(p.kind));
      o.str(p.title);
      o.str(p.source);
      o.str(p.how);
      o.i32(p.ticks);
      o.i32(p.screen_x);
      o.i32(p.screen_y);
      o.u32(static_cast<uint32_t>(p.frames.size()));
      for (const ArtImage &im : p.frames) {
        o.i32(im.w);
        o.i32(im.h);
        f.write(reinterpret_cast<const char *>(im.px.data()), static_cast<std::streamsize>(im.px.size() * 4));
      }
    }
    f.close();
    if (!f) return;
  }
  replace_file(temp, file, ec);
}

// Reads into a catalogue of its own and hands it over only whole: a file cut short or spoilt leaves `out` as it was.
bool load_cache_into(const std::filesystem::path &file, const GameDesc &game, MuseumCatalogue &c);
bool load_cache(const std::filesystem::path &file, const GameDesc &game, MuseumCatalogue &out) {
  MuseumCatalogue c;
  if (!load_cache_into(file, game, c)) return false;
  out = std::move(c);
  return true;
}

bool load_cache_into(const std::filesystem::path &file, const GameDesc &game, MuseumCatalogue &c) {
  std::ifstream f(file, std::ios::binary);
  if (!f) return false;
  char magic[8];
  f.read(magic, 8);
  In in{f};
  if (!f || std::memcmp(magic, kMagic, 8) != 0 || in.u32() != set_key(game)) return false;
  const uint32_t ns = in.u32();
  if (!in.ok || ns > 256) return false;
  for (uint32_t i = 0; i < ns && in.ok; ++i) {
    MuseumSound s;
    s.phrase = in.i32();
    const uint32_t na = in.u32();
    if (na > 256) return false;
    for (uint32_t k = 0; k < na; ++k) s.also.push_back(in.i32());
    s.kind = static_cast<SoundKind>(std::min<uint32_t>(in.u32(), 2));
    s.volume = in.i32();
    s.title = in.str();
    s.samples = in.u32();
    s.loops = in.u32() != 0;
    s.sequence = in.i32();
    s.how = in.str();
    s.crc = in.u32();
    c.sounds.push_back(std::move(s));
  }
  const uint32_t np = in.u32();
  if (!in.ok || np > 1024) return false;
  for (uint32_t i = 0; i < np && in.ok; ++i) {
    MuseumPicture p;
    p.id = in.str();
    p.kind = static_cast<PictureKind>(std::min<uint32_t>(in.u32(), 4));
    p.title = in.str();
    p.source = in.str();
    p.how = in.str();
    p.ticks = in.i32();
    p.screen_x = in.i32();
    p.screen_y = in.i32();
    const uint32_t nf = in.u32();
    if (!in.ok || nf > 64) return false;
    for (uint32_t k = 0; k < nf; ++k) {
      ArtImage im;
      im.w = in.i32();
      im.h = in.i32();
      if (!in.ok || im.w <= 0 || im.h <= 0 || im.w > 4096 || im.h > 4096) return false;
      im.px.resize(static_cast<size_t>(im.w) * im.h);
      f.read(reinterpret_cast<char *>(im.px.data()), static_cast<std::streamsize>(im.px.size() * 4));
      if (!f) return false;
      p.frames.push_back(std::move(im));
    }
    c.pictures.push_back(std::move(p));
  }
  if (!in.ok) return false;
  c.from_cache = true;
  return true;
}

// One picture's frames from the captures made for it: each frame composed on its own, then all laid on the box they
// share on the screen, so an animation keeps its place. Identical frames in a row are one.
MuseumPicture assemble(const MuseumPictureSpec &spec, const MuseumRun &run, std::vector<Composed> shots) {
  MuseumPicture p;
  p.id = spec.id;
  p.kind = spec.kind;
  p.title = spec.title;
  p.how = spec.how;
  std::string rects;
  for (const VramRect &r : spec.from)
    rects += fmt("%s%d, %d, %d x %d", rects.empty() ? "" : "; ", r.x0, r.y0, r.x1 - r.x0, r.y1 - r.y0);
  p.source = fmt("The %s run, frame %u%s: the draws from video RAM %s%s, as the game's draw list places them",
                 run.name, spec.frame,
                 spec.frames > 1 ? fmt(" (and %d more, %d frames apart)", spec.frames - 1, spec.step).c_str() : "",
                 rects.c_str(),
                 spec.near_x >= 0 ? fmt(" (the one thing drawn from them nearest %d, %d of the upright screen)",
                                        spec.near_x, spec.near_y).c_str()
                                  : "");
  // Each frame where the thing stood in the first: its place moved by as much as its first draw moved (a thing that
  // flies keeps still in the picture; one that stays where it is keeps its place).
  const Composed *first = nullptr;
  for (const Composed &c : shots)
    if (!c.image.px.empty() && !first) first = &c;
  if (!first) return p;
  std::vector<std::pair<int, int>> at(shots.size());
  int x0 = INT32_MAX, y0 = INT32_MAX, x1 = INT32_MIN, y1 = INT32_MIN;
  for (size_t i = 0; i < shots.size(); ++i) {
    const Composed &c = shots[i];
    if (c.image.px.empty()) continue;
    at[i] = {c.screen_x - (c.anchor_x - first->anchor_x), c.screen_y - (c.anchor_y - first->anchor_y)};
    x0 = std::min(x0, at[i].first), y0 = std::min(y0, at[i].second);
    x1 = std::max(x1, at[i].first + c.image.w), y1 = std::max(y1, at[i].second + c.image.h);
  }
  p.screen_x = x0;
  p.screen_y = y0;
  for (size_t i = 0; i < shots.size(); ++i) {
    const ArtImage &shot = shots[i].image;
    if (shot.px.empty()) continue;
    ArtImage im;
    im.w = x1 - x0;
    im.h = y1 - y0;
    im.px.assign(static_cast<size_t>(im.w) * im.h, 0);
    for (int y = 0; y < shot.h; ++y)
      std::memcpy(&im.px[static_cast<size_t>(y + at[i].second - y0) * im.w + (at[i].first - x0)],
                  &shot.px[static_cast<size_t>(y) * shot.w], static_cast<size_t>(shot.w) * 4);
    if (!p.frames.empty() && p.frames.back().px == im.px) continue;
    p.frames.push_back(std::move(im));
  }
  p.ticks = p.frames.size() > 1 ? spec.step : 0;
  return p;
}

}  // namespace

bool read_museum_cache(const std::filesystem::path &cache_dir, const GameDesc &game, MuseumCatalogue &out) {
  const MuseumRecipe *r = museum_recipe(game);
  if (!r) return false;
  return load_cache(cache_file(cache_dir, *r), game, out);
}

// ---- The job ----

std::vector<uint32_t> MuseumJob::run_frames(const MuseumRecipe &recipe) const {
  std::vector<uint32_t> to(recipe.runs.size(), 0);
  for (const MuseumPictureSpec &s : recipe.pictures)
    if (s.run >= 0 && static_cast<size_t>(s.run) < to.size())
      to[static_cast<size_t>(s.run)] = std::max(to[static_cast<size_t>(s.run)],
                                                s.frame + static_cast<uint32_t>(std::max(0, s.frames - 1) * s.step));
  for (size_t i = 0; i < to.size() && i < runs_to_.size(); ++i) to[i] = std::max(to[i], runs_to_[i]);
  for (size_t i = 0; i < to.size(); ++i) to[i] = std::min(to[i], recipe.runs[i].frames);
  return to;
}

void MuseumJob::start(const GameDesc &game, const ibara::Roms &roms, const std::filesystem::path &cache_dir,
                      MuseumWatch watch, std::vector<uint32_t> runs_to) {
  cancel();
  done_ = false;
  cancel_ = false;
  frames_done_ = 0;
  result_ = MuseumCatalogue{};
  problem_.clear();
  watch_ = std::move(watch);
  runs_to_ = std::move(runs_to);
  const MuseumRecipe *r = museum_recipe(game);
  if (!r) {
    problem_ = "no museum recipe for this game";
    done_ = true;
    return;
  }
  frames_total_ = 1;
  for (const uint32_t n : run_frames(*r)) frames_total_ += n;
  thread_ = std::thread(&MuseumJob::run, this, std::cref(game), roms, cache_dir);
}

void MuseumJob::cancel() {
  cancel_ = true;
  if (thread_.joinable()) thread_.join();
}

float MuseumJob::progress() const {
  return std::min(1.0f, static_cast<float>(frames_done_.load()) / static_cast<float>(frames_total_));
}

MuseumCatalogue MuseumJob::take() {
  if (thread_.joinable() && done_) thread_.join();
  return std::move(result_);
}

void MuseumJob::run(const GameDesc &game, ibara::Roms roms, std::filesystem::path cache_dir) {
  const MuseumRecipe &recipe = *museum_recipe(game);
  const std::filesystem::path file = cache_file(cache_dir, recipe);
  MuseumCatalogue cat;
  if (load_cache(file, game, cat)) {
    frames_done_ = frames_total_;
    result_ = std::move(cat);
    done_ = true;
    return;
  }
  try {
    // Each run on a thread of its own, its frames only as far as its last picture needs.
    std::vector<std::vector<MuseumPicture>> made(recipe.runs.size());
    std::vector<std::future<void>> runs;
    const std::vector<uint32_t> to = run_frames(recipe);
    for (size_t ri = 0; ri < recipe.runs.size(); ++ri) {
      std::map<uint32_t, std::vector<std::pair<size_t, int>>> wanted;  // frame -> (picture, its frame's index)
      for (size_t pi = 0; pi < recipe.pictures.size(); ++pi) {
        const MuseumPictureSpec &s = recipe.pictures[pi];
        if (s.run != static_cast<int>(ri)) continue;
        for (int k = 0; k < std::max(1, s.frames); ++k)
          wanted[s.frame + static_cast<uint32_t>(k * s.step)].push_back({pi, k});
      }
      if (!to[ri]) continue;
      MuseumRun run = recipe.runs[ri];
      run.frames = to[ri];
      runs.push_back(std::async(std::launch::async, [this, &recipe, &made, ri, run, wanted, roms]() mutable {
        std::map<size_t, std::vector<Composed>> shots;
        uint32_t f = 0;
        museum_run(std::move(roms), run, [&](ibara::Machine &m, ibara::Cv1kBus &bus) {
          ++f;
          ++frames_done_;
          if (watch_) watch_(ri, f, m, bus);
          const auto it = wanted.find(f);
          if (it == wanted.end()) return true;
          const DrawList list = read_draw_list(m, bus);
          for (const auto &[pi, k] : it->second) {
            const MuseumPictureSpec &spec = recipe.pictures[pi];
            auto &v = shots[pi];
            v.resize(static_cast<size_t>(std::max(1, spec.frames)));
            // An animation's thing followed from where it was in the frame before.
            int nx = spec.near_x, ny = spec.near_y;
            if (k > 0 && nx >= 0 && !v[static_cast<size_t>(k - 1)].image.px.empty())
              nx = v[static_cast<size_t>(k - 1)].centre_x, ny = v[static_cast<size_t>(k - 1)].centre_y;
            v[static_cast<size_t>(k)] = compose_picture(list, m.video_ram(), spec, nx, ny);
          }
          return true;
        }, &cancel_, static_cast<bool>(watch_));
        for (auto &[pi, v] : shots) made[ri].push_back(assemble(recipe.pictures[pi], run, std::move(v)));
      }));
    }
    cat.sounds = museum_sounds(game, roms.sound);
    for (auto &r : runs) r.get();
    if (cancel_) {
      done_ = true;
      return;
    }
    // In the recipe's order; a picture that could not be made is named.
    for (const MuseumPictureSpec &s : recipe.pictures) {
      bool found = false;
      for (auto &list : made)
        for (MuseumPicture &p : list)
          if (p.id == s.id && !p.frames.empty()) {
            cat.pictures.push_back(std::move(p));
            found = true;
          }
      if (!found) problem_ += std::string(problem_.empty() ? "not made: " : ", ") + s.id;
    }
    if (cat.sounds.empty()) problem_ += std::string(problem_.empty() ? "" : "; ") + "no sound could be decoded";
    if (problem_.empty()) save_cache(file, game, cat);
    result_ = std::move(cat);
  } catch (const std::exception &e) {
    problem_ = std::string("the museum could not be made: ") + e.what();
  }
  done_ = true;
}

}  // namespace rg
