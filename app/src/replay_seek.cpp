#include "replay_seek.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <deque>
#include <fstream>
#include <iterator>
#include <sstream>
#include <unordered_map>

#include "cpu_time.h"
#include "file_replace.h"
#include "gadgets.h"
#include "machine_engine.h"
#include "miniz.h"

namespace rg {
namespace {

using Clock = std::chrono::steady_clock;

double since(Clock::time_point t) { return std::chrono::duration<double>(Clock::now() - t).count(); }

constexpr const char *kMomentNames[] = {"credit",    "stage", "boss",      "boss-beaten", "boss-gone",  "life-lost",
                                        "bomb",      "extend", "game-over", "continue",    "credit-end", "end"};
static_assert(std::size(kMomentNames) == static_cast<size_t>(MomentKind::kCount));

// The moments file's first line. Its number goes up whenever the rules that find the moments change, so a file left by
// an older program is found again rather than believed.
constexpr const char *kMomentsHead = "# Rose Garden replay moments, rules 1";

constexpr uint8_t kStateHit = 0xE0;

// A moment worth a state of its own (the others are reached through the dense states before them).
bool own_state(MomentKind k) {
  return k != MomentKind::kLifeLost && k != MomentKind::kBomb && k != MomentKind::kExtend;
}

// --- Cutting a state into pieces ---------------------------------------------------------------------------------
// Content-defined: a piece ends where a rolling hash of the bytes before it has its low bits clear, so the same bytes
// cut the same way wherever they lie in the state (a run-length coded memory shifts what follows it whenever it
// changes). About 3 KB a piece, between 1 KB and 16 KB: what changes between two states is scattered over the video
// RAM a few kilobytes at a time (findings.md, "Seeking in a replay"), so larger pieces would keep much that did not, and
// smaller ones cost more to put together again than they save.
constexpr size_t kMinPiece = size_t{1} << 10, kMaxPiece = size_t{16} << 10;
constexpr uint64_t kCutMask = (uint64_t{1} << 11) - 1;

struct Gear {
  std::array<uint64_t, 256> t{};
  Gear() {
    uint64_t s = 0x2545F4914F6CDD1Dull;
    for (uint64_t &v : t) {  // splitmix64
      s += 0x9E3779B97F4A7C15ull;
      uint64_t z = s;
      z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
      z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
      v = z ^ (z >> 31);
    }
  }
};
const Gear kGear;

size_t cut(const uint8_t *p, size_t n) {
  if (n <= kMinPiece) return n;
  const size_t end = std::min(n, kMaxPiece);
  uint64_t h = 0;
  for (size_t i = kMinPiece - 64; i < kMinPiece; ++i) h = (h << 1) + kGear.t[p[i]];
  for (size_t i = kMinPiece; i < end; ++i) {
    h = (h << 1) + kGear.t[p[i]];
    if ((h & kCutMask) == 0) return i + 1;
  }
  return end;
}

uint64_t mix(uint64_t k) {
  k ^= k >> 33;
  k *= 0xFF51AFD7ED558CCDull;
  k ^= k >> 33;
  k *= 0xC4CEB9FE1A85EC53ull;
  return k ^ (k >> 33);
}

uint64_t rotl(uint64_t v, int r) { return (v << r) | (v >> (64 - r)); }

// Two independent 64-bit hashes of a piece and its length: what tells one piece from another.
void piece_hash(const uint8_t *p, size_t n, uint64_t &a, uint64_t &b) {
  uint64_t h1 = 0x6A09E667F3BCC908ull ^ n, h2 = 0xBB67AE8584CAA73Bull + n;
  size_t i = 0;
  for (; i + 8 <= n; i += 8) {
    uint64_t w;
    std::memcpy(&w, p + i, 8);
    h1 = rotl((h1 ^ w) * 0x9E3779B97F4A7C15ull, 31);
    h2 = rotl(h2 + w * 0xC2B2AE3D27D4EB4Full, 29) * 0x165667B19E3779F9ull;
  }
  uint64_t w = 0;
  if (i < n) std::memcpy(&w, p + i, n - i);
  a = mix(h1 ^ w ^ (uint64_t{n} << 32));
  b = mix(h2 + w * 0x27D4EB2F165667C5ull + n);
}

}  // namespace

const char *moment_name(MomentKind k) {
  const auto i = static_cast<size_t>(k);
  return i < std::size(kMomentNames) ? kMomentNames[i] : "?";
}

// --- The moments ---------------------------------------------------------------------------------------------------

void MomentWatch::reset(std::string_view game_id) {
  tracker_.reset(game_id);
  boss_.reset();
  mem_ = gadget_memory(game_id);
  if (mem_ && !mem_->plays()) mem_ = nullptr;
  was_ = AchTracker::Reading{};
  have_ = false;
}

void MomentWatch::after_frame(const ibara::Machine &m, std::vector<Moment> &out) {
  if (!tracker_.known() || !mem_) return;
  scratch_.clear();
  tracker_.after_frame(m, scratch_);  // its reading; what it fires is the achievements' business
  const AchTracker::Reading r = tracker_.now();
  const uint64_t f = m.frame();
  auto add = [&](MomentKind k, int v) { out.push_back({f, k, v}); };

  // The boss, as the boss gadget follows it (Gadgets::after_frame): in a credit's stages, until a game over empties
  // the enemy slots.
  const EnemySlots slots = read_enemies(m, mem_);
  const bool emptied = !r.in_play(r.state) && !r.in_play(r.p2_state) &&
                       std::none_of(slots.begin(), slots.end(), [](const EnemySlot &e) { return e.live(); });
  const BossWatch::State before = boss_.state();
  const BossWatch::Part core = boss_.core();
  if (r.counter >= 2 && r.counter < 0x80 && !emptied)
    boss_.frame(slots, read_frame_counter(m, mem_));
  else
    boss_.reset();
  const BossWatch::State after = boss_.state();
  const bool other = after == BossWatch::State::kHere &&
                     (boss_.core().slot != core.slot || boss_.core().generation != core.generation);
  if (before == BossWatch::State::kHere && (after == BossWatch::State::kBeaten || after == BossWatch::State::kGone)) {
    add(after == BossWatch::State::kBeaten ? MomentKind::kBossBeaten : MomentKind::kBossGone, static_cast<int>(core.score));
  } else if (before == BossWatch::State::kHere && other) {
    // One ended and the next came in the same frame.
    const EnemySlot &e = slots[static_cast<size_t>(core.slot)];
    const bool beaten = e.generation == core.generation && e.kind == core.kind && e.health <= 0;
    add(beaten ? MomentKind::kBossBeaten : MomentKind::kBossGone, static_cast<int>(core.score));
  }
  if (after == BossWatch::State::kHere && (before != BossWatch::State::kHere || other))
    add(MomentKind::kBoss, static_cast<int>(boss_.core().score));

  if (!have_) {
    have_ = true;
    was_ = r;
    return;
  }
  const AchTracker::Reading p = was_;
  was_ = r;
  // As the achievements' tracker reads the credit (AchTracker::after_frame).
  if (p.counter < 2 && r.counter == 2) {
    add(MomentKind::kCredit, 1);
    return;
  }
  if (!r.in_credit()) {
    if (p.in_credit()) add(MomentKind::kCreditEnd, 0);
    return;
  }
  if (!p.in_credit()) return;
  if (r.counter == p.counter + 1) add(MomentKind::kStage, r.counter - 1);
  if ((p.state == 0 && r.playing()) || r.score < p.score) {
    add(MomentKind::kContinue, 0);
    return;  // the lives, bombs and score start again
  }
  if (p.playing() && r.state == 0) add(MomentKind::kGameOver, 0);
  if (r.playing() && p.playing() && r.state == kStateHit && p.state != kStateHit) add(MomentKind::kLifeLost, r.lives);
  if (!p.playing() || !r.playing()) return;
  // A bomb: whole bombs go down, or pieces do without making a whole one; Pink Sweets' full shield let go.
  const bool built = r.bombs > p.bombs && r.pieces < p.pieces;
  const bool on = p.state == p.on && r.state == r.on;
  if (r.bombs < p.bombs || (r.pieces < p.pieces && !built) ||
      (mem_->charge && on && p.charge >= kFullCharge && r.charge == 0))
    add(MomentKind::kBomb, r.bombs);
  if (on && r.lives == p.lives + 1) add(MomentKind::kExtend, r.lives);
}

std::filesystem::path moments_file(const std::filesystem::path &replay_file) {
  std::filesystem::path p = replay_file;
  p.replace_extension(".moments");
  return p;
}

std::string moments_text(const std::vector<Moment> &moments, uint64_t frames) {
  std::ostringstream o;
  o << kMomentsHead << "\n# frame, what, value (replay_seek.h)\nframes " << frames << "\n";
  for (const Moment &m : moments) o << m.frame << ' ' << moment_name(m.kind) << ' ' << m.value << "\n";
  return o.str();
}

bool parse_moments(const std::string &text, uint64_t frames, std::vector<Moment> &out) {
  out.clear();
  std::istringstream in(text);
  std::string line;
  if (!std::getline(in, line) || line != kMomentsHead) return false;
  bool have_frames = false;
  while (std::getline(in, line)) {
    if (line.empty() || line[0] == '#') continue;
    std::istringstream l(line);
    std::string word;
    if (line.rfind("frames ", 0) == 0) {
      uint64_t n = 0;
      l >> word >> n;
      if (n != frames) return false;
      have_frames = true;
      continue;
    }
    Moment m;
    if (!(l >> m.frame >> word >> m.value) || m.frame > frames) return false;
    const auto *at = std::find_if(std::begin(kMomentNames), std::end(kMomentNames),
                                  [&](const char *n) { return word == n; });
    if (at == std::end(kMomentNames)) return false;
    m.kind = static_cast<MomentKind>(at - std::begin(kMomentNames));
    if (!out.empty() && m.frame < out.back().frame) return false;
    out.push_back(m);
  }
  return have_frames;
}

// --- The pieces ----------------------------------------------------------------------------------------------------

namespace {

// A piece's name: two 64-bit hashes of its bytes.
struct PieceKey {
  uint64_t a = 0, b = 0;
  bool operator==(const PieceKey &) const = default;
};
struct PieceKeyHash {
  size_t operator()(const PieceKey &k) const { return static_cast<size_t>(k.a ^ (k.b * 0x9E3779B97F4A7C15ull)); }
};

}  // namespace

// A state's pieces as they are kept, copied out (under lock_), to be put together outside it (Store::put_together);
// and the state seek() put together last, whose pieces the next one takes from there rather than inflating them
// again (two states of a credit share most of their pieces: the game's pictures in video RAM).
struct ReplaySeek::Packed {
  struct Part {
    uint32_t zsize = 0;  // its kept length; 0: it is in `last`
    uint32_t size = 0;   // its own
    PieceKey key;
  };
  std::vector<uint8_t> z;
  std::vector<Part> parts;
  std::vector<uint8_t> last, next;                                  // the state put together last; the one being so
  std::unordered_map<PieceKey, size_t, PieceKeyHash> last_at;       // a piece of `last`: where it begins in it
};

// Every piece of the kept states, each once, compressed, by a number a state lists. The index from a piece's hash to its
// number is the worker's alone; the pieces themselves are shared with seek(), under ReplaySeek::lock_.
class ReplaySeek::Store {
 public:
  using Key = PieceKey;
  // A state cut and its new pieces compressed, before it is kept (worker, no lock).
  struct Cut {
    std::vector<uint32_t> ids;  // the piece's number, or kNew + its place in `fresh`
    struct Fresh {
      Key key;
      uint32_t size = 0;
      std::vector<uint8_t> z;
    };
    std::vector<Fresh> fresh;
  };
  static constexpr uint32_t kNew = 0x80000000u;

