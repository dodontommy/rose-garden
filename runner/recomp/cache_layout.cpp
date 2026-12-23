#include "cache_layout.h"

#include <cstring>
#include <memory>
#include <type_traits>
#include <vector>

#include "sh7709s_cache.h"
#include "state.h"

namespace ibara::recomp {
namespace {

bool check_once() {
  static_assert(std::is_trivially_copyable_v<Sh7709sCache>);
  if (sizeof(Sh7709sCache) != CacheLayout::kSize) return false;
  constexpr size_t kLines = CacheLayout::kBlocks * CacheLayout::kWays;
  constexpr size_t kArray = kLines * CacheLayout::kEntrySize;
  auto c = std::make_unique<Sh7709sCache>();
  auto *bytes = reinterpret_cast<uint8_t *>(c.get());

  // Every field where it should be: a distinct byte everywhere, then save() must give the fields' bytes in order
  // (the array; wb_address_ 4; last_area_accessed_ 1; wb_active_cycles_ 4; last_sdram_page_ 4;
  // precharge_remaining_cycles_ 4; bsc_ 8).
  for (size_t i = 0; i < CacheLayout::kSize; ++i) bytes[i] = static_cast<uint8_t>(i * 131 + 7);
  std::vector<uint8_t> saved;
  StateWriter w(saved);
  c->save(w);
  struct Piece {
    size_t object, stream, size;
  };
  const Piece pieces[] = {{0, 0, kArray},
                          {kArray, kArray, 4},
                          {kArray + 4, kArray + 4, 1},
                          {CacheLayout::kWbActive, kArray + 5, 4},
                          {CacheLayout::kWbActive + 4, kArray + 9, 4},
                          {CacheLayout::kPrecharge, kArray + 13, 4},
                          {CacheLayout::kPrecharge + 4, kArray + 17, 8}};
  if (saved.size() != kArray + 25) return false;
  for (const Piece &p : pieces)
    if (std::memcmp(bytes + p.object, saved.data() + p.stream, p.size) != 0) return false;

  // An entry's tag and dirty bit, through the address array (tag << 10 | dirty << 1 | valid).
  c->reset();
  auto entry = [&](size_t block, size_t way) { return bytes + (block * CacheLayout::kWays + way) * 8; };
  const uint32_t tag = 0x1234;
  std::memcpy(entry(5, 2) + CacheLayout::kTag, &tag, 4);
  entry(5, 2)[CacheLayout::kDirty] = 1;
  if (c->address_array_read(static_cast<uint32_t>((2 * CacheLayout::kBlocks + 5) * 4)) != ((tag << 10) | 3))
    return false;

  // The LRU byte: a hit on a line not used last makes it the one used last (3); a hit on the line used last costs
  // nothing, and a write there sets its dirty bit.
  c->reset();
  const uint32_t address = 0x0C001230;  // cacheable, line 0x00C0123, block 0x23
  const uint32_t line = (address & 0x1fffffff) / 16, block = line % CacheLayout::kBlocks;
  for (uint32_t way = 0; way < CacheLayout::kWays; ++way) {
    const uint32_t t = way == 0 ? line : line + 0x1000 * (way + 1);
    std::memcpy(entry(block, way) + CacheLayout::kTag, &t, 4);
    static const uint8_t kOrder[4] = {2, 0, 3, 1};
    entry(block, way)[CacheLayout::kLru] = kOrder[way];
  }
  if (c->access_penalty(address, false) != 0 || entry(block, 0)[CacheLayout::kLru] != 3) return false;
  if (c->access_penalty(address, true) != 0 || entry(block, 0)[CacheLayout::kDirty] != 1) return false;

  // The tick: with a precharge in progress and no write-back, it counts the precharge down.
  c->reset();
  const uint32_t two = 2;
  std::memcpy(bytes + CacheLayout::kPrecharge, &two, 4);
  c->update_icache_tick();
  uint32_t left = 0;
  std::memcpy(&left, bytes + CacheLayout::kPrecharge, 4);
  return left == 1;
}

}  // namespace

bool CacheLayout::check() {
  static const bool ok = check_once();
  return ok;
}

}  // namespace ibara::recomp
