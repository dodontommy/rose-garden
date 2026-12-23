// license:BSD-3-Clause
// copyright-holders:Jesus Ramos
// The SH7709S's cache and memory timing, as MAME 0.289's recompiler charges it. Adapted from MAME's
// src/devices/cpu/sh/sh7709s.cpp and sh7709s.h ("SH 7709S experimental cache/memory timing", hardcoded in places for
// the CV1000): a 16 KB, 4-way, 16-byte-line cache shared by instructions and data, with LRU replacement and
// write-back, and the bus and SDRAM cycles a miss, an uncached access, a dirty line's write-back and an SDRAM
// precharge cost, read from the bus state controller's registers.
//
// MAME calls it only from the recompiler's generated code (docs/notes/findings.md, "The CPU's cache timing"); the
// runner's CPU calls it in its cache-timing mode (sh3.h, Sh3::set_cache_timing). The cycle counts it returns are CPU
// cycles to take off the CPU's icount.
#pragma once
#include <cstdint>

namespace ibara {

class StateWriter;
class StateReader;

class Sh7709sCache {
 public:
  // The bus state controller's registers the timing reads, at MAME's reset values (sh3_base_device::device_start).
  struct Bsc {
    uint16_t bcr2 = 0x3ff0, wcr1 = 0x3ff3, wcr2 = 0xffff, mcr = 0;
  };

  // sh7709s_device::device_reset: an empty cache, no write-back or precharge in progress.
  void reset();
  void set_bsc(const Bsc &bsc) { bsc_ = bsc; }

  // sh7709s_device::access_penalty: the cycles an access to `address` (the CPU's virtual address) costs, and the
  // cache updated as the access leaves it. The commonest case is taken here: a cacheable address whose line the
  // cache holds, in the first way that has its tag, as the line used last (cache_access changes nothing then but the
  // dirty bit of a write, and the access costs nothing).
  unsigned access_penalty(uint32_t address, bool write) {
    if (is_cacheable(address)) {
      const uint32_t cache_address = (address & 0x1fffffff) / kLineSize;
      Entry *block = cache_[cache_address % kBlocks];
      for (uint32_t i = 0; i < kWays; i++) {
        if (block[i].tag != cache_address) continue;
        if (block[i].lru != kWays - 1) break;
        if (write) block[i].dirty = 1;
        return 0;
      }
    }
    return access_penalty_full(address, write);
  }
  // The first half of sh7709s_device::drc_update_icache: the write-back or precharge in progress moves on a cycle.
  void update_icache_tick() {
    if (wb_active_cycles_ > 0) {
      wb_active_cycles_--;
      // If we had an active wb complete set the remaining precharge cycles in case of bank conflict
      if (wb_active_cycles_ == 0) precharge_remaining_cycles_ = mcr_tpc() * 2;
    } else if (precharge_remaining_cycles_ > 0) {
      precharge_remaining_cycles_--;
    }
  }
  // ccr_w with the CF bit: every line forgotten, dirty or not.
  void invalidate();
  // The memory-mapped address array (0xF0000000-0xF0FFFFFF, cache_7709s_map), with MAME's handler offset: the 32-bit
  // word index from 0xF0000000. A write returns the cycles it costs (flushing a dirty line).
  uint32_t address_array_read(uint32_t offset) const;
  unsigned address_array_write(uint32_t offset, uint32_t data);

  void save(StateWriter &w) const;
  void load(StateReader &r);

 private:
  static constexpr uint32_t kCacheSize = 16384;
  static constexpr uint32_t kLineSize = 16;
  static constexpr uint32_t kEntryCount = kCacheSize / kLineSize;
  static constexpr uint32_t kWays = 4;
  static constexpr uint32_t kBlocks = kEntryCount / kWays;

  // sh7709s_cache_entry: U bit tracked in the dirty field, V bit untracked.
  struct Entry {
    uint32_t tag;   // address tag for the entry
    uint8_t lru;    // LRU value [0, kWays)
    uint8_t dirty;  // dirty bit for write eviction
  };

  static bool is_cacheable(uint32_t address) {
    // 0x00000000 - 0x80000000 2GB cacheable virtual space
    // 0x80000000 - 0xA0000000 0.5GB fixed physical cacheable space
    // 0xC0000000 - 0xE0000000 0.5GB virtual cacheable space
    const uint8_t region = static_cast<uint8_t>(address >> 29);
    return region != 0x5 && region != 0x7;
  }
  unsigned access_penalty_full(uint32_t address, bool write);
  bool cache_access(uint32_t address, bool write);
  uint32_t wcr1_timing(uint32_t address) const;
  uint32_t wcr2_timing(uint32_t address) const;
  uint32_t mcr_tpc() const { return ((bsc_.mcr >> 14) & 0x3) + 1; }
  uint32_t mcr_rcd() const;
  uint32_t mcr_trwl() const;
  uint32_t cache_line_fetch_count(uint32_t address) const;

  Entry cache_[kBlocks][kWays] = {};
  uint32_t wb_address_ = 0;          // write-back buffer address if there is a dirty line to evict
  uint8_t last_area_accessed_ = 0;   // last memory area accessed, for WCR1 timing
  unsigned wb_active_cycles_ = 0;    // background cycles of a write-back and precharge waits on the same bank
  unsigned last_sdram_page_ = 0;     // last SDRAM page accessed, for the precharge (tpc) cost
  unsigned precharge_remaining_cycles_ = 0;
  Bsc bsc_;
};

}  // namespace ibara