  Store() : deflate_(tdefl_compressor_alloc()) {}
  ~Store() { tdefl_compressor_free(deflate_); }
  Store(const Store &) = delete;
  Store &operator=(const Store &) = delete;

  Cut cut_state(const std::vector<uint8_t> &state) {
    Cut c;
    std::unordered_map<Key, uint32_t, KeyHash> fresh_at;  // a new piece twice in one state is kept once
    const uint8_t *p = state.data();
    size_t left = state.size();
    while (left > 0) {
      const size_t n = cut(p, left);
      Key k;
      piece_hash(p, n, k.a, k.b);
      if (const auto it = index_.find(k); it != index_.end()) {
        c.ids.push_back(it->second);
      } else if (const auto f = fresh_at.find(k); f != fresh_at.end()) {
        c.ids.push_back(kNew | f->second);
      } else {
        Cut::Fresh piece;
        piece.key = k;
        piece.size = static_cast<uint32_t>(n);
        if (!compress(p, n, piece.z) || piece.z.size() >= n)
          piece.z.assign(p, p + n);  // kept as it is: marked by being as long as it was
        piece.z.shrink_to_fit();
        const auto at = static_cast<uint32_t>(c.fresh.size());
        fresh_at.emplace(k, at);
        c.fresh.push_back(std::move(piece));
        c.ids.push_back(kNew | at);
      }
      p += n;
      left -= n;
    }
    return c;
  }
  // Keeps the cut state's pieces: its list of numbers (worker, under lock_).
  std::vector<uint32_t> keep(Cut &c) {
    std::vector<uint32_t> fresh_ids(c.fresh.size());
    for (size_t i = 0; i < c.fresh.size(); ++i) {
      Cut::Fresh &f = c.fresh[i];
      uint32_t id;
      if (!free_.empty()) {
        id = free_.back();
        free_.pop_back();
      } else {
        id = static_cast<uint32_t>(slots_.size());
        slots_.emplace_back();
      }
      Slot &s = slots_[id];
      s.key = f.key;
      s.size = f.size;
      s.refs = 0;
      s.z = std::move(f.z);
      bytes_ += s.z.size();
      fresh_raw_ += f.size;
      fresh_bytes_ += s.z.size();
      index_.emplace(f.key, id);
      fresh_ids[i] = id;
    }
    std::vector<uint32_t> ids = std::move(c.ids);
    for (uint32_t &id : ids) {
      if (id & kNew) id = fresh_ids[id & ~kNew];
      slots_[id].refs++;
    }
    lists_ += ids.size() * sizeof(uint32_t);
    return ids;
  }
  // Lets go of a state's pieces (worker, under lock_).
  void release(const std::vector<uint32_t> &ids) {
    for (const uint32_t id : ids) {
      Slot &s = slots_[id];
      if (--s.refs != 0) continue;
      bytes_ -= s.z.size();
      index_.erase(s.key);
      s.z = {};
      free_.push_back(id);
    }
    lists_ -= ids.size() * sizeof(uint32_t);
  }
  // Copies out a state's pieces, but those `in.last_at` has (in.last holds them already).
  void gather(const std::vector<uint32_t> &ids, Packed &out) const {
    size_t total = 0;
    out.parts.resize(ids.size());
    for (size_t i = 0; i < ids.size(); ++i) {
      const Slot &s = slots_[ids[i]];
      const bool have = out.last_at.count(s.key) != 0;
      out.parts[i] = {have ? 0 : static_cast<uint32_t>(s.z.size()), s.size, s.key};
      total += out.parts[i].zsize;
    }
    out.z.resize(total);
    size_t at = 0;
    for (size_t i = 0; i < ids.size(); ++i) {
      if (out.parts[i].zsize == 0) continue;
      const Slot &s = slots_[ids[i]];
      std::memcpy(out.z.data() + at, s.z.data(), s.z.size());
      at += s.z.size();
    }
  }
  // The state again, `size` bytes, in `in.last` (the one before it let go, but for the pieces it shares). False if it
  // does not come out as it went in (then nothing is kept of either).
  static bool put_together(Packed &in, size_t size) {
    std::vector<uint8_t> &out = in.next;
    out.resize(size);
    size_t from = 0, at = 0;
    bool ok = true;
    for (const Packed::Part &p : in.parts) {
      const size_t n = p.size;
      if (at + n > size || from + p.zsize > in.z.size()) {
        ok = false;
        break;
      }
      if (p.zsize == 0) {
        const auto it = in.last_at.find(p.key);
        if (it == in.last_at.end() || it->second + n > in.last.size()) {
          ok = false;
          break;
        }
        std::memcpy(out.data() + at, in.last.data() + it->second, n);
      } else if (p.zsize == n) {
        std::memcpy(out.data() + at, in.z.data() + from, n);
      } else if (tinfl_decompress_mem_to_mem(out.data() + at, n, in.z.data() + from, p.zsize, 0) != n) {
        ok = false;
        break;
      }
      from += p.zsize;
      at += n;
    }
    ok = ok && at == size;
    in.last_at.clear();
    if (!ok) {
      in.last.clear();
      return false;
    }
    std::swap(in.last, in.next);
    at = 0;
    for (const Packed::Part &p : in.parts) {
      in.last_at.emplace(p.key, at);
      at += p.size;
    }
    return true;
  }
  // What the pieces and the states' lists of them take.
  size_t bytes() const { return bytes_ + lists_; }
  size_t pieces() const { return index_.size(); }
  size_t fresh_raw() const { return fresh_raw_; }
  size_t fresh_bytes() const { return fresh_bytes_; }

