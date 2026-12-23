// license:BSD-3-Clause
// copyright-holders:David Haywood, R. Belmont
// Repeated from runner/sh3.cpp's drc_op, itself adapted from MAME 0.289 src/devices/cpu/sh/sh_fe.cpp, sh4fe.cpp,
// sh.cpp and sh4.cpp (see drc_ops.h). Keep the two alike, case for case.
#include "drc_ops.h"

namespace ibara::recomp {
namespace {

DrcOp make(uint16_t op) {
  DrcOp d;
  const uint32_t lo8 = op & 0xff, lo6 = op & 0x3f, lo4 = op & 0x0f, mid = (op >> 8) & 0x0f;
  auto set = [&d](uint8_t cycles, uint8_t kind) {
    d.cycles = cycles;
    d.kind = kind;
    return d;
  };
  auto cfunc = [&d](bool memory) {
    d.arg0 = true;
    d.no_penalty = memory;
    return d;
  };
  auto illegal = [&d] {
    d.arg0 = true;
    d.illegal = true;
    return d;
  };
  switch (op >> 12) {
    case 0:
      switch (lo8) {
        case 0x52: case 0x62: case 0x43: case 0x63: case 0xe3: case 0x68: case 0xe8: case 0x4a: case 0xca:
        case 0x93: case 0xa3: case 0xb3: case 0x32: case 0x42: case 0x3a: case 0xba: case 0x5a: case 0xda:
        case 0x6a: case 0xea: case 0x7a: case 0xfa:
          return d;
        case 0x82: case 0x92: case 0xa2: case 0xb2: case 0xc2: case 0xd2: case 0xe2: case 0xf2:
        case 0x83:
        case 0x38: case 0xb8: case 0x48: case 0xc8: case 0x58: case 0xd8:
          return cfunc(false);
        case 0xc3: return d;
        default: break;
      }
      switch (lo6) {
        case 0x03: return set(1, kDrcDelayed);
        case 0x04: case 0x05: case 0x06: case 0x14: case 0x15: case 0x16:
        case 0x24: case 0x25: case 0x26: case 0x34: case 0x35: case 0x36:
        case 0x0c: case 0x0d: case 0x0e: case 0x1c: case 0x1d: case 0x1e:
        case 0x2c: case 0x2d: case 0x2e: case 0x3c: case 0x3d: case 0x3e:
          return set(1, kDrcAccess);
        case 0x07: case 0x17: case 0x27: case 0x37: return set(2, kDrcPlain);
        case 0x0b: return set(2, kDrcDelayed);
        case 0x0f: case 0x1f: case 0x2f: case 0x3f: d.cycles = 3; return cfunc(true);
        case 0x1b: return set(3, kDrcSleep);
        case 0x23: return set(2, kDrcDelayed);
        case 0x2b: return set(4, kDrcRte);
        case 0x00: case 0x01: case 0x10: case 0x11: case 0x13: case 0x20: case 0x21: case 0x30: case 0x31:
        case 0x32: case 0x33: case 0x38: case 0x39: case 0x3a: case 0x3b:
          return illegal();
        default: return d;
      }
    case 1: return set(1, kDrcAccess);
    case 2:
      switch (lo4) {
        case 0: case 1: case 2: case 4: case 5: case 6: return set(1, kDrcAccess);
        case 3: return illegal();
        case 14: case 15: return set(2, kDrcPlain);
        default: return d;
      }
    case 3:
      switch (lo4) {
        case 4: case 11: case 15: return cfunc(false);
        case 5: case 13: return set(2, kDrcPlain);
        case 1: case 9: return illegal();
        default: return d;
      }
    case 4:
      switch (lo8) {
        case 0x42: case 0x46: case 0x4a: case 0x53: case 0x57: case 0x5e: case 0x63: case 0x67: case 0x6e:
        case 0x82: case 0x86: case 0x8a: case 0x92: case 0x96: case 0x9a: case 0xa2: case 0xa6: case 0xaa:
        case 0xc2: case 0xc6: case 0xca: case 0xd2: case 0xd6: case 0xda: case 0xe2: case 0xe6: case 0xea:
        case 0x3e: case 0x4e: case 0x5a:
          return d;
        case 0x32: case 0x33: case 0x37: case 0x43: case 0x47: case 0x52: case 0x56: case 0x62: case 0x66:
        case 0xf2: case 0xf6:
          return cfunc(true);
        case 0x6a: case 0xfa: return cfunc(false);
        default: break;
      }
      if (lo4 == 0x0c || lo4 == 0x0d) return cfunc(false);
      if ((lo8 & 0x8f) == 0x8e) return cfunc(false);
      if ((lo8 & 0x8f) == 0x83 || (lo8 & 0x8f) == 0x87) return cfunc(true);
      switch (lo6) {
        case 0x02: case 0x06: case 0x12: case 0x13: case 0x16: case 0x17: case 0x22: case 0x23: case 0x26:
        case 0x27:
          return set(1, kDrcAccess);
        case 0x03: return set(2, kDrcAccess);
        case 0x1b: return set(4, kDrcAccess);
        case 0x07: d.cycles = 3; d.kind = kDrcLdcmSr; return cfunc(true);
        case 0x0e: d.kind = kDrcLdcSr; return cfunc(false);
        case 0x0b: case 0x2b: return set(1, kDrcDelayed);
        case 0x0f: case 0x1f: case 0x2f: case 0x3f: d.cycles = 3; return cfunc(true);
        case 0x0c: case 0x0d: case 0x14: case 0x1c: case 0x1d: case 0x2c: case 0x2d: case 0x30: case 0x31:
        case 0x32: case 0x33: case 0x34: case 0x35: case 0x36: case 0x37: case 0x38: case 0x39: case 0x3a:
        case 0x3b: case 0x3c: case 0x3d: case 0x3e:
          return illegal();
        default: return d;
      }
    case 5: return set(1, kDrcAccess);
    case 6:
      switch (lo4) {
        case 0: case 1: case 2: case 4: case 5: case 6: return set(1, kDrcAccess);
        default: return d;
      }
    case 7: return d;
    case 8:
      switch (mid) {
        case 0: case 1: case 4: case 5: return set(1, kDrcAccess);
        case 8: return d;
        case 9: case 11: return set(3, kDrcCond);
        case 13: case 15: return set(2, kDrcCondDelayed);
        default: return illegal();
      }
    case 9: case 13:
      d.kind = kDrcAccess;
      d.no_penalty = true;
      return d;
    case 10: case 11: return set(2, kDrcDelayed);
    case 12:
      switch (mid) {
        case 0: case 1: case 2: case 4: case 5: case 6: return set(1, kDrcAccess);
        case 3: d.cycles = 8; d.kind = kDrcTrapa; return cfunc(false);
        default: return d;
      }
    default: return d;
  }
}

struct Table {
  DrcOp op[65536];
  Table() {
    for (uint32_t i = 0; i < 65536; ++i) op[i] = make(static_cast<uint16_t>(i));
  }
};

}  // namespace

const DrcOp &drc_op(uint16_t opcode) {
  static const Table table;
  return table.op[opcode];
}

}  // namespace ibara::recomp
