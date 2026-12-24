#include "rank_view.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>

#include "file_replace.h"
#include "gadgets.h"
#include "machine_engine.h"
#include "replay.h"

namespace rg {

namespace {

constexpr uint8_t kStateHit = 0xE0, kStateBack = 0xA0;  // as the achievements read them (ach_tracker.cpp)
constexpr char kMarksMagic[] = "rank-marks 1";

uint8_t u8(const std::vector<uint8_t> &ram, uint32_t address) {
  const size_t at = (address & 0x1fffffff) - ibara::Machine::kWorkRamBase;
  return at < ram.size() ? ram[at] : 0;
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// The marks

void RankMarks::attach(const std::string &game_id) {
  *this = RankMarks{};
  game_ = game_id;
  mem_ = gadget_memory(game_id);
  if (mem_ && !mem_->plays()) mem_ = nullptr;
}

void RankMarks::after_frame(const ibara::Machine &m) {
  if (!mem_) return;
  const auto frame = static_cast<uint32_t>(m.frame());
  const std::vector<uint8_t> &ram = m.work_ram();
  // Player 1's state and the stage counter, as the rank story and the gadgets read them.
  const bool scene = !mem_->scene || u8(ram, mem_->scene) != 0;
  const uint8_t state = scene ? u8(ram, mem_->player) : 0;
  const int counter = mem_->stage_counter ? u8(ram, mem_->stage_counter)
                      : scene             ? (u8(ram, mem_->stage) + 2) & 0xFF
                                          : 0;
  auto playing = [&](uint8_t s) { return s == mem_->state_on || s == kStateHit || s == kStateBack; };
  if (have_) {
    // A life lost: the ship hit in play. A game over: out of play with no life left. A continue: back from it.
    if (playing(state) && playing(state_) && state == kStateHit && state_ != kStateHit)
      marks_.push_back({frame, RankMark::Kind::kLifeLost});
    if (playing(state_) && state == 0 && counter >= 2 && counter < 0x80) {
      marks_.push_back({frame, RankMark::Kind::kGameOver});
      out_ = true;
      out_since_ = frame;
    }
    if (out_ && playing(state)) {
      if (counter >= 2 && counter < 0x80) marks_.push_back({frame, RankMark::Kind::kContinue});
      out_ = false;
    }
  }
  state_ = state;
  have_ = true;
  // The boss, in a credit only, as the gadgets follow it (gadgets.cpp): a game over empties the slots before the counter
  // goes back, and a boss that went so did not escape.
  const EnemySlots enemies = read_enemies(m, mem_);
  const bool emptied = !playing(state) && std::none_of(enemies.begin(), enemies.end(), [](const EnemySlot &e) { return e.live(); });
  if (counter >= 2 && counter < 0x80 && !emptied)
    boss_.frame(enemies, read_frame_counter(m, mem_));
  else
    boss_.reset();
  const BossWatch::State now = boss_.state();
  if (now != boss_state_) {
    using S = BossWatch::State;
    if (now == S::kHere) marks_.push_back({frame, RankMark::Kind::kBossCame});
    if (boss_state_ == S::kHere)
      marks_.push_back({frame, now == S::kBeaten ? RankMark::Kind::kBossBeaten : RankMark::Kind::kBossGone});
    boss_state_ = now;
  }
}

std::string RankMarks::text() const {
  std::ostringstream o;
  o << kMarksMagic << '\n' << "game " << game_ << '\n' << "whole " << (whole_ ? 1 : 0) << '\n';
  o << "marks " << marks_.size() << '\n';
  for (const RankMark &k : marks_) o << k.frame << ' ' << static_cast<int>(k.kind) << '\n';
  return o.str();
}

std::string RankMarks::parse(const std::string &text, RankMarks &out) {
  out = RankMarks{};
  std::istringstream in(text);
  std::string line, word, game;
  if (!std::getline(in, line) || line != kMarksMagic) return "it is not a file of the credit's marks of this version";
  int whole = 0;
  size_t n = 0;
  if (!(in >> word) || word != "game" || !(in >> game) || !(in >> word) || word != "whole" || !(in >> whole) ||
      !(in >> word) || word != "marks" || !(in >> n) || n > 1000000)
    return "its head is damaged";
  out.attach(game);
  out.whole_ = whole != 0;
  uint32_t last = 0;
  for (size_t i = 0; i < n; ++i) {
    RankMark k;
    int kind = -1;
    if (!(in >> k.frame >> kind) || kind < 0 || kind >= static_cast<int>(RankMark::Kind::kCount) || k.frame < last)
      return "a mark is damaged";
    k.kind = static_cast<RankMark::Kind>(kind);
    last = k.frame;
    out.marks_.push_back(k);
  }
  return {};
}

std::filesystem::path rank_marks_file(const std::filesystem::path &replay_file) {
  std::filesystem::path p = replay_file;
  p.replace_extension(".marks");
  return p;
}

std::string save_rank_marks(const std::filesystem::path &file, const RankMarks &marks) {
  std::filesystem::path temp = file;
  temp += ".tmp";
  {
    std::ofstream out(temp, std::ios::binary | std::ios::trunc);
    out << marks.text();
    if (!out) return "it could not be written";
  }
  std::error_code ec;
  replace_file(temp, file, ec);
  if (ec) {
    std::filesystem::remove(temp, ec);
    return "it could not be put in place";
  }
  return {};
}

std::string load_rank_marks(const std::filesystem::path &file, RankMarks &out) {
  std::ifstream in(file, std::ios::binary);
  if (!in) return "it cannot be read";
  std::ostringstream all;
  all << in.rdbuf();
  if (all.str().size() > (16u << 20)) return "it is damaged";
  return RankMarks::parse(all.str(), out);
}

std::string tell_rank_of_replay(const Replay &r, const ibara::Roms &roms, bool recompiler, RankStory &story,
                                RankMarks &marks, std::atomic<float> *progress, const std::atomic<bool> *cancel) {
  if (roms.game == nullptr) return "no ROM set";
  auto m = std::make_unique<ibara::Machine>(roms, r.clock);
  m->set_cpu_timing(r.cpu_timing);
  if (recompiler) ibara::recomp::use_recompiler(*m);
  m->set_eeprom(r.eeprom);
  story.attach(*m, r.game);
  marks.attach(r.game);
  if (!story.known()) return "the game has no rank story";
  ReplayPlayer player(r);
  const double frames = static_cast<double>(std::max<uint64_t>(1, player.frames()));
  while (m->frame() < player.frames()) {
    if (cancel && cancel->load()) {
      story.detach();
      return "cancelled";
    }
    player.apply(*m);
    m->run_frame();
    story.after_frame(*m);
    marks.after_frame(*m);
    if (progress && (m->frame() & 63) == 0) progress->store(static_cast<float>(static_cast<double>(m->frame()) / frames));
  }
  story.finish();
  story.detach();
  if (progress) progress->store(1);
  return {};
}

// ---------------------------------------------------------------------------------------------------------------
// The view

double rank_gauge(uint32_t raw, uint32_t base) {
  const double b = base ? static_cast<double>(base) : 16777216.0;
  return (b - static_cast<double>(raw)) / b * 100.0;
}

double rank_amount(int64_t raw, uint32_t base) {
  const double b = base ? static_cast<double>(base) : 16777216.0;
  return static_cast<double>(raw) / b * 100.0;
}

std::string rank_amount_text(double amount) {
  const double a = std::fabs(amount);
  char b[32];
  if (a == 0) return "0";
  if (a < 0.05) return "<0.1";
  if (a >= 100)
    std::snprintf(b, sizeof b, "%.0f", a);
  else
    std::snprintf(b, sizeof b, "%.1f", a);
  return b;
}

double RankView::gauge_at(uint32_t frame) const {
  if (line.empty()) return 0;
  if (frame <= line.front().frame) return line.front().gauge;
  // The last point at or before the frame, toward the next one.
  auto it = std::upper_bound(line.begin(), line.end(), frame, [](uint32_t f, const Point &p) { return f < p.frame; });
  if (it == line.end()) return line.back().gauge;
  const Point &b = *it, &a = *(it - 1);
  if (b.frame == a.frame) return b.gauge;
  return a.gauge + (b.gauge - a.gauge) * static_cast<double>(frame - a.frame) / static_cast<double>(b.frame - a.frame);
}

int RankView::stage_at(uint32_t frame) const {
  int s = stages.empty() ? 0 : stages.front().stage;
  for (const Stage &st : stages)
    if (frame >= st.from) s = st.stage;
  return s;
}

RankView make_rank_view(const RankStory &story, const RankMarks *marks, int credit) {
  RankView v;
  v.game = story.game();
  v.credits = static_cast<int>(story.credits().size());
  if (v.credits == 0) return v;
  if (credit < 0 || credit >= v.credits) credit = v.credits - 1;
  v.credit = credit;
  const RankCredit &c = story.credits()[static_cast<size_t>(credit)];
  v.ended = c.ended;
  v.from = c.from;
  v.to = std::max(c.to, c.from);
  v.base = c.rank_from;
  v.start = rank_gauge(c.rank_from, v.base);
  v.end = rank_gauge(c.rank_to, v.base);
  for (const RankStage &s : c.stages) v.stages.push_back({s.stage, s.from, s.to});

  // The line: the moments of this credit and its samples, in frame order.
  std::vector<RankJump> moments;
  for (const RankJump &m : story.moments())
    if (m.frame >= c.from && m.frame <= c.to) moments.push_back(m);
  std::vector<RankSample> samples;
  for (const RankSample &s : story.samples())
    if (s.frame >= c.from && s.frame <= c.to) samples.push_back(s);
  int64_t rank = c.rank_from;  // the game's word, as the line goes
  uint32_t f0 = c.from;        // the frame `rank` stands after (the credit's own frame counts from its first change)
  bool first = true;
  v.line.push_back({c.from, rank_gauge(c.rank_from, v.base)});
  size_t mi = 0;
  for (const RankSample &s : samples) {
    // This stretch: the moments in it, and what crept over it (spread evenly over its frames).
    const int64_t creep = s.creep_sum();
    const uint32_t span = s.frame - f0 + (first ? 1 : 0);
    const uint32_t start = first ? c.from - 1 : f0;  // the frame before the stretch's first
    int64_t moved = 0;
    while (mi < moments.size() && moments[mi].frame <= s.frame) {
      const RankJump &m = moments[mi++];
      const int64_t crept = span ? creep * static_cast<int64_t>(m.frame - start) / static_cast<int64_t>(span) : 0;
      const int64_t before = rank + moved + crept;
      moved += m.change;
      v.line.push_back({m.frame, rank_gauge(static_cast<uint32_t>(std::max<int64_t>(0, before)), v.base)});
      v.line.push_back({m.frame, rank_gauge(static_cast<uint32_t>(std::max<int64_t>(0, before + m.change)), v.base)});
    }
    rank = s.rank;  // the board's, after the sample's frame
    f0 = s.frame;
    first = false;
    v.line.push_back({s.frame, rank_gauge(s.rank, v.base)});
  }
  for (; mi < moments.size(); ++mi) {  // after the last sample (a recording that stopped between two)
    const RankJump &m = moments[mi];
    v.line.push_back({m.frame, rank_gauge(static_cast<uint32_t>(std::max<int64_t>(0, rank)), v.base)});
    rank += m.change;
    v.line.push_back({m.frame, rank_gauge(static_cast<uint32_t>(std::max<int64_t>(0, rank)), v.base)});
  }
  if (v.line.back().frame < v.to) v.line.push_back({v.to, rank_gauge(c.rank_to, v.base)});
  double most = 0, least = 0;
  for (const RankView::Point &p : v.line) most = std::max(most, p.gauge), least = std::min(least, p.gauge);
  // The axis: the line a little under its top (a few percent of room), in round steps, so a quiet credit's line is
  // not a flat stroke along the floor of the chart.
  {
    static const double kTops[][2] = {{5, 1}, {10, 2}, {20, 5}, {25, 5}, {40, 10}, {50, 10}, {75, 25}, {100, 25}};
    const double want = most * 1.06;
    v.top = 0;
    for (const auto &t : kTops)
      if (want <= t[0] + 1e-9) {
        v.top = t[0];
        v.grid = t[1];
        break;
      }
    if (v.top == 0) {  // past the gauge's 100 (harder than anything the board had at the credit's start)
      v.grid = want > 200 ? 50 : 25;
      v.top = std::ceil(want / v.grid - 1e-9) * v.grid;
    }
    if (least < -1e-6) v.floor = -std::ceil(-least * 1.06 / v.grid - 1e-9) * v.grid;
  }

  // Raised and lowered, by cause, largest first.
  for (int i = 0; i < kRankCauses; ++i) {
    const auto cause = static_cast<RankCause>(i);
    const int64_t harder = c.sums.harder[static_cast<size_t>(i)], easier = c.sums.easier[static_cast<size_t>(i)];
    if (harder > 0) v.raised.push_back({cause, harder, rank_amount(harder, v.base)});
    if (easier > 0) v.lowered.push_back({cause, easier, rank_amount(easier, v.base)});
  }
  auto larger = [](const RankView::Row &a, const RankView::Row &b) {
    return a.raw != b.raw ? a.raw > b.raw : static_cast<int>(a.cause) < static_cast<int>(b.cause);
  };
  std::stable_sort(v.raised.begin(), v.raised.end(), larger);
  std::stable_sort(v.lowered.begin(), v.lowered.end(), larger);
  for (const RankJump &m : c.sums.top) {
    if (m.change == 0) continue;
    // The story's word: below 0 harder, which raises the gauge.
    v.top_moments.push_back({m, -rank_amount(m.change, v.base), v.stage_at(m.frame)});
  }

  // The marks of this credit.
  if (marks && marks->known() && marks->game() == story.game()) {
    v.marks = true;
    RankView::Boss *open = nullptr;
    for (const RankMark &k : marks->marks()) {
      if (k.frame < c.from || k.frame > v.to + 1) continue;
      switch (k.kind) {
        case RankMark::Kind::kLifeLost: v.lives.push_back(k.frame); break;
        case RankMark::Kind::kGameOver: v.game_overs.push_back(k.frame); break;
        case RankMark::Kind::kContinue: v.continues.push_back(k.frame); break;
        case RankMark::Kind::kBossCame:
          v.bosses.push_back({k.frame, v.to, false, v.stage_at(k.frame)});
          open = &v.bosses.back();
          break;
        case RankMark::Kind::kBossBeaten:
        case RankMark::Kind::kBossGone:
          if (open) {
            open->to = std::min(k.frame, v.to);
            open->beaten = k.kind == RankMark::Kind::kBossBeaten;
            open = nullptr;
          }
          break;
        default: break;
      }
    }
  }
  return v;
}

std::vector<RankColumn> rank_columns(const RankView &v, int n) {
  std::vector<RankColumn> out(static_cast<size_t>(std::max(0, n)));
  if (n <= 0 || v.line.empty()) return out;
  const double span = std::max<double>(1, static_cast<double>(v.to - v.from));
  auto column = [&](double frame) {
    return std::clamp(static_cast<int>(std::floor((frame - v.from) / span * n)), 0, n - 1);
  };
  auto put = [&](int i, double g) {
    RankColumn &c = out[static_cast<size_t>(i)];
    if (!c.any) {
      c.lo = c.hi = g;
      c.any = true;
    } else {
      c.lo = std::min(c.lo, g);
      c.hi = std::max(c.hi, g);
    }
  };
  // Each point in its column, and each straight piece between two points across the columns it passes.
  for (size_t i = 0; i < v.line.size(); ++i) {
    const RankView::Point &p = v.line[i];
    put(column(p.frame), p.gauge);
    if (i + 1 < v.line.size()) {
      const RankView::Point &q = v.line[i + 1];
      const int a = column(p.frame), b = column(q.frame);
      for (int k = a + 1; k <= b; ++k) {
        // Where the piece enters column k.
        const double f = v.from + span * k / n;
        const double t = q.frame > p.frame ? (f - p.frame) / static_cast<double>(q.frame - p.frame) : 1;
        const double g = p.gauge + (q.gauge - p.gauge) * std::clamp(t, 0.0, 1.0);
        put(k - 1, g);
        put(k, g);
      }
    }
  }
  return out;
}

}  // namespace rg
