#include "engine.h"

#include <chrono>
#include <cstring>

#include "sh3_access.h"

namespace ibara::recomp {
namespace {
using A = Sh3Access;
constexpr uint8_t kSlotNone = 0;
}  // namespace

Engine::Engine(Sh3 &cpu, const CodeMemory &code)
    : cpu_(cpu), translator_(memory_, code), stepper_(cpu) {}

uint32_t Engine::handed_in(const Block &block, uint32_t executed) {
  uint32_t n = 0;
  for (uint32_t i = 0; i < executed && i < block.handed.size(); ++i) n += block.handed[i];
  return n;
}

void Engine::count_handed(const Block &block, uint32_t executed) {
  if (!handed_ops_) return;
  for (uint32_t i = 0; i < executed && i < block.handed.size(); ++i)
    if (block.handed[i]) ++(*handed_ops_)[block.ops[i]];
}

void Engine::forget_all() {
  blocks_.clear();
  memory_.reset();
  ++stats_.flushes;
}

Block *Engine::block_at(uint32_t pc) {
  if (!memory_.available()) return nullptr;
  const bool cache = A::cache_timing(cpu_);
  if (cache != blocks_cache_timing_) {
    blocks_.clear();
    memory_.reset();
    blocks_cache_timing_ = cache;
  }
  auto it = blocks_.find(pc);
  if (it != blocks_.end()) {
    Block *b = it->second.get();
    // Code written over is translated anew: a block from RAM runs only while RAM still holds what it was made from.
    if (!b->writable || !b->code) return b;
    ++stats_.ram_checks;
    stats_.ram_check_bytes += b->bytes;
    if (std::memcmp(b->host, b->copy.data(), b->bytes) == 0) return b;
    blocks_.erase(it);
    ++stats_.retranslated;
  }
  const auto start = std::chrono::steady_clock::now();
  std::unique_ptr<Block> made = translator_.translate(cpu_, pc);
  if (!made) {
    forget_all();
    made = translator_.translate(cpu_, pc);
    if (!made) {  // not even an empty memory takes it: no block here
      made = std::make_unique<Block>();
      made->pc = pc;
    }
  }
  stats_.translate_ns += static_cast<uint64_t>(
      std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count());
  if (made->code) {
    ++stats_.blocks;
    if (made->writable) ++stats_.ram_blocks;
    stats_.block_instructions += made->count;
    stats_.block_handed += static_cast<uint64_t>(made->count - made->translated);
  }
  Block *b = made.get();
  blocks_[pc] = std::move(made);
  return b;
}

void Engine::run_block(Block &block, BlockContext &ctx) {
  ctx.cpu = &cpu_;
  ctx.block = &block;
  ctx.code_written = 0;
  ctx.executed = 0;
  ctx.exit = kExitNext;
  if (block.cache_timing) {
    ctx.descs = &A::code(cpu_).desc(0);
    ctx.at = stepper_.at();
  }
  block.code(&ctx);
  if (block.cache_timing) stepper_.set_at(ctx.at);
  ++block.runs;
  ++stats_.runs;
  const uint32_t handed = handed_in(block, ctx.executed);
  stats_.run_handed += handed;
  if (handed) count_handed(block, ctx.executed);
  stats_.run_translated += ctx.executed - handed;
}

bool Engine::finish(const BlockContext &ctx) {
  if (!A::cache_timing(cpu_)) {
    // run_until's loop after an instruction outside a delay slot: a pending interrupt is taken.
    auto &s = A::s(cpu_);
    if (ctx.executed > 0 && A::test_irq(cpu_) && !s.delay) A::check_pending_irq(cpu_);
    return A::icount(cpu_) <= 0;
  }
  switch (ctx.exit) {
    case kExitSlice: return true;
    case kExitJump: stepper_.complete_jump(); return false;
    case kExitValidate: stepper_.complete_validate(); return false;
    default: return false;
  }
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
  if (A::cache_timing(cpu_))
    run_cache_timing();
  else
    run_interpreter_timing();
  A::running(cpu_) = false;
  cycles = A::slice_start(cpu_) + static_cast<uint64_t>(static_cast<int64_t>(A::slice_budget(cpu_)) -
                                                        A::icount(cpu_) - A::slice_stolen(cpu_));
}

void Engine::run_interpreter_timing() {
  auto &s = A::s(cpu_);
  do {
    if (blocks_on_ && !s.delay && !A::trace(cpu_)) {
      if (Block *b = block_at(s.pc); b && b->code) {
        if (runner_) {
          if (runner_->run(*this, *b).steps > 0) continue;
        } else {
          BlockContext ctx;
          run_block(*b, ctx);
          if (ctx.executed > 0) {
            finish(ctx);
            continue;
          }
        }
      }
    }
    stepper_.step();
    ++stats_.stepped;
  } while (A::icount(cpu_) > 0);
}

void Engine::run_cache_timing() {
  auto &s = A::s(cpu_);
  stepper_.begin_cache();
  for (;;) {
    if (blocks_on_ && !s.delay && A::slot_update(cpu_) == kSlotNone && !A::trace(cpu_)) {
      if (Block *b = block_at(s.pc); b && b->code) {
        if (runner_) {
          const BlockRunner::Result r = runner_->run(*this, *b);
          if (r.slice_end) return;
          if (r.steps > 0) continue;
        } else {
          BlockContext ctx;
          run_block(*b, ctx);
          if (ctx.executed > 0) {
            if (finish(ctx)) return;
            continue;
          }
        }
      }
    }
    ++stats_.stepped;
    if (stepper_.step_cache()) return;
  }
}

}  // namespace ibara::recomp
