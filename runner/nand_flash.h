// license:BSD-3-Clause
// copyright-holders:Raphael Nabet
// The CV1000's NAND flash (u2), a Samsung K9F1G08U0M, as MAME 0.289 models it. Adapted from MAME's
// src/devices/machine/nandflash.cpp and nandflash.h (nand_device and samsung_k9f1g08u0m_device).
//
// 65,536 pages of 2,048 + 64 bytes, 64 pages a block, two column and two row address cycles. Its contents are NVRAM
// in MAME; fresh NVRAM is the u2 ROM region (nvram_default), which the runner uses in place, so programs and
// erases change the loaded ROM image in memory only. MAME's model is never busy: every operation completes at once.
#pragma once
#include <cstdint>
#include <map>
#include <vector>

namespace ibara {

class StateWriter;
class StateReader;

class NandFlash {
 public:
  // `data` is u2, 2,112 x 65,536 bytes, which the chip reads and writes from now on.
  explicit NandFlash(std::vector<uint8_t> &data);

  void reset();
  bool is_busy() const { return (status_ & 0x40) == 0; }
  uint8_t data_r();
  void command_w(uint8_t data);
  void address_w(uint8_t data);
  void data_w(uint8_t data);

  // Save states (state.h, machine_state.cpp). The chip's 132 MB are not written whole: the chip keeps what each
  // page held before it was first programmed or erased, and a state holds only those pages as they are now. Loading
  // one puts every other page the chip has changed back as it was.
  void save(StateWriter &w) const;
  void load(StateReader &r);

 private:
  // Keeps page `page`'s bytes as they are, the first time it is about to change.
  void keep_original(uint32_t page);
  std::map<uint32_t, std::vector<uint8_t>> original_;  // page -> its bytes before the first change

  enum class Mode : uint8_t {
    INIT, READ, PROGRAM, ERASE, READSTATUS, READID, M30, RANDOM_DATA_INPUT, RANDOM_DATA_OUTPUT
  };
  enum class Pointer : uint8_t { A, B, C };

  static constexpr uint32_t kPageDataSize = 2048;
  static constexpr uint32_t kPageTotalSize = 2048 + 64;
  static constexpr int kLog2PagesPerBlock = 6;
  static constexpr uint32_t kNumPages = 64 * 1024;
  static constexpr uint32_t kColAddressCycles = 2;
  static constexpr uint32_t kRowAddressCycles = 2;
  static constexpr uint32_t kIdLen = 4;
  static constexpr uint8_t kId[4] = {0xec, 0xf1, 0x00, 0x15};

  std::vector<uint8_t> &data_;
  std::vector<uint8_t> pagereg_;
  Mode mode_ = Mode::INIT;
  Pointer pointer_mode_ = Pointer::A;
  uint32_t page_addr_ = 0, byte_addr_ = 0, addr_load_ptr_ = 0;
  uint8_t status_ = 0xc0, accumulated_status_ = 0;
  bool mode_3065_ = false;
  uint32_t program_byte_count_ = 0;
};

}  // namespace ibara
