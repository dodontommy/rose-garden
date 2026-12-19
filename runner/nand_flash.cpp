// license:BSD-3-Clause
// copyright-holders:Raphael Nabet
// Adapted from MAME 0.289 src/devices/machine/nandflash.cpp (see nand_flash.h). The command, address and data
// handlers follow MAME's for the K9F1G08U0M's geometry; MAME's logerror-only branches keep their effect on the mode.
#include "nand_flash.h"

#include <algorithm>
#include <cstdio>
#include <stdexcept>

namespace ibara {

NandFlash::NandFlash(std::vector<uint8_t> &data) : data_(data), pagereg_(kPageTotalSize, 0) {
  if (data_.size() != size_t{kPageTotalSize} * kNumPages) throw std::invalid_argument("NAND image size");
  reset();
}

void NandFlash::keep_original(uint32_t page) {
  if (original_.count(page)) return;
  const auto at = data_.begin() + static_cast<std::ptrdiff_t>(size_t{page} * kPageTotalSize);
  original_.emplace(page, std::vector<uint8_t>(at, at + kPageTotalSize));
}

// device_reset
void NandFlash::reset() {
  mode_ = Mode::INIT;
  pointer_mode_ = Pointer::A;
  page_addr_ = 0;
  byte_addr_ = 0;
  accumulated_status_ = 0;
  mode_3065_ = false;
  status_ = 0xc0;
  std::fill(pagereg_.begin(), pagereg_.end(), uint8_t{0});
}

void NandFlash::command_w(uint8_t data) {
  switch (data) {
    case 0xff:  // Reset
      mode_ = Mode::INIT;
      pointer_mode_ = Pointer::A;
      status_ = static_cast<uint8_t>((status_ & 0x80) | 0x40);
      accumulated_status_ = 0;
      mode_3065_ = false;
      break;
    case 0x00:  // Read (1st cycle)
      mode_ = Mode::READ;
      pointer_mode_ = Pointer::A;
      addr_load_ptr_ = 0;
      break;
    case 0x01:  // upper half select: not on 2,048-byte pages
      mode_ = Mode::INIT;
      break;
    case 0x50:  // spare area select: not on pages over 512 bytes
      mode_ = Mode::INIT;
      break;
    case 0x80:  // Page Program (1st cycle)
      mode_ = Mode::PROGRAM;
      addr_load_ptr_ = 0;
      program_byte_count_ = 0;
      std::fill(pagereg_.begin(), pagereg_.end(), uint8_t{0xff});
      break;
    case 0x10:  // Page Program (2nd cycle)
    case 0x15:
      if (mode_ != Mode::PROGRAM && mode_ != Mode::RANDOM_DATA_INPUT) {
        mode_ = Mode::INIT;
      } else {
        status_ = static_cast<uint8_t>((status_ & 0x80) | accumulated_status_);
        if (page_addr_ < kNumPages) {
          keep_original(page_addr_);
          for (uint32_t i = 0; i < kPageTotalSize; i++) data_[page_addr_ * kPageTotalSize + i] &= pagereg_[i];
        } else {
          std::fprintf(stderr, "ibara-headless: NAND program of page %08X, past the chip\n", page_addr_);
        }
        status_ |= 0x40;
        accumulated_status_ = data == 0x15 ? static_cast<uint8_t>(status_ & 0x1f) : uint8_t{0};
        mode_ = Mode::INIT;
      }
      break;
    case 0x60:  // Block Erase (1st cycle)
      mode_ = Mode::ERASE;
      page_addr_ = 0;
      addr_load_ptr_ = 0;
      break;
    case 0xd0:  // Block Erase (2nd cycle)
      if (mode_ != Mode::ERASE) {
        mode_ = Mode::INIT;
      } else {
        status_ &= 0x80;
        const uint32_t first = page_addr_ & (~0u << kLog2PagesPerBlock);
        if (first < kNumPages) {
          for (uint32_t p = 0; p < (1u << kLog2PagesPerBlock); ++p) keep_original(first + p);
          auto begin = data_.begin() + static_cast<std::ptrdiff_t>(size_t{first} * kPageTotalSize);
          std::fill(begin, begin + (std::ptrdiff_t{1} << kLog2PagesPerBlock) * kPageTotalSize, uint8_t{0xff});
        } else {
          std::fprintf(stderr, "ibara-headless: NAND erase of page %08X, past the chip\n", page_addr_);
        }
        status_ |= 0x40;
        mode_ = Mode::INIT;
        if (pointer_mode_ == Pointer::B) pointer_mode_ = Pointer::A;
      }
      break;
    case 0x70:  // Read Status
      mode_ = Mode::READSTATUS;
      break;
    case 0x90:  // Read ID
      mode_ = Mode::READID;
      addr_load_ptr_ = 0;
      break;
    case 0x30:  // Read (2nd cycle)
      if (mode_ != Mode::READ)
        mode_ = Mode::INIT;
      else if (addr_load_ptr_ < kColAddressCycles + kRowAddressCycles)
        mode_ = Mode::INIT;
      break;
    case 0x65:
      if (mode_ != Mode::M30)
        mode_ = Mode::INIT;
      else
        mode_3065_ = true;
      break;
    case 0x05:  // Random Data Output (1st cycle)
      if (mode_ != Mode::READ && mode_ != Mode::RANDOM_DATA_OUTPUT) {
        mode_ = Mode::INIT;
      } else {
        mode_ = Mode::RANDOM_DATA_OUTPUT;
        addr_load_ptr_ = 0;
      }
      break;
    case 0xe0:  // Random Data Output (2nd cycle)
      if (mode_ != Mode::RANDOM_DATA_OUTPUT) mode_ = Mode::INIT;
      break;
    case 0x85:  // Random Data Input
      if (mode_ != Mode::PROGRAM && mode_ != Mode::RANDOM_DATA_INPUT) {
        mode_ = Mode::INIT;
      } else {
        mode_ = Mode::RANDOM_DATA_INPUT;
        addr_load_ptr_ = 0;
        program_byte_count_ = 0;
      }
      break;
    default:  // unsupported command
      mode_ = Mode::INIT;
      break;
  }
}

void NandFlash::address_w(uint8_t data) {
  switch (mode_) {
    case Mode::INIT:
    case Mode::READSTATUS:
    case Mode::M30:
      break;  // unexpected address port write
    case Mode::READ:
    case Mode::PROGRAM:
      if (addr_load_ptr_ == 0) page_addr_ = 0;
      // Two column address cycles: the 256-byte-page pointer modes do not apply.
      if (addr_load_ptr_ < kColAddressCycles) {
        byte_addr_ &= ~(0xffu << (addr_load_ptr_ * 8));
        byte_addr_ |= uint32_t{data} << (addr_load_ptr_ * 8);
      } else if (addr_load_ptr_ < kColAddressCycles + kRowAddressCycles) {
        page_addr_ &= ~(0xffu << ((addr_load_ptr_ - kColAddressCycles) * 8));
        page_addr_ |= uint32_t{data} << ((addr_load_ptr_ - kColAddressCycles) * 8);
      }
      addr_load_ptr_++;
      break;
    case Mode::ERASE:
      if (addr_load_ptr_ < kRowAddressCycles) {
        page_addr_ &= ~(0xffu << (addr_load_ptr_ * 8));
        page_addr_ |= uint32_t{data} << (addr_load_ptr_ * 8);
      }
      addr_load_ptr_++;
      break;
    case Mode::RANDOM_DATA_INPUT:
    case Mode::RANDOM_DATA_OUTPUT:
      if (addr_load_ptr_ < kColAddressCycles) {
        byte_addr_ &= ~(0xffu << (addr_load_ptr_ * 8));
        byte_addr_ |= uint32_t{data} << (addr_load_ptr_ * 8);
      }
      addr_load_ptr_++;
      break;
    case Mode::READID:
      if (addr_load_ptr_ == 0) byte_addr_ = data;
      addr_load_ptr_++;
      break;
  }
}

uint8_t NandFlash::data_r() {
  uint8_t reply = 0;
  switch (mode_) {
    case Mode::INIT:
    case Mode::M30:
    case Mode::PROGRAM:
    case Mode::RANDOM_DATA_INPUT:
    case Mode::ERASE:
      break;  // unexpected data port read
    case Mode::READ:
    case Mode::RANDOM_DATA_OUTPUT:
      if (!mode_3065_) {
        if (byte_addr_ < kPageTotalSize)
          reply = page_addr_ < kNumPages ? data_[page_addr_ * kPageTotalSize + byte_addr_] : uint8_t{0xff};
        else
          reply = 0xff;
      } else {
        reply = 0xff;  // no unique-ID data on this chip (m_data_uid_ptr is null)
      }
      byte_addr_++;
      break;  // no sequential row read on the K9F1G08U0M
    case Mode::READSTATUS:
      reply = static_cast<uint8_t>(status_ & 0xc1);
      break;
    case Mode::READID:
      reply = byte_addr_ < kIdLen ? kId[byte_addr_] : uint8_t{0};
      byte_addr_++;
      break;
  }
  return reply;
}

void NandFlash::data_w(uint8_t data) {
  switch (mode_) {
    case Mode::PROGRAM:
    case Mode::RANDOM_DATA_INPUT:
      if (program_byte_count_++ < kPageTotalSize) {
        if (byte_addr_ < kPageTotalSize) {
          pagereg_[byte_addr_] = data;
        } else {
          std::fprintf(stderr, "ibara-headless: NAND page register write at %08X, past the page\n", byte_addr_);
        }
      }
      byte_addr_++;
      if (byte_addr_ == kPageTotalSize) byte_addr_ = pointer_mode_ != Pointer::C ? 0 : kPageDataSize;
      break;
    default:
      break;  // unexpected data port write
  }
}

}  // namespace ibara