 private:
  using KeyHash = PieceKeyHash;
  struct Slot {
    std::vector<uint8_t> z;  // compressed, or as it was when as long
    uint32_t size = 0;
    uint32_t refs = 0;  // the kept states that list it
    Key key;
  };
  static mz_bool put(const void *buf, int len, void *user) {
    auto *out = static_cast<std::vector<uint8_t> *>(user);
    const auto *b = static_cast<const uint8_t *>(buf);
    out->insert(out->end(), b, b + len);
    return MZ_TRUE;
  }
  // Raw deflate at the fastest level, with the one compressor (it is large: made once, not for each piece).
  bool compress(const uint8_t *p, size_t n, std::vector<uint8_t> &out) {
    out.clear();
    out.reserve(n / 2);
    const int flags = static_cast<int>(tdefl_create_comp_flags_from_zip_params(1, -15, MZ_DEFAULT_STRATEGY));
    return deflate_ && tdefl_init(deflate_, put, &out, flags) == TDEFL_STATUS_OKAY &&
           tdefl_compress_buffer(deflate_, p, n, TDEFL_FINISH) == TDEFL_STATUS_DONE;
  }

  tdefl_compressor *deflate_;
  std::unordered_map<Key, uint32_t, KeyHash> index_;
  std::deque<Slot> slots_;
  std::vector<uint32_t> free_;
  size_t bytes_ = 0, lists_ = 0, fresh_raw_ = 0, fresh_bytes_ = 0;
};

// --- The worker --------------------------------------------------------------------------------------------------

ReplaySeek::ReplaySeek(const Replay &r, const ibara::Roms &roms, Options o)
    : replay_(r), opt_(std::move(o)), store_(std::make_unique<Store>()), packed_(std::make_unique<Packed>()) {
  opt_.every = std::max<uint64_t>(1, opt_.every);
  if (opt_.budget == 0) opt_.budget = default_budget();
  spacing_ = opt_.every;
  if (!opt_.replay_file.empty()) {
    std::ifstream in(moments_file(opt_.replay_file), std::ios::binary);
    const std::string text{std::istreambuf_iterator<char>(in), {}};
    from_file_ = in.good() || !text.empty() ? parse_moments(text, replay_.frames, file_moments_) : false;
    if (!from_file_) file_moments_.clear();
  }
  thread_ = std::thread(&ReplaySeek::run, this, roms);  // the set is copied here, before the caller goes on
}

ReplaySeek::ReplaySeek(const Replay &r, const ibara::Roms &roms) : ReplaySeek(r, roms, Options{}) {}

size_t ReplaySeek::default_budget() {
  constexpr size_t kMb = size_t{1} << 20;
  const int ram = SDL_GetSystemRAM();  // MB; 0 or less where it cannot be read
  const size_t quarter = ram > 0 ? static_cast<size_t>(ram) / 4 * kMb : 0;
  return std::clamp(quarter, size_t{512} * kMb, size_t{4096} * kMb);
}

ReplaySeek::~ReplaySeek() { close(); }

void ReplaySeek::close() {
  stop_ = true;
  if (thread_.joinable()) thread_.join();
  std::lock_guard<std::mutex> l(lock_);
  kept_.clear();
  kept_.shrink_to_fit();
  store_.reset();
  *packed_ = {};
  stats_.states = 0;
  stats_.raw = 0;
}

std::string ReplaySeek::problem() const {
  std::lock_guard<std::mutex> l(lock_);
  return problem_;
}

std::vector<Moment> ReplaySeek::moments() const {
  std::lock_guard<std::mutex> l(lock_);
  if (done_ || !from_file_) return moments_;
  return file_moments_;
}

bool ReplaySeek::moments_complete() const {
  std::lock_guard<std::mutex> l(lock_);
  return done_ || from_file_;
}

std::vector<uint64_t> ReplaySeek::kept() const {
  std::lock_guard<std::mutex> l(lock_);
  std::vector<uint64_t> out;
  out.reserve(kept_.size());
  for (const Kept &k : kept_) out.push_back(k.frame);
  return out;
}

ReplaySeek::Stats ReplaySeek::stats() const {
  std::lock_guard<std::mutex> l(lock_);
  Stats s = stats_;
  s.spacing = spacing_;
  s.play_seconds = static_cast<double>(played_ns_.load()) / 1e9;
  if (thread_.joinable() && !done_) s.play_seconds = since(started_);
  for (size_t i = 1; i < kept_.size(); ++i) s.widest = std::max(s.widest, kept_[i].frame - kept_[i - 1].frame);
  return s;
}

void ReplaySeek::run(ibara::Roms roms) {
  // Below the program's own threads: the board the player watches and the sound come first.
  if (opt_.background) SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_LOW);
  const auto started = started_;
  try {
    ibara::Machine m(std::move(roms), replay_.clock);
    m.set_cpu_timing(replay_.cpu_timing);  // as it was recorded, as the straight playback plays it
    if (opt_.recompiler) ibara::recomp::use_recompiler(m);  // either engine computes the same
    m.set_eeprom(replay_.eeprom);
    ReplayPlayer player(replay_);
    MomentWatch watch;
    watch.reset(replay_.game);
    keep(m, true);  // power-on
    std::vector<Moment> found;
    std::vector<int16_t> sound;
    // What the frames since the last state cost this thread (its CPU, read once a frame: Windows counts it in steps of
    // some 16 ms), and what `every` frames cost the last time a stretch at least half that long was measured.
    uint64_t last = 0;
    double mark = thread_cpu_seconds();
    double usual = 0;
    // The trials (Options::interpret_after_load): from a state kept, kTrial frames on the interpreter, then kTrial on
    // a recompiler made afresh (as one is after a load), their own CPU (run_frame's) measured, again and again.
    constexpr uint64_t kTrial = 30, kFirstTrial = 300, kTrialsApart = 1200;
    int trial = 0;  // 0: none; 1: on the interpreter; 2: on the fresh recompiler
    bool trial_seen = false;  // a trial since the last state: its frames say nothing of what play costs
    uint64_t trial_at = 0, next_trial = kFirstTrial;
    double trial_cpu = 0;
    while (!stop_ && m.frame() < replay_.frames) {
      const double before = trial ? thread_cpu_seconds() : 0;
      player.apply(m);
      m.run_frame();
      if (trial) trial_cpu += thread_cpu_seconds() - before;
      found.clear();
      watch.after_frame(m, found);
      const uint64_t f = m.frame();
      if (trial == 1 && f == trial_at + kTrial) {
        const bool back = ibara::recomp::use_recompiler(m);
        std::lock_guard<std::mutex> l(lock_);
        stats_.interp_seconds += trial_cpu;
        stats_.interp_frames += kTrial;
        trial = back ? 2 : 0;
        trial_cpu = 0;
      } else if (trial == 2 && f == trial_at + 2 * kTrial) {
        std::lock_guard<std::mutex> l(lock_);
        stats_.cold_seconds += trial_cpu;
        stats_.cold_frames += kTrial;
        trial = 0;
      }
      if (f == replay_.frames) found.push_back({f, MomentKind::kEnd, 0});
      bool own = false;
      if (!found.empty()) {
        std::lock_guard<std::mutex> l(lock_);
        moments_.insert(moments_.end(), found.begin(), found.end());
        own = std::any_of(found.begin(), found.end(), [](const Moment &x) { return own_state(x.kind); });
      }
      trial_seen = trial_seen || trial != 0;
      const double cost = thread_cpu_seconds() - mark;
      const bool dear = !trial_seen && cost > std::max(opt_.dear, usual * 1.5);
      if (own || f % opt_.every == 0 || dear) {
        if (f - last >= opt_.every / 2 && !trial_seen)
          usual = cost * static_cast<double>(opt_.every) / static_cast<double>(f - last);
        // The sound chip's stream brought up to the frame's end first, as the straight playback has it (the samples
        // are the same whenever they are taken: machine.h).
        sound.clear();
        m.take_sound(sound);
        keep(m, own, dear && !own && f % opt_.every != 0);
        thin(f);
        last = f;
        trial_seen = trial != 0;
        if (!trial && f >= next_trial && f % opt_.every == 0 && opt_.interpret_after_load && m.cpu_engine()) {
          m.set_interpreter();  // either engine computes the same, from any frame (the self-test's engine-same)
          trial = 1;
          trial_seen = true;
          trial_at = f;
          trial_cpu = 0;
          next_trial = f + kTrialsApart;
        }
        mark = thread_cpu_seconds();
      }
      reached_ = f;
    }
  } catch (const std::exception &e) {
    std::lock_guard<std::mutex> l(lock_);
    problem_ = std::string("the replay's board stopped: ") + e.what();
    return;
  }
  played_ns_ = static_cast<uint64_t>(since(started) * 1e9);
  if (stop_ || reached_ != replay_.frames) return;
  std::vector<Moment> all;
  {
    std::lock_guard<std::mutex> l(lock_);
    all = moments_;
  }
  done_ = true;
  // Beside the replay, where it is not there already as it is.
  if (!opt_.replay_file.empty() && (!from_file_ || all != file_moments_)) {
    const std::filesystem::path file = moments_file(opt_.replay_file);
    std::filesystem::path temp = file;
    temp += ".new";
    const std::string text = moments_text(all, replay_.frames);
    {
      std::ofstream out(temp, std::ios::binary | std::ios::trunc);
      out << text;
    }
    std::error_code ec;
    replace_file(temp, file, ec);
    if (ec) std::filesystem::remove(temp, ec);
  }
}

