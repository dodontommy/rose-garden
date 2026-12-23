// license:BSD-3-Clause
// copyright-holders:David Haywood, R. Belmont
// What MAME 0.289's SH-3 recompiler makes of each opcode, for the CPU's cache timing: the table runner/sh3.cpp keeps
// for run_until_cache (DrcKind, DrcOp, drc_op there; from MAME's sh_fe.cpp, sh4fe.cpp, sh.cpp and sh4.cpp). The
// recompiler needs it too, and sh3.cpp keeps it private, so it is repeated here entry for entry. ibara-recomp-check
// plays every scenario with the recompiler's copy of the cache-timing loop beside the machine's own and compares the
// CPU at the end of every frame, so a difference between the two tables shows there.
#pragma once
#include <cstdint>

namespace ibara::recomp {

enum DrcKind : uint8_t {
  kDrcPlain,        // nothing of its own: its cycles go on gathering
  kDrcAccess,       // taken off after it, and the CPU may stop
  kDrcCond,         // BT, BF: taken off when the branch is taken; lost when not
  kDrcDelayed,      // BRA, BSR, BRAF, BSRF, JMP, JSR, RTS: taken off after the delay slot
  kDrcCondDelayed,  // BT/S, BF/S: as BRA when taken; lost when not
  kDrcRte,          // RTE: an interrupt check and a jump after the delay slot
  kDrcLdcSr,        // LDC Rm,SR: an interrupt check and a jump
  kDrcLdcmSr,       // LDC.L @Rm+,SR: the same
  kDrcTrapa,        // TRAPA: a jump to the vector
  kDrcSleep,        // SLEEP
};

struct DrcOp {
  uint8_t cycles = 1;
  uint8_t kind = kDrcPlain;
  bool arg0 = false;        // the generated code stores the opcode in arg0 (a C function, or illegal)
  bool no_penalty = false;  // its memory accesses are a C function's: no access_penalty
  bool illegal = false;     // generate_opcode fails: the PC is stored, then cfunc_unimplemented
};

// The entry for every opcode (built once).
const DrcOp &drc_op(uint16_t opcode);

}  // namespace ibara::recomp
