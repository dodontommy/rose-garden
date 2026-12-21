#include "boss_watch.h"

#include <algorithm>
#include <sstream>

#include "gadgets.h"
#include "machine.h"

namespace rg {

EnemySlots read_enemies(const ibara::Machine &m, const GadgetMemory *mem) {
  EnemySlots out;
  if (!mem || !mem->enemies) return out;
  const std::vector<uint8_t> &ram = m.work_ram();
  const size_t base = mem->enemies - ibara::Machine::kWorkRamBase;
  if (base + static_cast<size_t>(EnemySlot::kSlots) * mem->enemy.size > ram.size()) return out;
  const EnemyLayout &lay = mem->enemy;
  for (size_t i = 0; i < out.size(); ++i) {
    const uint8_t *p = &ram[base + i * lay.size];
    auto u16 = [p](size_t at) { return static_cast<uint32_t>(p[at] << 8 | p[at + 1]); };
    auto u32 = [&](size_t at) { return u16(at) << 16 | u16(at + 2); };
    EnemySlot &e = out[i];
    e.flags = u32(0x00);
    e.kind = u32(0x04);
    e.up = static_cast<int16_t>(u16(lay.up));  // 16.16: its whole part
    e.across = static_cast<int16_t>(u16(lay.across));
    e.health = static_cast<int16_t>(u16(lay.health));  // a word: the one after it is something else
    e.score = u32(lay.score);
    e.generation = static_cast<int>(u16(lay.generation));
    e.opened = (e.flags & lay.open) && !(e.flags & lay.shut);
    e.body = !lay.big || (e.flags & lay.big);
  }
  return out;
}

void BossWatch::note_tops(const EnemySlots &slots) {
  for (size_t i = 0; i < slots.size(); ++i) {
    const EnemySlot &e = slots[i];
    Top &t = tops_[i];
    if (!e.live()) {
      t = Top{};
      continue;
    }
    if (t.generation != e.generation || t.kind != e.kind) t = {e.generation, 0, e.kind};
    t.top = std::max(t.top, e.health);
  }
}

void BossWatch::take_parts(const EnemySlots &slots) {
  parts_.clear();
  for (size_t i = 0; i < slots.size(); ++i) {
    const EnemySlot &e = slots[i];
    if (static_cast<int>(i) == core_.slot || !e.own() || !e.open() || e.kind != core_.kind || e.score < kPartScore) continue;
    parts_.push_back({static_cast<int>(i), e.generation, e.kind, e.score, e.health, tops_[i].top});
  }
}

void BossWatch::frame(const EnemySlots &slots, uint32_t counter) {
  const bool first = !have_;
  have_ = true;
  note_tops(slots);
  if (state_ == State::kHere) {
    const EnemySlot &e = slots[static_cast<size_t>(core_.slot)];
    if (timed_) elapsed_ = counter - from_;
    const bool same = e.generation == core_.generation && e.kind == core_.kind;
    if (same && e.live() && e.health > 0) {
      core_.health = e.health;
      core_.top = std::max(core_.top, tops_[static_cast<size_t>(core_.slot)].top);
      take_parts(slots);
      return;
    }
    // Beaten when its own health ran out, in the slot still or as it was left; else it went with what it had.
    state_ = same && e.health <= 0 ? State::kBeaten : State::kGone;
    if (state_ == State::kBeaten) core_.health = 0;
    parts_.clear();
    ended_ = true;
    ended_kind_ = core_.kind;
  }

  // The strongest claim to be a boss: a big enemy with health of its own that scores as one.
  int best = -1;
  bool ended_there = false;
  for (size_t i = 0; i < slots.size(); ++i) {
    const EnemySlot &e = slots[i];
    if (!e.own() || !e.big() || e.score < kCoreScore) continue;
    if (ended_ && e.kind == ended_kind_) {
      ended_there = true;
      continue;
    }
    if (best >= 0) {
      const EnemySlot &b = slots[static_cast<size_t>(best)];
      if (e.score < b.score || (e.score == b.score && e.health <= b.health)) continue;
    }
    best = static_cast<int>(i);
  }
  if (!ended_there) ended_ = false;
  if (best < 0) return;
  // It has come once any of it is in the fight inside the playfield (a boss in layers sends the outer ones first).
  const EnemySlot &b = slots[static_cast<size_t>(best)];
  const bool come = std::any_of(slots.begin(), slots.end(), [&](const EnemySlot &e) {
    return e.kind == b.kind && e.own() && e.fights() && e.in_field();
  });
  if (!come) return;
  state_ = State::kHere;
  core_ = {best, b.generation, b.kind, b.score, b.health, tops_[static_cast<size_t>(best)].top};
  from_ = counter;
  elapsed_ = 0;
  timed_ = !first;
  take_parts(slots);
}

std::string BossWatch::mark() const {
  if (state_ != State::kHere || !timed_) return {};
  std::ostringstream o;
  o << from_ << ' ' << core_.slot << ' ' << core_.generation << ' ' << core_.kind << ' ' << core_.score;
  for (size_t i = 0; i < tops_.size(); ++i)
    if (tops_[i].generation >= 0 && tops_[i].kind == core_.kind)
      o << ' ' << i << ' ' << tops_[i].generation << ' ' << tops_[i].top;
  return o.str();
}

void BossWatch::resume(std::string_view mark) {
  reset();
  std::istringstream in{std::string(mark)};
  Part c;
  uint32_t from = 0;
  if (!(in >> from >> c.slot >> c.generation >> c.kind >> c.score) || c.slot < 0 ||
      c.slot >= static_cast<int>(EnemySlot::kSlots))
    return;
  for (int slot = 0, generation = 0, top = 0; in >> slot >> generation >> top;)
    if (slot >= 0 && slot < static_cast<int>(EnemySlot::kSlots)) tops_[static_cast<size_t>(slot)] = {generation, top, c.kind};
  c.top = tops_[static_cast<size_t>(c.slot)].top;
  core_ = c;
  from_ = from;
  timed_ = true;
  state_ = State::kHere;
}

void BossWatch::show_for_test(State s, const Part &core, std::vector<Part> parts, uint32_t elapsed) {
  state_ = s;
  core_ = core;
  parts_ = std::move(parts);
  elapsed_ = elapsed;
  timed_ = true;
}

}  // namespace rg