void ReplaySeek::keep(const ibara::Machine &m, bool moment, bool dear) {
  const auto t = Clock::now();
  {
    std::lock_guard<std::mutex> l(lock_);
    if (!kept_.empty() && kept_.back().frame == m.frame()) return;
  }
  const std::vector<uint8_t> state = m.save_state();
  const double state_took = since(t);
  Store::Cut cut = store_->cut_state(state);
  Kept k;
  k.frame = m.frame();
  k.moment = moment;
  k.dear = dear;
  k.raw = state.size();
  std::lock_guard<std::mutex> l(lock_);
  k.pieces = store_->keep(cut);
  stats_.raw += k.raw;
  stats_.state_size = k.raw;
  stats_.saved++;
  if (dear) stats_.dear++;
  kept_.push_back(std::move(k));
  stats_.states = kept_.size();
  stats_.pieces = store_->pieces();
  stats_.bytes = store_->bytes();
  stats_.fresh_raw = store_->fresh_raw();
  stats_.fresh_bytes = store_->fresh_bytes();
  stats_.state_seconds += state_took;
  stats_.save_seconds += since(t);
}

int ReplaySeek::priority(const Kept &k, uint64_t next) const {
  // A moment's own state, and the last kept before such a moment (within `lead`): above every state of the grid, so
  // the store keeps them once it keeps nothing else (a seek to a moment, or just before it, stays cheap however thin
  // the rest has become).
  if (k.moment) return kMomentPriority;
  const auto first = std::upper_bound(moments_.begin(), moments_.end(), k.frame,
                                      [](uint64_t f, const Moment &x) { return f < x.frame; });
  for (auto at = first; at != moments_.end() && at->frame <= std::min(next, k.frame + opt_.lead); ++at)
    if (own_state(at->kind)) return kLastBeforePriority;
  // Its place on the grid that doubles: a state at a multiple of `every` << n is kept while the spacing is that.
  // One kept off the grid for frames dearer than play stands as one before a moment: the frames it saves a seek are
  // the dearest to play again (a few in a credit, in the game's start-up).
  int level = 0;
  if (k.frame % opt_.every == 0)
    for (uint64_t n = k.frame / opt_.every; n != 0 && n % 2 == 0 && level < kTopLevel; n /= 2) ++level;
  if (k.dear) level = kNearPriority;
  // Dense in the frames before a moment: `lead` frames before one worth a state of its own, a fifth of that before a life
  // lost, a bomb or an extend (a credit has many). Three levels up: one in eight of the spacing kept there.
  for (auto at = first; at != moments_.end() && at->frame <= k.frame + opt_.lead; ++at)
    if (own_state(at->kind) || at->frame <= k.frame + opt_.lead / 5) return level + kNearPriority;
  return level;
}

