#include "ghost.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <iterator>

#include "crc32.h"
#include "file_replace.h"
#include "gadgets.h"
#include "games.h"
#include "machine_engine.h"
#include "miniz.h"
#include "replay.h"
#include "strings.h"
#include "utf8.h"

namespace rg {
namespace {

// Each game's ship and pan (findings.md, "The ghost"). The rest is the gadgets' (gadgets.h, kMemory): player 1's block,
// its state and score, the bombs, the shield, the frame counter, the stage and the enemy slots.
constexpr GhostMemory kMemory[] = {
    {.game = "ibara", .up = 0x10, .across = 0x14, .pan = 0x0C3929E0, .stages = 6},
    {.game = "ibarablk", .up = 0x10, .across = 0x14, .pan = 0x0C3C4048, .stages = 6},
    {.game = "pinkswts", .up = 0x18, .across = 0x1C, .pan = 0x0C5BFF8C, .stages = 7},
};

constexpr uint8_t kStateHit = 0xE0, kStateBack = 0xA0;
constexpr uint8_t kShotBit = 0x10;  // player 1's shot on the board's PORT_D (input_ports()[1]), low while held
constexpr int kFieldTop = 319;  // the playfield's top row, up from its foot: the upright picture's row 0

// The file: kMagic, the format, the body's size before and after deflating, the deflated body, and a CRC-32 of all
// that before it. Numbers little-endian.
constexpr char kMagic[8] = {'R', 'G', 'G', 'H', 'O', 'S', 'T', '\0'};
constexpr size_t kHead = 8 + 4 + 4 + 4;
constexpr size_t kMaxRaw = 8u << 20;  // a body larger than this is refused (an hour's frames take at most 5.5 MB)

uint32_t ram_u8(const std::vector<uint8_t> &ram, uint32_t a) {
  const size_t i = a - ibara::Machine::kWorkRamBase;
  return a >= ibara::Machine::kWorkRamBase && i < ram.size() ? ram[i] : 0;
}
uint32_t ram_u32(const std::vector<uint8_t> &ram, uint32_t a) {
  return ram_u8(ram, a) << 24 | ram_u8(ram, a + 1) << 16 | ram_u8(ram, a + 2) << 8 | ram_u8(ram, a + 3);
}
// The whole part of a 16.16, kept inside the range a file may hold.
int16_t whole(uint32_t fixed) {
  return static_cast<int16_t>(std::clamp(static_cast<int32_t>(fixed) >> 16, kGhostPlaceMin, kGhostPlaceMax));
}

void put8(std::string &o, uint32_t v) { o += static_cast<char>(v & 0xFF); }
void put16(std::string &o, uint32_t v) {
  put8(o, v);
  put8(o, v >> 8);
}
void put32(std::string &o, uint32_t v) {
  put16(o, v);
  put16(o, v >> 16);
}
void put64(std::string &o, uint64_t v) {
  put32(o, static_cast<uint32_t>(v));
  put32(o, static_cast<uint32_t>(v >> 32));
}

// Reads what a file says, never past its end.
struct Reader {
  const std::string &b;
  size_t at = 0;
  bool bad = false;
  uint32_t u8() {
    if (at >= b.size()) {
      bad = true;
      return 0;
    }
    return static_cast<uint8_t>(b[at++]);
  }
  uint32_t u16() {
    const uint32_t lo = u8();
    return lo | u8() << 8;
  }
  uint32_t u32() {
    const uint32_t lo = u16();
    return lo | u16() << 16;
  }
  uint64_t u64() {
    const uint64_t lo = u32();
    return lo | static_cast<uint64_t>(u32()) << 32;
  }
};
uint32_t le32(const std::string &b, size_t at) {
  return static_cast<uint32_t>(static_cast<uint8_t>(b[at])) | static_cast<uint32_t>(static_cast<uint8_t>(b[at + 1])) << 8 |
         static_cast<uint32_t>(static_cast<uint8_t>(b[at + 2])) << 16 |
         static_cast<uint32_t>(static_cast<uint8_t>(b[at + 3])) << 24;
}

// A frame's first byte: bits 0-1 the ship, 2 a bomb, 3 the shot, 4-5 the counter's advance, 6-7 how its place is
// written after it: the same as before, a small step (one byte: across then up, 4 bits each, signed), or whole (two
// 16-bit words, across then up).
enum : uint32_t { kSame = 0, kStep = 1, kWhole = 2 };

std::string body_of(const GhostTrack &t) {
  std::string o;
  put8(o, static_cast<uint32_t>(t.game.size()));
  o += t.game;
  put64(o, t.replay_frames);
  put32(o, t.replay_ram);
  put32(o, t.replay_picture);
  put64(o, t.first_frame);
  put8(o, t.cut ? 1 : 0);
  put32(o, static_cast<uint32_t>(t.frames.size()));
  put32(o, static_cast<uint32_t>(t.scores.size()));
  put32(o, static_cast<uint32_t>(t.marks.size()));
  int across = 0, up = 0;
  bool first = true;
  for (const GhostFrame &f : t.frames) {
    const int da = f.across - across, du = f.up - up;
    const uint32_t how = !first && da == 0 && du == 0                          ? kSame
                         : !first && da >= -8 && da <= 7 && du >= -8 && du <= 7 ? kStep
                                                                                 : kWhole;
    put8(o, static_cast<uint32_t>(f.ship) | (f.bomb ? 4u : 0u) | (f.shot ? 8u : 0u) | (std::min<uint32_t>(f.advance, 3) << 4) |
                how << 6);
    if (how == kStep) put8(o, static_cast<uint32_t>(da & 0xF) << 4 | static_cast<uint32_t>(du & 0xF));
    if (how == kWhole) {
      put16(o, static_cast<uint16_t>(f.across));
      put16(o, static_cast<uint16_t>(f.up));
    }
    across = f.across;
    up = f.up;
    first = false;
  }
  for (const GhostScore &s : t.scores) {
    put32(o, s.frame);
    put32(o, s.score);
  }
  for (const GhostMark &m : t.marks) {
    put8(o, static_cast<uint32_t>(m.kind));
    put8(o, m.stage);
    put8(o, m.boss);
    put8(o, m.beaten ? 1 : 0);
    put32(o, m.frame);
    put32(o, m.at);
    put32(o, m.score);
  }
  return o;
}

std::string read_all(const std::filesystem::path &p, bool &ok) {
  std::error_code ec;
  const auto size = std::filesystem::file_size(p, ec);
  ok = false;
  if (ec || size > kGhostMaxFile) {
    ok = !ec;  // too large to be one: read as nothing, refused as not a ghost
    return {};
  }
  std::ifstream in(p, std::ios::binary);
  if (!in) return {};
  std::string s((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  ok = true;
  return s;
}

std::string title_of(std::string_view id) {
  const GameDesc *g = game_by_id(id);
  if (!g) return std::string(id);
  return std::string(japanese() ? g->title_ja : g->title_en);
}

}  // namespace

const GhostMemory *ghost_memory(std::string_view game_id) {
  for (const GhostMemory &m : kMemory)
    if (game_id == m.game) return gadget_play_known(game_id) ? &m : nullptr;
  return nullptr;
}

// ---------------------------------------------------------------------------------------------------------------
// The track

void GhostTrack::index() {
  at.assign(frames.size(), 0);
  for (size_t i = 1; i < frames.size(); ++i) at[i] = at[i - 1] + frames[i].advance;
}

uint32_t GhostTrack::score_at(uint32_t frame) const {
  auto it = std::upper_bound(scores.begin(), scores.end(), frame,
                             [](uint32_t f, const GhostScore &s) { return f < s.frame; });
  return it == scores.begin() ? 0 : std::prev(it)->score;
}

uint32_t GhostTrack::frame_at(uint32_t game_at, uint32_t held) const {
  const auto it = std::lower_bound(at.begin(), at.end(), game_at);
  if (it == at.end()) return static_cast<uint32_t>(frames.size());
  const auto last = std::upper_bound(it, at.end(), *it) - 1;
  const auto i = static_cast<uint32_t>(it - at.begin()), j = static_cast<uint32_t>(last - at.begin());
  return std::min(i + held, j);
}

bool GhostTrack::same(const GhostTrack &o) const {
  return game == o.game && replay_frames == o.replay_frames && replay_ram == o.replay_ram &&
         replay_picture == o.replay_picture && first_frame == o.first_frame && cut == o.cut && frames == o.frames &&
         scores == o.scores && marks == o.marks;
}

// ---------------------------------------------------------------------------------------------------------------
// Reading a board

void GhostRecorder::reset(std::string_view game_id, bool keep) {
  std::string id(game_id);  // copied first: `game_id` may be this recorder's own name, emptied by the line after
  *this = GhostRecorder{};
  game_ = std::move(id);
  keep_ = keep;
  mem_ = ghost_memory(game_);
  gmem_ = mem_ ? gadget_memory(game_) : nullptr;
  track_.game = game_;
}

void GhostRecorder::begin(const ibara::Machine &m, bool from_start) {
  started_ = true;
  over_ = false;
  from_start_ = from_start;
  ++credit_;
  first_frame_ = m.frame() - 1;  // frame() counts frames run: this one is frame() - 1 from 0
  frames_ = game_at_ = held_ = last_in_credit_ = 0;
  stage_ = boss_number_ = 0;
  marks_.clear();
  track_ = GhostTrack{};
  track_.game = game_;
  now_.frame.advance = 0;  // the credit's game frames count from here
}

GhostSample GhostRecorder::read(const ibara::Machine &m) const {
  GhostSample s;
  const std::vector<uint8_t> &ram = m.work_ram();
  const GadgetMemory &g = *gmem_;
  s.counter = read_frame_counter(m, gmem_);
  // The stage as the gadgets read it (gadgets_play.cpp, read_play): the counter's 2 is the first stage; Pink Sweets'
  // stage byte counts only in a stage's scene.
  const bool scene = !g.scene || ram_u8(ram, g.scene) != 0;
  const int counter = g.stage_counter ? static_cast<int>(ram_u8(ram, g.stage_counter))
                      : scene         ? static_cast<int>((ram_u8(ram, g.stage) + 2) & 0xFF)
                                      : 0;
  s.stage = counter >= 2 && counter <= mem_->stages + 1 ? counter - 1 : 0;
  const uint32_t me = g.player, state = ram_u8(ram, me);
  s.in_play = scene && (state == g.state_on || state == kStateHit || state == kStateBack);
  s.frame.ship = !s.in_play             ? GhostShip::kOut
                 : state == kStateHit   ? GhostShip::kHit
                 : state == kStateBack  ? GhostShip::kBack
                                        : GhostShip::kOn;
  s.frame.up = whole(ram_u32(ram, me + mem_->up));
  s.frame.across = whole(ram_u32(ram, me + mem_->across));
  s.frame.shot = !(m.input_ports()[1] & kShotBit);
  s.score = ram_u32(ram, me + g.score);
  s.pan = whole(ram_u32(ram, mem_->pan));
  if (g.bombs) {
    s.bombs = static_cast<int>(ram_u8(ram, me + g.bombs));
    s.pieces = static_cast<int>(ram_u8(ram, me + g.pieces));
  }
  if (g.charge) s.charge = static_cast<int>(ram_u8(ram, me + g.charge));
  return s;
}

void GhostRecorder::add_mark(GhostMarkKind kind, bool beaten) {
  GhostMark k;
  k.kind = kind;
  k.stage = static_cast<uint8_t>(stage_);
  k.boss = kind == GhostMarkKind::kStage ? 0 : static_cast<uint8_t>(std::min(boss_number_, 255));
  k.beaten = beaten;
  k.frame = frames_ - 1;
  k.at = game_at_;
  k.score = now_.score;
  if (marks_.size() < kGhostMaxMarks) marks_.push_back(k);
}

void GhostRecorder::frame(const ibara::Machine &m) {
  if (!mem_) return;
  prev_ = now_;
  now_ = read(m);
  const bool was_here = boss_.state() == BossWatch::State::kHere;
  const BossWatch::Part was_core = boss_.core();
  boss_.frame(read_enemies(m, gmem_), now_.counter);
  const uint32_t out_before = out_for_;
  out_for_ = now_.stage == 0 ? out_for_ + 1 : 0;
  if (!have_) {
    have_ = true;
    return;  // the frame before is not known: no mark, no bomb, no step of the counter
  }
  const GhostSample &p = prev_;
  // The counter's step: 0 in slowdown; a counter that went back (a new power-on) is no step.
  const uint32_t step = now_.counter >= p.counter ? now_.counter - p.counter : 0;
  now_.frame.advance = static_cast<uint8_t>(std::min<uint32_t>(step, 3));
  // A bomb (the achievements' rule, findings.md): in play in both frames with no continue between, whole bombs go
  // down, or the pieces do without making a whole bomb; Pink Sweets' rose: a full shield to nothing, the ship on.
  if (p.in_play && now_.in_play && now_.score >= p.score) {
    const bool built = now_.bombs > p.bombs && now_.pieces < p.pieces;
    if (gmem_->bombs && (now_.bombs < p.bombs || (now_.pieces < p.pieces && !built))) now_.frame.bomb = true;
    if (gmem_->charge && p.frame.ship == GhostShip::kOn && now_.frame.ship == GhostShip::kOn &&
        p.charge >= kFullCharge && now_.charge == 0)
      now_.frame.bomb = true;
  }

  // The credit's end: out of the stages this long. The frames since its last in them are not part of it.
  if (started_ && !over_ && out_for_ >= kGhostOutFrames) over_ = true;
  // A credit is followed from a stage's start: its beginning (stage 1 after a while out of the stages), or the next
  // stage's on a board taken up inside one. After the one followed is over, the next is followed afresh (the
  // present's); a track keeps its first alone.
  if (!started_ || over_) {
    const bool stage_start = now_.stage != 0 && now_.stage != p.stage;
    if (!stage_start || (keep_ && started_)) return;
    begin(m, now_.stage == 1 && out_before >= kGhostOutFrames);
  } else if (keep_ && frames_ >= kGhostMaxFrames) {
    track_.cut = true;
    over_ = true;
    return;
  }

  ++frames_;
  game_at_ += started_ && frames_ > 1 ? now_.frame.advance : 0;
  held_ = frames_ > 1 && now_.frame.advance == 0 ? held_ + 1 : 0;
  if (keep_) {
    track_.frames.push_back(now_.frame);
    if (track_.scores.empty() || track_.scores.back().score != now_.score)
      track_.scores.push_back({frames_ - 1, now_.score});
  }

  // The marks: a boss's end belongs to the stretch before; then a stage's start; then a boss's coming.
  const bool here = boss_.state() == BossWatch::State::kHere;
  const BossWatch::Part &core = boss_.core();
  const bool other = here && was_here && (core.slot != was_core.slot || core.generation != was_core.generation);
  if (was_here && (!here || other) && boss_number_ > 0)
    add_mark(GhostMarkKind::kBossEnds, !other && boss_.state() == BossWatch::State::kBeaten);
  // A stage's start: a stage other than the credit's present one (not Pink Sweets' frame of none as it is set up).
  if (now_.stage != 0 && now_.stage != stage_) {
    stage_ = now_.stage;
    boss_number_ = 0;
    add_mark(GhostMarkKind::kStage, false);
  }
  if (here && (!was_here || other)) {
    ++boss_number_;
    add_mark(GhostMarkKind::kBossComes, false);
  }

  // The track ends with its last frame in the stages.
  if (now_.stage != 0) last_in_credit_ = frames_;
}

GhostTrack GhostRecorder::finish() {
  GhostTrack t = std::move(track_);
  track_ = GhostTrack{};
  t.game = game_;
  t.first_frame = first_frame_;
  // Up to its last frame in the credit (the frames after it, out of everything, are not part of the run).
  const uint32_t keep = started_ ? std::max<uint32_t>(last_in_credit_, 1) : 0;
  if (t.frames.size() > keep) t.frames.resize(keep);
  while (!t.scores.empty() && t.scores.back().frame >= keep) t.scores.pop_back();
  t.marks = marks_;
  while (!t.marks.empty() && t.marks.back().frame >= keep) t.marks.pop_back();
  t.index();
  return t;
}

// ---------------------------------------------------------------------------------------------------------------
// The file

std::string ghost_bytes(const GhostTrack &t) {
  const std::string body = body_of(t);
  mz_ulong zlen = mz_compressBound(static_cast<mz_ulong>(body.size()));
  std::string z(zlen, '\0');
  if (mz_compress2(reinterpret_cast<unsigned char *>(z.data()), &zlen, reinterpret_cast<const unsigned char *>(body.data()),
                   static_cast<mz_ulong>(body.size()), MZ_BEST_COMPRESSION) != MZ_OK)
    return {};
  z.resize(zlen);
  std::string out(kMagic, sizeof kMagic);
  put32(out, kGhostFormat);
  put32(out, static_cast<uint32_t>(body.size()));
  put32(out, static_cast<uint32_t>(z.size()));
  out += z;
  put32(out, ibara::crc32(0, out.data(), out.size()));
  return out;
}

GhostProblem ghost_problem(const std::string &bytes, std::string_view expect_game, GhostTrack *out) {
  if (bytes.size() < sizeof kMagic || bytes.compare(0, sizeof kMagic, kMagic, sizeof kMagic) != 0)
    return GhostProblem::kNotGhost;
  if (bytes.size() < kHead + 4 || bytes.size() > kGhostMaxFile) return GhostProblem::kDamaged;
  if (ibara::crc32(0, bytes.data(), bytes.size() - 4) != le32(bytes, bytes.size() - 4)) return GhostProblem::kDamaged;
  const uint32_t format = le32(bytes, 8), raw_len = le32(bytes, 12), z_len = le32(bytes, 16);
  if (format > kGhostFormat) return GhostProblem::kTooNew;
  if (format == 0 || raw_len == 0 || raw_len > kMaxRaw || z_len != bytes.size() - kHead - 4) return GhostProblem::kDamaged;
  std::string body(raw_len, '\0');
  const size_t got = tinfl_decompress_mem_to_mem(body.data(), body.size(), bytes.data() + kHead, z_len,
                                                 TINFL_FLAG_PARSE_ZLIB_HEADER);
  if (got != raw_len) return GhostProblem::kDamaged;

  Reader r{body};
  GhostTrack t;
  const uint32_t id_len = r.u8();
  if (r.bad || id_len == 0 || id_len > 15 || r.at + id_len > body.size()) return GhostProblem::kDamaged;
  t.game = body.substr(r.at, id_len);
  r.at += id_len;
  if (!std::all_of(t.game.begin(), t.game.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); }))
    return GhostProblem::kDamaged;
  // Another game's (or one this version does not know): refused before its frames are read.
  if (!expect_game.empty() && t.game != expect_game) {
    if (out) out->game = t.game;
    return GhostProblem::kOtherGame;
  }
  const GhostMemory *mem = ghost_memory(t.game);
  if (!mem) {
    if (out) out->game = t.game;
    return GhostProblem::kOtherGame;
  }
  t.replay_frames = r.u64();
  t.replay_ram = r.u32();
  t.replay_picture = r.u32();
  t.first_frame = r.u64();
  const uint32_t cut = r.u8();
  const uint32_t n_frames = r.u32(), n_scores = r.u32(), n_marks = r.u32();
  if (r.bad || cut > 1 || n_frames == 0 || n_frames > kGhostMaxFrames || n_scores == 0 || n_scores > n_frames ||
      n_marks == 0 || n_marks > kGhostMaxMarks || t.first_frame > t.replay_frames ||
      t.replay_frames - t.first_frame < n_frames)
    return GhostProblem::kDamaged;
  t.cut = cut != 0;
  // Each frame is a byte at least: a count the body cannot hold is refused before anything is made for it.
  if (n_frames > body.size() - r.at) return GhostProblem::kDamaged;
  t.frames.resize(n_frames);
  int across = 0, up = 0;
  for (GhostFrame &f : t.frames) {
    const uint32_t b = r.u8();
    const uint32_t how = b >> 6;
    f.ship = static_cast<GhostShip>(b & 3);
    f.bomb = (b & 4) != 0;
    f.shot = (b & 8) != 0;
    f.advance = static_cast<uint8_t>((b >> 4) & 3);
    if (how == kStep) {
      const uint32_t d = r.u8();
      across += static_cast<int>(static_cast<int8_t>(static_cast<uint8_t>(d & 0xF0))) >> 4;
      up += static_cast<int>(static_cast<int8_t>(static_cast<uint8_t>(d << 4))) >> 4;
    } else if (how == kWhole) {
      across = static_cast<int16_t>(r.u16());
      up = static_cast<int16_t>(r.u16());
    } else if (how != kSame) {
      return GhostProblem::kDamaged;
    }
    if (r.bad || across < kGhostPlaceMin || across > kGhostPlaceMax || up < kGhostPlaceMin || up > kGhostPlaceMax)
      return GhostProblem::kDamaged;
    f.across = static_cast<int16_t>(across);
    f.up = static_cast<int16_t>(up);
  }
  if (static_cast<uint64_t>(n_scores) * 8 + static_cast<uint64_t>(n_marks) * 16 != body.size() - r.at)
    return GhostProblem::kDamaged;
  t.scores.resize(n_scores);
  for (size_t i = 0; i < t.scores.size(); ++i) {
    GhostScore &s = t.scores[i];
    s.frame = r.u32();
    s.score = r.u32();
    // From frame 0, each later than the one before and inside the track, each a change.
    if (i == 0 ? s.frame != 0 : s.frame <= t.scores[i - 1].frame || s.score == t.scores[i - 1].score) return GhostProblem::kDamaged;
    if (s.frame >= n_frames) return GhostProblem::kDamaged;
  }
  t.index();
  t.marks.resize(n_marks);
  for (size_t i = 0; i < t.marks.size(); ++i) {
    GhostMark &k = t.marks[i];
    const uint32_t kind = r.u8(), stage = r.u8(), boss = r.u8(), beaten = r.u8();
    k.frame = r.u32();
    k.at = r.u32();
    k.score = r.u32();
    if (kind > 2 || stage < 1 || stage > static_cast<uint32_t>(mem->stages) || beaten > 1) return GhostProblem::kDamaged;
    k.kind = static_cast<GhostMarkKind>(kind);
    k.stage = static_cast<uint8_t>(stage);
    k.boss = static_cast<uint8_t>(boss);
    k.beaten = beaten != 0;
    if ((k.kind == GhostMarkKind::kStage) != (boss == 0) || (k.beaten && k.kind != GhostMarkKind::kBossEnds))
      return GhostProblem::kDamaged;
    // In order, inside the track, where the frames say: its game frame and its score are those of its frame.
    if (k.frame >= n_frames || k.at != t.at[k.frame] || k.score != t.score_at(k.frame)) return GhostProblem::kDamaged;
    if (i == 0 && (k.kind != GhostMarkKind::kStage || k.frame != 0)) return GhostProblem::kDamaged;
    if (i > 0) {
      const GhostMark &b = t.marks[i - 1];
      if (k.frame < b.frame || k.stage < b.stage) return GhostProblem::kDamaged;
      if (k.kind == GhostMarkKind::kStage ? k.stage == b.stage : k.stage != b.stage && b.kind != GhostMarkKind::kStage)
        return GhostProblem::kDamaged;
    }
    for (size_t j = 0; j < i; ++j)
      if (t.marks[j].same_place(k)) return GhostProblem::kDamaged;
  }
  if (r.bad || r.at != body.size()) return GhostProblem::kDamaged;
  if (out) *out = std::move(t);
  return GhostProblem::kNone;
}

std::string ghost_problem_text(GhostProblem p, std::string_view file_game, std::string_view expect_game) {
  switch (p) {
    case GhostProblem::kNone: return {};
    case GhostProblem::kUnreadable: return tr(S::kReplayUnreadable);
    case GhostProblem::kNotGhost: return tr(S::kGhostNotGhost);
    case GhostProblem::kTooNew: return tr(S::kGhostTooNew);
    case GhostProblem::kDamaged: return tr(S::kGhostDamaged);
    case GhostProblem::kOtherGame:
      if (!game_by_id(file_game) || expect_game.empty()) return tr(S::kGhostUnknownGame);
      return format(tr(S::kGhostOtherGame), {title_of(file_game), title_of(expect_game)});
  }
  return tr(S::kGhostDamaged);
}

std::string parse_ghost(const std::string &bytes, std::string_view expect_game, GhostTrack &out) {
  GhostTrack t;
  const GhostProblem p = ghost_problem(bytes, expect_game, &t);
  if (p != GhostProblem::kNone) return ghost_problem_text(p, t.game, expect_game);
  out = std::move(t);
  return {};
}

std::filesystem::path ghost_file(const std::filesystem::path &replay_file) {
  std::filesystem::path p = replay_file;
  p.replace_extension(".ghost");
  return p;
}

std::string save_ghost(const std::filesystem::path &file, const GhostTrack &t) {
  const std::string bytes = ghost_bytes(t);
  if (bytes.empty() || bytes.size() > kGhostMaxFile) return tr(S::kGhostTooLong);
  // Only a file this program reads back as the same track is written: nothing that load_ghost would call damaged.
  GhostTrack back;
  if (ghost_problem(bytes, t.game, &back) != GhostProblem::kNone || !back.same(t)) return tr(S::kGhostCannotKeep);
  std::filesystem::path temp = file;
  temp += ".new";
  {
    std::ofstream out(temp, std::ios::binary | std::ios::trunc);
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    out.close();
    if (!out) return format(tr(S::kIoCannotWrite), {path_to_utf8(temp)});
  }
  std::error_code ec;
  replace_file(temp, file, ec);
  if (ec) return format(tr(S::kIoCannotReplace), {path_to_utf8(file), ec.message()});
  return {};
}

std::string load_ghost(const std::filesystem::path &file, std::string_view expect_game, GhostTrack &out) {
  bool ok = false;
  const std::string bytes = read_all(file, ok);
  if (!ok) return ghost_problem_text(GhostProblem::kUnreadable, {}, expect_game);
  return parse_ghost(bytes, expect_game, out);
}

// ---------------------------------------------------------------------------------------------------------------
// Making one

std::string make_ghost(ibara::Roms roms, const Replay &r, GhostTrack &out, const std::atomic<bool> *stop) {
  if (!ghost_memory(r.game) || !game_by_id(r.game)) return tr(S::kGhostUnknownGame);
  ibara::Machine m(std::move(roms), r.clock);
  m.set_cpu_timing(r.cpu_timing);
  ibara::recomp::use_recompiler(m);  // either engine plays it alike
  m.set_eeprom(r.eeprom);
  ReplayPlayer player(r);
  GhostRecorder rec;
  rec.reset(r.game, true);
  while (m.frame() < player.frames()) {
    if (stop && stop->load(std::memory_order_relaxed)) return tr(S::kGhostStopped);
    player.apply(m);
    m.run_frame();
    rec.frame(m);
  }
  // A replay played to its end on its recorded memory and picture is the run it recorded (replay.h).
  if ((r.end_ram || r.end_picture) && (m.ram_crc() != r.end_ram || m.picture_crc() != r.end_picture))
    return tr(S::kGhostReplayDiffers);
  if (!rec.started()) return tr(S::kGhostNoCredit);
  GhostTrack t = rec.finish();
  if (t.frames.empty() || t.marks.empty()) return tr(S::kGhostNoCredit);
  t.replay_frames = r.frames;
  t.replay_ram = r.end_ram;
  t.replay_picture = r.end_picture;
  out = std::move(t);
  return {};
}

GhostJob::~GhostJob() { cancel(); }

bool GhostJob::start(ibara::Roms roms, const std::filesystem::path &replay_file) {
  cancel();
  done_ = false;
  stop_ = false;
  problem_.clear();
  track_ = GhostTrack{};
  file_ = ghost_file(replay_file);
  auto replay = std::make_shared<Replay>();
  if (std::string e = load_replay(replay_file, *replay); !e.empty()) {
    problem_ = e;
    done_ = true;
    return false;
  }
  auto own = std::make_shared<ibara::Roms>(std::move(roms));
  thread_ = std::thread([this, own, replay] {
    const auto t0 = std::chrono::steady_clock::now();
    GhostTrack t;
    std::string e = make_ghost(std::move(*own), *replay, t, &stop_);
    if (e.empty()) e = save_ghost(file_, t);
    if (e.empty()) track_ = std::move(t);
    problem_ = e;
    seconds_ = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    done_ = true;
  });
  return true;
}

void GhostJob::wait() {
  if (thread_.joinable()) thread_.join();
}

void GhostJob::cancel() {
  stop_ = true;
  if (thread_.joinable()) thread_.join();
}

// ---------------------------------------------------------------------------------------------------------------
// Following

void GhostFollower::reset(std::string_view game_id, std::shared_ptr<const GhostTrack> track) {
  track_ = std::move(track);
  if (track_ && track_->game != game_id) track_.reset();
  present_.reset(game_id, false);
  now_ = GhostNow{};
  splits_.clear();
  marks_seen_ = 0;
  credit_ = 0;
  ghost_mark_ = -1;
}

void GhostFollower::frame(const ibara::Machine &m) {
  present_.frame(m);
  const std::vector<GhostMark> &marks = present_.marks();
  // Another credit followed (the present's next, or a board taken up inside one at its next stage's start): its marks
  // from nothing. Its times count from its start only when that was its beginning (GhostRecorder::from_start).
  if (present_.credit() != credit_) {
    credit_ = present_.credit();
    marks_seen_ = 0;
    splits_.clear();
    ghost_mark_ = -1;
  }
  for (; marks_seen_ < marks.size(); ++marks_seen_) {
    const GhostMark &pm = marks[marks_seen_];
    GhostSplit s;
    s.mark = pm;
    ghost_mark_ = -1;
    if (track_)
      for (size_t i = 0; i < track_->marks.size(); ++i)
        if (track_->marks[i].same_place(pm)) ghost_mark_ = static_cast<int>(i);
    if (ghost_mark_ >= 0) {
      s.ghost_has = true;
      s.ghost = track_->marks[static_cast<size_t>(ghost_mark_)];
      s.score_difference = static_cast<int64_t>(pm.score) - static_cast<int64_t>(s.ghost.score);
      s.timed = present_.from_start();
      s.frames_difference = static_cast<int64_t>(pm.at) - static_cast<int64_t>(s.ghost.at);
    }
    splits_.push_back(s);
  }
  place();
}

void GhostFollower::place() {
  GhostNow n;
  const std::vector<GhostMark> &marks = present_.marks();
  if (!track_ || !present_.started() || marks.empty() || present_.over()) {
    now_ = n;
    return;
  }
  const GhostTrack &t = *track_;
  const GhostMark &pm = marks.back();
  n.present_in_boss = pm.kind == GhostMarkKind::kBossComes;
  const uint32_t present_score = present_.sample().score;
  if (ghost_mark_ < 0) {
    // The ghost never came here (its run ended sooner, or went another way): its last score stands.
    n.relation = GhostNow::Relation::kOver;
    n.score = t.scores.back().score;
    n.difference = static_cast<int64_t>(present_score) - static_cast<int64_t>(n.score);
    now_ = n;
    return;
  }
  const auto gi = static_cast<size_t>(ghost_mark_);
  const GhostMark &gm = t.marks[gi];
  const uint32_t since = present_.game_at() - pm.at;
  uint32_t f = t.frame_at(gm.at + since, present_.held());
  if (f < t.frames.size()) f = std::max(f, gm.frame);
  if (f >= t.frames.size()) {
    n.relation = GhostNow::Relation::kOver;
    n.score = t.scores.back().score;
    n.difference = static_cast<int64_t>(present_score) - static_cast<int64_t>(n.score);
    now_ = n;
    return;
  }
  // The ghost's own last mark at that frame: past this stretch's end, it is ahead.
  size_t last = gi;
  while (last + 1 < t.marks.size() && t.marks[last + 1].frame <= f) ++last;
  n.relation = last > gi ? GhostNow::Relation::kAhead : GhostNow::Relation::kTogether;
  if (last > gi) n.ahead_by = t.at[f] - t.marks[gi + 1].at;
  n.ghost_in_boss = t.marks[last].kind == GhostMarkKind::kBossComes;
  n.frame = f;
  n.ship = t.frames[f];
  n.x = n.ship.across - present_.sample().pan;
  n.y = kFieldTop - n.ship.up;
  n.on_screen = n.ship.ship != GhostShip::kOut && n.x >= 0 && n.x < 240 && n.y >= 0 && n.y < 320;
  for (uint32_t i = f + 1; i-- > 0;) {
    if (t.at[f] - t.at[i] >= GhostNow::kBombShown) break;
    if (t.frames[i].bomb) {
      n.bombing = true;
      break;
    }
  }
  n.score = t.score_at(f);
  n.difference = static_cast<int64_t>(present_score) - static_cast<int64_t>(n.score);
  now_ = n;
}

}  // namespace rg
