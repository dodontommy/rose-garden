// license:BSD-3-Clause
// copyright-holders:Jesus Ramos
// Adapted from MAME 0.289 src/devices/cpu/sh/sh7709s.cpp (see sh7709s_cache.h). The functions keep MAME's names and
// arithmetic; MAME's `m_` members are the `_`-suffixed ones here.
#include "sh7709s_cache.h"

#include "state.h"

namespace ibara {
namespace {

constexpr uint32_t SH34_AM = 0x1fffffff;

bool is_cacheable(uint32_t address) {
  // 0x00000000 - 0x80000000 2GB cacheable virtual space
  // 0x80000000 - 0xA0000000 0.5GB fixed physical cacheable space
  // 0xC0000000 - 0xE0000000 0.5GB virtual cacheable space
  const uint8_t region = static_cast<uint8_t>(address >> 29);
  return region != 0x5 && region != 0x7;
}

uint32_t get_area(uint32_t address) {
  // Mask to 29 bit physical space
  return (address & SH34_AM) >> 26;
}

// Hardcoded for cv1k, assumes 3 mapped to SDRAM
bool is_sdram_region(uint32_t address) { return get_area(address) == 3; }

// Assumes only sdram can burst read/write
bool can_use_burst(uint32_t address) { return is_sdram_region(address); }

constexpr unsigned SDRAM_PAGE_SIZE = 1024;  // Hardcoded for cv1k

// CPU cycles
constexpr unsigned CACHE_MISS_STALL = 1;  // Miss detection in 1 cycle, the rest happens in the background
// Bus cycles
constexpr unsigned BUS_ACCESS_PENALTY = 3;
constexpr unsigned BURST_READ_WORD_PENALTY = 3;
constexpr unsigned BURST_WRITE_WORD_PENALTY = 4;

}  // namespace

void Sh7709sCache::reset() {
  for (auto &block : cache_)
    for (Entry &e : block) e = Entry{};
  wb_address_ = 0;
  last_area_accessed_ = 0;
  wb_active_cycles_ = 0;
  last_sdram_page_ = 0;
  precharge_remaining_cycles_ = 0;
}

// Returns true on cache hit, false if there was a miss, and updates the cache state to reflect the access.
bool Sh7709sCache::cache_access(uint32_t address, bool write) {
  if (!is_cacheable(address)) return false;

  // Programs should ensure that 2 pointers cannot alias to the same physical address as the cache discards the top
  // 3 region bits
  address &= SH34_AM;

  const uint32_t cache_address = address / kLineSize;
  const uint32_t cache_block = cache_address % kBlocks;

  for (uint32_t i = 0; i < kWays; i++) {
    Entry *entry = &cache_[cache_block][i];
    if (entry->tag == cache_address) {
      if (write) entry->dirty = 1;
      // If the entry is already the latest in the LRU no need to update anything else
      if (entry->lru != kWays - 1) {
        for (uint32_t j = 0; j < kWays; j++) {
          Entry *update_entry = &cache_[cache_block][j];
          if (update_entry->lru > entry->lru) update_entry->lru--;
        }
        entry->lru = kWays - 1;
      }
      return true;
    }
  }

  // We didn't find the entry in the cache so it's time to evict a cache line
  for (uint32_t i = 0; i < kWays; i++) {
    Entry *entry = &cache_[cache_block][i];
    if (entry->lru == 0) {
      if (entry->dirty) wb_address_ = entry->tag * kLineSize;
      entry->tag = cache_address;
      entry->lru = kWays - 1;
      entry->dirty = write;
      for (uint32_t j = 0; j < kWays; j++) {
        Entry *update_entry = &cache_[cache_block][j];
        if (i != j && update_entry->lru != 0) update_entry->lru--;
      }
      break;
    }
  }

  return false;
}

uint32_t Sh7709sCache::wcr1_timing(uint32_t address) const {
  const uint32_t area = get_area(address);

  if (area > 6 || area == 1) return 0;

  const unsigned area_val = (bsc_.wcr1 >> (area * 2)) & 0x3;

  if (area_val == 0) return 1;

  return area_val;
}

uint32_t Sh7709sCache::wcr2_timing(uint32_t address) const {
  const uint32_t area = get_area(address);
  uint16_t wcr2 = bsc_.wcr2;
  const bool burst_capable = can_use_burst(address);

  if (area > 6 || area == 1) return 0;

  unsigned area_val = 0;

  if (area == 0) {
    area_val = wcr2 & 0x7;
  } else if (area == 2 || area == 3) {  // These areas have their own timings
    wcr2 = static_cast<uint16_t>(wcr2 >> 3);
    if (area == 3) wcr2 = static_cast<uint16_t>(wcr2 >> 2);
    area_val = wcr2 & 0x3;
    if (area_val == 0) return 1;
    return area_val;
  } else {
    wcr2 = static_cast<uint16_t>(wcr2 >> (7 + ((area - 4) * 3)));
    area_val = wcr2 & 0x7;
  }

  if (burst_capable) {
    switch (area_val) {
      case 0: return 2;
      case 1: return 2;
      case 2: return 3;
      case 3: return 4;
      case 4: return 4;
      case 5: return 6;
      case 6: return 8;
      case 7: return 10;
    }
  } else {
    switch (area_val) {
      case 0: return 0;
      case 1: return 1;
      case 2: return 2;
      case 3: return 3;
      case 4: return 4;
      case 5: return 6;
      case 6: return 8;
      case 7: return 10;
    }
  }

  return 2;  // Unreachable
}

uint32_t Sh7709sCache::mcr_tpc() const { return ((bsc_.mcr >> 14) & 0x3) + 1; }
uint32_t Sh7709sCache::mcr_rcd() const { return ((bsc_.mcr >> 12) & 0x3) + 1; }
uint32_t Sh7709sCache::mcr_trwl() const { return ((bsc_.mcr >> 10) & 0x3) + 1; }

uint32_t Sh7709sCache::cache_line_fetch_count(uint32_t address) const {
  const uint32_t area = get_area(address);

  // Hardcoded for area 0 for cv1k code rom, 16 bit bus size
  if (area == 0) return 8;

  // Not encoded in bcr2
  if (area == 1) return 0;

  const uint32_t bcr2_val = (bsc_.bcr2 >> (area * 2)) & 0x3;

  return kLineSize >> bcr2_val;
}

// cpu->bus cycle conversion hardcoded to 2x as cv1k sh3 runs the bus at 50mhz
unsigned Sh7709sCache::access_penalty(uint32_t address, bool write) {
  const uint32_t area = get_area(address);
  const bool is_in_cache = cache_access(address, write);

  if (is_in_cache) return 0;

  // Penalty calculations for SDRAM access
  unsigned bus_penalty = BUS_ACCESS_PENALTY + BURST_READ_WORD_PENALTY + mcr_rcd() + wcr2_timing(address);
  unsigned cpu_penalty = is_cacheable(address) ? CACHE_MISS_STALL : 0;
  const unsigned page_read = address / SDRAM_PAGE_SIZE;

  // Penalty calculations for non-sdram access
  if (!is_sdram_region(address)) {
    // If it's not cacheable we're going to just do the single access
    if (!is_cacheable(address))
      bus_penalty = BUS_ACCESS_PENALTY + wcr2_timing(address);
    else  // Cacheable access, fetch the whole cache line
      bus_penalty = (BUS_ACCESS_PENALTY + wcr2_timing(address)) * cache_line_fetch_count(address);
  } else if (!is_cacheable(address)) {  // non-cacheable sdram access
    if (!write)
      bus_penalty = BUS_ACCESS_PENALTY + mcr_rcd() + wcr2_timing(address);
    else
      bus_penalty = BUS_ACCESS_PENALTY + mcr_rcd() + mcr_trwl();
  }

  if (area != last_area_accessed_) bus_penalty += wcr1_timing(address);

  last_area_accessed_ = static_cast<uint8_t>(area);

  // CPU is in auto precharge mode, since we hit a bank conflict and the last precharge isn't done we stall
  if (is_sdram_region(address) && page_read == last_sdram_page_ && precharge_remaining_cycles_ > 0)
    cpu_penalty += precharge_remaining_cycles_;

  precharge_remaining_cycles_ = 0;

  // We hit another bus operation before a writeback eviction finished, stall until that's done
  // We already account for the precharge bank conflict above
  if (wb_active_cycles_ > 0) {
    cpu_penalty += wb_active_cycles_;
    wb_active_cycles_ = 0;
  }

  if (is_sdram_region(address)) last_sdram_page_ = page_read;

  // We had a dirty writeback eviction, total up the background cost penalty we'll pay on subsequent cycles
  if (wb_address_ != 0) {
    if (is_sdram_region(address)) {
      const unsigned page_write = wb_address_ / SDRAM_PAGE_SIZE;
      // Bank collision in auto precharge mode, we have to wait for precharge to finish before starting
      if (page_read == page_write) wb_active_cycles_ += mcr_tpc() * 2;
      wb_active_cycles_ +=
          (BUS_ACCESS_PENALTY + wcr1_timing(address) + BURST_WRITE_WORD_PENALTY + mcr_rcd() + mcr_trwl()) * 2;
      last_sdram_page_ = page_write;
    } else {
      wb_active_cycles_ += wcr1_timing(address) * 2;
      wb_active_cycles_ += ((BUS_ACCESS_PENALTY + wcr2_timing(address)) * cache_line_fetch_count(address)) * 2;
    }

    wb_address_ = 0;
  } else if (is_sdram_region(address)) {
    // Account for the read close after burst read if we hit the same bank, writebacks include the cost in the
    // background cycles if there is a conflict
    precharge_remaining_cycles_ = mcr_tpc() * 2;
  }

  return cpu_penalty + (bus_penalty * 2);
}

void Sh7709sCache::update_icache_tick() {
  if (wb_active_cycles_ > 0) {
    wb_active_cycles_--;
    // If we had an active wb complete set the remaining precharge cycles in case of bank conflict
    if (wb_active_cycles_ == 0) precharge_remaining_cycles_ = mcr_tpc() * 2;
  } else if (precharge_remaining_cycles_ > 0) {
    precharge_remaining_cycles_--;
  }
}

void Sh7709sCache::invalidate() {
  // We're going to invalidate the whole cache but we don't really handle throwing out any dirty data; this just
  // assumes that the game is correct in flushing all the data it needs or doesn't rely on throwing out some data.
  for (auto &block : cache_)
    for (Entry &e : block) e = Entry{};
}

uint32_t Sh7709sCache::address_array_read(uint32_t offset) const {
  const uint32_t cache_entry_index = offset / 4;
  const unsigned entry_block = cache_entry_index % kBlocks;
  const unsigned way = cache_entry_index / kBlocks;
  // GUESS: MAME indexes m_cache[block][way] with no bound on the way, so an index past the 16 KB array reads past
  // the cache in MAME (undefined behaviour); here it reads as an empty entry. The game was not seen to read the array.
  if (way >= kWays) return 0;
  const Entry &entry = cache_[entry_block][way];
  const uint32_t v = entry.tag != 0;
  const uint32_t u = entry.dirty;
  return (entry.tag << 10) | (u << 1) | v;
}

unsigned Sh7709sCache::address_array_write(uint32_t offset, uint32_t data) {
  // Only handle U bit writes to flush the entry
  const uint32_t cache_entry_index = offset / 4;
  // cv1k doesn't even bother to read the entry values, it just writes 0 to every entry to flush them
  const bool is_flush = (data & 0x2) == 0;
  if (!is_flush) return 0;
  const unsigned entry_block = cache_entry_index % kBlocks;
  const unsigned way = cache_entry_index / kBlocks;
  // GUESS: as in address_array_read, a way past the 16 KB array (undefined behaviour in MAME) does nothing.
  if (way >= kWays) return 0;
  Entry &entry = cache_[entry_block][way];
  if (!entry.dirty) return 0;
  const uint32_t wb_address = entry.tag * kLineSize;
  entry.dirty = 0;
  // Followup access is likely to area swap as well so those will also need to pay the wait state cost in wcr1 on the
  // instruction fetch
  last_area_accessed_ = static_cast<uint8_t>(get_area(wb_address));
  // Always add wcr1 timing here, accesses to the cache address mappings have to be done via instruction from an
  // uncached region
  return (BUS_ACCESS_PENALTY + BURST_WRITE_WORD_PENALTY + wcr1_timing(wb_address) + mcr_rcd() + mcr_trwl()) * 2;
}

void Sh7709sCache::save(StateWriter &w) const {
  w.pod(cache_);
  w.pod(wb_address_);
  w.pod(last_area_accessed_);
  w.pod(wb_active_cycles_);
  w.pod(last_sdram_page_);
  w.pod(precharge_remaining_cycles_);
  w.pod(bsc_);
}

void Sh7709sCache::load(StateReader &r) {
  r.pod(cache_);
  r.pod(wb_address_);
  r.pod(last_area_accessed_);
  r.pod(wb_active_cycles_);
  r.pod(last_sdram_page_);
  r.pod(precharge_remaining_cycles_);
  r.pod(bsc_);
}

}  // namespace ibara