void ReplaySeek::thin(uint64_t now) {
  const auto t = Clock::now();
  // While the kept states take more than the budget, the one that matters least goes: the lowest priority (the grid
  // that doubles, raised before the moments), and of those the one whose going leaves the smallest gap. The first
  // (power-on) stays, and so do those of the last `lead` frames, which a moment still to come may want.
  std::lock_guard<std::mutex> l(lock_);
  while (store_->bytes() > opt_.budget) {
    size_t worst = 0;
    int worst_priority = 0;
    uint64_t worst_gap = 0;
    for (size_t i = 1; i < kept_.size(); ++i) {
      if (kept_[i].frame + opt_.lead > now) break;
      const int pr = priority(kept_[i], i + 1 < kept_.size() ? kept_[i + 1].frame : ~uint64_t{0});
      const uint64_t gap = (i + 1 < kept_.size() ? kept_[i + 1].frame : now) - kept_[i - 1].frame;
      if (worst == 0 || pr < worst_priority || (pr == worst_priority && gap < worst_gap)) {
        worst = i;
        worst_priority = pr;
        worst_gap = gap;
      }
    }
    if (worst == 0) break;  // nothing may go yet
    Kept &k = kept_[worst];
    // The grid the states away from the moments are on now (one kept off it for dear frames leaves it as it was, and
    // so does a moment's, which goes only once the grid has).
    if (worst_priority < kLastBeforePriority && k.frame % opt_.every == 0)
      spacing_ = std::max(spacing_, opt_.every << std::min(worst_priority + 1, 30));
    stats_.raw -= k.raw;
    store_->release(k.pieces);
    kept_.erase(kept_.begin() + static_cast<std::ptrdiff_t>(worst));
  }
  stats_.states = kept_.size();
  stats_.pieces = store_->pieces();
  stats_.bytes = store_->bytes();
  stats_.save_seconds += since(t);
}

