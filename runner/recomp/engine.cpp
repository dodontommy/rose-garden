#include "engine.h"

#include <algorithm>
#include <chrono>
#include <cstring>

#include "cache_layout.h"
#include "sh3_access.h"

namespace ibara::recomp {
namespace {
using A = Sh3Access;
constexpr uint8_t kSlotNone = 0;
constexpr uint32_t SH34_AM = 0x1fffffff;
}  // namespace

Engine::Engine(Sh3 &cpu, const CodeMemory &code, const Sh3Bus::Direct &direct)
    : cpu_(cpu), code_(code), translator_(memory_, code, env_), stepper_(cpu), hot_(kHotSize), jumps_(kJumpEntries) {
  ctx_.cpu = &cpu;
  ctx_.engine = this;
  env_.ctx = &ctx_;
  env_.direct = direct;
  if (direct.ram && direct.ram_size) {
    const size_t regions = (size_t{direct.ram_size} + (1u << kCodeRegionShift) - 1) >> kCodeRegionShift;
    code_map_.assign(regions, 0);
    region_blocks_.resize(regions);
    env_.code_map = code_map_.data();
  }
  env_.inline_cache = CacheLayout::check();
  env_.jumps = jumps_.data();
}

void Engine::forget_all() {
  blocks_.clear();
  memory_.reset();
  std::fill(code_map_.begin(), code_map_.end(), uint8_t{0});
  for (auto &v : region_blocks_) v.clear();
  std::fill(hot_.begin(), hot_.end(), Hot{});
  made_since_cut_.clear();
  made_overflowed_ = false;
  ++table_gen_;
  ++stats_.flushes;
}

bool Engine::ram_same(const Block &b) { return std::memcmp(b.host, b.copy.data(), b.bytes) == 0; }

std::unique_ptr<Block> Engine::translate(uint32_t pc, uint32_t at, int limit) {
  const auto start = std::chrono::steady_clock::now();
  std::unique_ptr<Block> made = translator_.translate(cpu_, pc, at, limit);
  const auto ns = static_cast<uint64_t>(
      std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count());
  stats_.translate_ns += ns;
  spent_ns_ += ns;
  // A watched instruction (Sh3::set_watch) is the interpreter's loop's, which calls the watch before it: a block that
  // holds one is not run, and the loop runs its instructions one at a time (the same instructions at the same cycles).
  if (made && made->code) {
    for (uint32_t w : A::watched(cpu_)) {
      if (w >= made->phys && w < made->phys + made->bytes) {
        auto none = std::make_unique<Block>();
        none->pc = made->pc;
        none->at = made->at;
        return none;
      }
    }
  }
  return made;
}

std::unique_ptr<Block> Engine::translate_alone(uint32_t pc, uint32_t at, int limit) {
  std::unique_ptr<Block> b = translate(pc, at, limit);
  // Its writes over itself must be seen, as the block it was cut from has them seen.
  if (b && b->code && b->writable && !code_map_.empty()) {
    const uint32_t off = (b->phys - env_.direct.ram_base);
    for (uint32_t r = off >> kCodeRegionShift; r <= (off + b->bytes - 1) >> kCodeRegionShift; ++r) code_map_[r] = 1;
  }
  return b;
}

Block *Engine::insert(std::unique_ptr<Block> made) {
  Block *b = made.get();
  if (b->code) {
    ++stats_.blocks;
    stats_.block_instructions += b->count;
    stats_.block_handed += static_cast<uint64_t>(b->count - b->translated);
    if (b->writable) {
      ++stats_.ram_blocks;
      b->checked = ctx_.epoch;  // translated from what RAM holds now
      const uint32_t off = b->phys - env_.direct.ram_base;
      if (!code_map_.empty() && off < env_.direct.ram_size) {
        for (uint32_t r = off >> kCodeRegionShift; r <= (off + b->bytes - 1) >> kCodeRegionShift; ++r) {
          code_map_[r] = 1;
          region_blocks_[r].push_back(b);
        }
      }
    }
  }
  const uint64_t k = key(b->pc, b->at);
  if (blocks_cache_timing_ && !made_overflowed_) {
    made_since_cut_.push_back(k);
    if (made_since_cut_.size() > kMadeKept) {
      made_since_cut_.clear();
      made_overflowed_ = true;
    }
  }
  blocks_[k] = std::move(made);
  hot_[hot_index(k)] = Hot{k, b};
  return b;
}

void Engine::erase(uint64_t k) {
  auto it = blocks_.find(k);
  if (it == blocks_.end()) return;
  Block *b = it->second.get();
  if (b->code && b->writable && !code_map_.empty()) {
    const uint32_t off = b->phys - env_.direct.ram_base;
    if (off < env_.direct.ram_size)
      for (uint32_t r = off >> kCodeRegionShift; r <= (off + b->bytes - 1) >> kCodeRegionShift; ++r) {
        auto &v = region_blocks_[r];
        v.erase(std::remove(v.begin(), v.end(), b), v.end());
      }
  }
  Hot &h = hot_[hot_index(k)];
  if (h.key == k) h = Hot{};
  blocks_.erase(it);
  ++table_gen_;  // links to it are not trusted any more
}

void Engine::code_cut(size_t size) {
  // A block past `size` was made since the mark the model went back to, and so since the last cut.
  if (blocks_cache_timing_) {
    std::vector<uint64_t> all;
    if (made_overflowed_)
      for (const auto &[k, b] : blocks_) all.push_back(k);
    for (const uint64_t k : made_overflowed_ ? all : made_since_cut_)
      if (auto it = blocks_.find(k); it != blocks_.end() && it->second->at >= size) erase(k);
  }
  made_since_cut_.clear();
  made_overflowed_ = false;
  ++table_gen_;
  model_size_ = size;
}

// The code model only grows while the CPU runs; smaller, it was reset (a state load, a reset), and the blocks that
// worked out its walk from positions in it are forgotten with it.
void Engine::check_model() {
  const size_t size = A::code(cpu_).size();
  if (size < model_size_ && A::cache_timing(cpu_)) forget_all();
  model_size_ = size;
}

bool Engine::next_may_write() const {
  bool writable = false;
  const uint8_t *p = code_.code(A::s(cpu_).pc & SH34_AM, writable);
  return !p || may_write(static_cast<uint16_t>((p[0] << 8) | p[1]));
}

Block *Engine::block_at(uint32_t pc, uint32_t at) {
  const uint64_t k = key(pc, at);
  Hot &h = hot_[hot_index(k)];
  Block *b = nullptr;
  if (h.key == k) {
    b = h.block;
  } else {
    auto it = blocks_.find(k);
    if (it != blocks_.end()) {
      b = it->second.get();
      h = Hot{k, b};
    }
  }
  if (b) {
    // Code written over is translated anew: a block from RAM runs only while RAM still holds what it was made from.
    if (!b->writable || !b->code || b->checked == ctx_.epoch) return b;
    ++stats_.ram_checks;
    stats_.ram_check_bytes += b->bytes;
    if (ram_same(*b)) {
      b->checked = ctx_.epoch;
      return b;
    }
    erase(k);
    ++stats_.retranslated;
  }
  if (!memory_.available()) return nullptr;
  if (!may_translate()) {
    ++stats_.deferred;
    return nullptr;  // the interpreter's loop runs it this time
  }
  std::unique_ptr<Block> made = translate(pc, at, Translator::kMaxInstructions);
  if (!made) {
    forget_all();
    made = translate(pc, at, Translator::kMaxInstructions);
    if (!made) {  // not even an empty memory takes it: no block here
      made = std::make_unique<Block>();
      made->pc = pc;
      made->at = at;
    }
  }
  return insert(std::move(made));
}

Block *Engine::next_block(uint32_t pc, uint32_t at) {
  const uint64_t k = key(pc, at);
  Block *b = nullptr;
  auto it = blocks_.find(k);
  if (it != blocks_.end()) {
    b = it->second.get();
  } else {
    if (!memory_.available()) return nullptr;
    if (!may_translate()) {
      ++stats_.deferred;
      return nullptr;  // the block leaves; the engine's loop runs the target
    }
    std::unique_ptr<Block> made = translate(pc, at, Translator::kMaxInstructions);
    if (!made) return nullptr;  // the code memory is full: the engine forgets every block, not a link
    b = insert(std::move(made));
  }
  return b->code ? b : nullptr;
}

const BlockContext &Engine::run_block(Block &block) {
  ctx_.block = &block;
  ctx_.code_written = 0;
  ctx_.executed = 0;
  ctx_.exit = kExitNext;
  ctx_.links = 0;
  ctx_.linked = 0;
  ctx_.jump_hits = 0;
  ctx_.gen_table = uint64_t{table_gen_} << 32;
  ctx_.gen = ctx_.gen_table | static_cast<uint32_t>(A::code(cpu_).size());
  ctx_.budget = link_budget_;
  const uint64_t handed = stats_.run_handed;
  block.code(&ctx_);
  ctx_.links = link_budget_ - ctx_.budget;  // a link takes one off the budget
  if (block.cache_timing) stepper_.set_at(ctx_.at);
  ++block.runs;
  ++stats_.runs;
  stats_.links += ctx_.links;
  stats_.link_jump_cache += ctx_.jump_hits;
  stats_.run_translated += ctx_.linked + ctx_.executed - (stats_.run_handed - handed);
  return ctx_;
}

bool Engine::finish(const BlockContext &ctx) {
  if (!A::cache_timing(cpu_)) {
    // run_until's loop after an instruction outside a delay slot: a pending interrupt is taken (unless the block took
    // it already).
    auto &s = A::s(cpu_);
    if (ctx.exit != kExitIrq && ctx.linked + ctx.executed > 0 && A::test_irq(cpu_) && !s.delay)
      A::check_pending_irq(cpu_);
    return A::icount(cpu_) <= 0;
  }
  switch (ctx.exit) {
    case kExitSlice: return true;
    case kExitJump: stepper_.complete_jump(); return false;
    case kExitValidate: stepper_.complete_validate(); return false;
    default: return false;
  }
}

void Engine::code_write(uint32_t phys, uint32_t size) {
  phys &= SH34_AM;
  if (const Block *cur = ctx_.block; cur && cur->writable && phys < cur->phys + cur->bytes && cur->phys < phys + size)
    ctx_.code_written = 1;
  ram_written(phys, size);
}

void Engine::ram_written(uint32_t phys, uint32_t size) {
  phys &= SH34_AM;
  auto covers = [&](const Block &b) { return phys < b.phys + b.bytes && b.phys < phys + size; };
  const uint32_t off = phys - env_.direct.ram_base;
  if (code_map_.empty() || off >= env_.direct.ram_size) return;
  const uint32_t last = std::min<uint32_t>((off + size - 1) >> kCodeRegionShift,
                                           static_cast<uint32_t>(region_blocks_.size() - 1));
  for (uint32_t r = off >> kCodeRegionShift; r <= last; ++r)
    for (Block *b : region_blocks_[r])
      if (covers(*b)) b->checked = 0;
}

void Engine::device_write() {
  ++ctx_.epoch;
  if (const Block *cur = ctx_.block; cur && cur->writable && !ram_same(*cur)) ctx_.code_written = 1;
}

void Engine::count_handed(uint16_t op) {
  ++stats_.run_handed;
  if (handed_ops_) ++(*handed_ops_)[op];
}

const void *Engine::link(Link &cell, uint32_t pc) {
  if (A::trace(cpu_)) return nullptr;
  ++stats_.link_lookups;
  // A target found by its PC alone: through the code model's hash table, or in the interpreter timing (where a block
  // is known by its PC) to a register's target.
  JumpEntry *jump = nullptr;
  const bool by_pc = cell.kind == kLinkJump || (cell.dynamic && !A::cache_timing(cpu_));
  const uint64_t gen = cell.kind == kLinkJump ? ctx_.gen : ctx_.gen_table;
  if (by_pc) {
    jump = &jumps_[jump_index(pc)];
    if (jump->gen == gen && jump->pc == pc && *jump->valid == ctx_.epoch) {
      ++stats_.link_jump_cache;
      return fill(cell, jump->block, pc);
    }
  }
  uint32_t at = 0;
  if (A::cache_timing(cpu_)) {
    // What run_until_cache's loop does before the next pass reaches the block, when it does so without compiling.
    const ShDrcCode &code = A::code(cpu_);
    switch (cell.kind) {
      case kLinkNext:
        at = cell.at;
        if (at >= code.size() || code.desc(at).pc != pc) return nullptr;  // the stepper jumps first
        break;
      case kLinkJump:
        if (!stepper_.try_jump(pc, at)) return nullptr;
        break;
      default:
        at = cell.at;
        if (!stepper_.valid_at(at)) return nullptr;
        break;
    }
  }
  Block *b = next_block(pc, at);
  if (!b) return nullptr;
  if (b->writable && b->checked != ctx_.epoch) {
    ++stats_.ram_checks;
    stats_.ram_check_bytes += b->bytes;
    if (!ram_same(*b)) return nullptr;  // the engine translates it again
    b->checked = ctx_.epoch;
  }
  if (jump) {
    jump->gen = gen;
    jump->pc = pc;
    jump->block = b;
    jump->valid = b->writable ? &b->checked : &ctx_.epoch;
    jump->body = b->body;
  }
  return fill(cell, b, pc);
}

const void *Engine::fill(Link &cell, Block *b, uint32_t pc) {
  cell.gen = cell.kind == kLinkJump ? ctx_.gen : ctx_.gen_table;
  if (cell.dynamic) ++stats_.link_dynamic;
  cell.to = b;
  cell.body = b->body;
  cell.valid = b->writable ? &b->checked : &ctx_.epoch;
  if (cell.dynamic) cell.pc = pc;
  ctx_.block = b;
  return b->body;
}

// Sh3::run_until.
void Engine::run_until(uint64_t target) {
  A::aborted(cpu_) = false;
  uint64_t &cycles = A::cycles(cpu_);
  if (cycles >= target) return;
  A::slice_start(cpu_) = cycles;
  A::slice_budget(cpu_) = static_cast<int>(target - cycles);
  A::slice_stolen(cpu_) = 0;
  A::icount(cpu_) = A::slice_budget(cpu_);
  A::running(cpu_) = true;
  const bool cache = A::cache_timing(cpu_);
  if (cache != blocks_cache_timing_) {
    forget_all();
    blocks_cache_timing_ = cache;
  }
  if (cache) {
    check_model();
    run_cache_timing();
  } else {
    run_interpreter_timing();
  }
  A::running(cpu_) = false;
  cycles = A::slice_start(cpu_) + static_cast<uint64_t>(static_cast<int64_t>(A::slice_budget(cpu_)) -
                                                        A::icount(cpu_) - A::slice_stolen(cpu_));
}

void Engine::run_interpreter_timing() {
  auto &s = A::s(cpu_);
  do {
    if (blocks_on_ && !s.delay && !A::trace(cpu_)) {
      if (Block *b = block_at(s.pc, 0); b && b->code) {
        if (runner_) {
          if (runner_->run(*this, *b).steps > 0) continue;
        } else {
          const BlockContext &ctx = run_block(*b);
          if (ctx.linked + ctx.executed > 0) {
            finish(ctx);
            continue;
          }
        }
      }
    }
    const bool writes = next_may_write();
    stepper_.step();
    ++stats_.stepped;
    if (writes) ram_changed();  // its writes went past the code map
  } while (A::icount(cpu_) > 0);
}

void Engine::run_cache_timing() {
  auto &s = A::s(cpu_);
  const ShDrcCode &code = A::code(cpu_);
  const bool slot = s.delay != 0;
  stepper_.begin_cache();
  if (slot) ram_changed();  // a delay slot run first, whatever it wrote
  for (;;) {
    if (blocks_on_ && !s.delay && A::slot_update(cpu_) == kSlotNone && !A::trace(cpu_)) {
      // A block starts where the code model is at its first instruction; elsewhere the pass jumps first.
      const uint32_t at = stepper_.at();
      if (at < code.size() && code.desc(at).pc == s.pc) {
        if (Block *b = block_at(s.pc, at); b && b->code) {
          if (runner_) {
            const BlockRunner::Result r = runner_->run(*this, *b);
            if (r.slice_end) return;
            if (r.steps > 0) continue;
          } else {
            const BlockContext &ctx = run_block(*b);
            if (ctx.linked + ctx.executed > 0) {
              if (finish(ctx)) return;
              continue;
            }
          }
        }
      }
    }
    ++stats_.stepped;
    const bool writes = next_may_write();
    const bool end = stepper_.step_cache();
    if (writes) ram_changed();  // its writes went past the code map
    if (end) return;
  }
}

}  // namespace ibara::recomp
