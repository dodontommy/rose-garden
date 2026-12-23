// Where the cache model (runner/sh7709s_cache.h) keeps what its commonest case reads, so the machine code can take
// that case itself: a cacheable access to the line used last in the first way holding its tag costs nothing and
// changes nothing but a write's dirty bit (Sh7709sCache::access_penalty), and the tick before an instruction of groups
// 0, 4 and 15 only counts down the write-back or precharge in progress (update_icache_tick).
//
// The model's fields are private and the recompiler does not change that file. The offsets below are what the class
// as declared is laid out as (standard layout, its members in declaration order); check() proves them when the
// engine starts, against the class's own save() (which writes every field in that order, byte for byte) and its
// public calls. When the check fails the machine code calls the model for every access instead.
#pragma once
#include <cstddef>
#include <cstdint>

namespace ibara::recomp {

struct CacheLayout {
  // Entry cache_[256][4], 8 bytes each: tag (uint32_t) at 0, lru (uint8_t) at 4, dirty (uint8_t) at 5.
  static constexpr size_t kEntrySize = 8, kWays = 4, kBlocks = 256, kTag = 0, kLru = 4, kDirty = 5;
  static constexpr size_t kWbActive = 8200;   // wb_active_cycles_ (unsigned)
  static constexpr size_t kPrecharge = 8208;  // precharge_remaining_cycles_ (unsigned)
  static constexpr size_t kSize = 8220;
  // Whether the model is laid out as above (computed once).
  static bool check();
};

}  // namespace ibara::recomp