// --- Seeking -----------------------------------------------------------------------------------------------------

ReplaySeek::Seek ReplaySeek::seek(uint64_t frame, ibara::Machine &m, ReplayPlayer &player) {
  const auto t = Clock::now();
  Seek s;
  s.reached = reached_;
  if (frame > replay_.frames) {
    s.problem = "the replay has " + std::to_string(replay_.frames) + " frames";
    return s;
  }
  if (frame > s.reached) return s;
  Packed &packed = *packed_;
  uint64_t from = 0;
  size_t raw = 0;
  {
    // Copied out under the lock (the worker may let the pieces go as soon as it is out of it), and put together
    // outside it, so the worker is held up as little as may be.
    std::lock_guard<std::mutex> l(lock_);
    const auto at = std::upper_bound(kept_.begin(), kept_.end(), frame,
                                     [](uint64_t f, const Kept &x) { return f < x.frame; });
    if (!store_) {
      s.problem = "no state is kept (the replay is closed)";
      return s;
    }
    // Not yet: the worker has not kept its power-on state (it makes its board first), so not even frame 0 is there.
    if (at == kept_.begin()) return s;
    const Kept &k = *(at - 1);
    from = k.frame;
    raw = k.raw;
    store_->gather(k.pieces, packed);
  }
  const std::vector<uint8_t> &state = packed.last;
  if (!Store::put_together(packed, raw)) {
    s.problem = "a kept state is damaged";
    return s;
  }
  s.unpack = since(t);
  // The frames from the state to the one asked for on the interpreter where the worker's trials found them cheaper
  // there: the recompiler forgets every block it had as a state is loaded, and the frames after cost it more than the
  // interpreter's on Windows, less on a Mac (findings.md, "Seeking in a replay"). The board gets its recompiler back
  // at the frame asked for (both compute the same: the self-test's engine-same).
  bool cheaper = false;
  {
    std::lock_guard<std::mutex> l(lock_);
    cheaper = stats_.interp_frames > 0 && stats_.cold_frames > 0 &&
              stats_.interp_seconds / static_cast<double>(stats_.interp_frames) <
                  stats_.cold_seconds / static_cast<double>(stats_.cold_frames);
  }
  const bool recompiler = opt_.interpret_after_load && cheaper && frame > from && m.cpu_engine() != nullptr &&
                          std::strcmp(m.cpu_engine_name(), "recompiler") == 0;
  s.interpreted = recompiler;
  if (recompiler) m.set_interpreter();
  try {
    m.load_state(state);
  } catch (const ibara::StateError &e) {
    if (recompiler) ibara::recomp::use_recompiler(m);
    s.problem = std::string("the state would not load: ") + e.what();
    return s;
  }
  m.set_cpu_timing(replay_.cpu_timing);
  std::vector<int16_t> sound;
  m.take_sound(sound);  // what the board had kept before is not this replay's
  player.seek(from);
  s.load = since(t) - s.unpack;
  while (m.frame() < frame) {
    player.apply(m);
    m.run_frame();
  }
  if (recompiler) ibara::recomp::use_recompiler(m);
  sound.clear();
  m.take_sound(sound);  // nor the frames played on to get there
  s.ok = true;
  s.from = from;
  s.seconds = since(t);
  s.play = s.seconds - s.load - s.unpack;
  return s;
}

}  // namespace rg
