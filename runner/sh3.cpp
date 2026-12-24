// license:BSD-3-Clause
// copyright-holders:David Haywood, R. Belmont
// Adapted from MAME 0.289 src/devices/cpu/sh/sh.cpp, sh4.cpp and sh4comn.cpp (see sh3.h). The instruction bodies
// and their cycle charges follow MAME's interpreter line for line; MAME's `m_sh2_state->` is `s_.` here.
#include "sh3.h"

#include <cstdio>
#include <iterator>

#if defined(_MSC_VER)
#define IBARA_INLINE __forceinline
#define IBARA_INLINE_SHARED __forceinline
#else
#define IBARA_INLINE inline __attribute__((always_inline))
// Inlined here, and kept as a function too for runner/recomp/, which calls it (GCC and Clang drop it otherwise).
#define IBARA_INLINE_SHARED inline __attribute__((always_inline, used))
#endif

namespace ibara {
namespace {

// Bits in SR (MAME sh.h, sh4comn.h).
constexpr uint32_t SH_T = 0x00000001;
constexpr uint32_t SH_S = 0x00000002;
constexpr uint32_t SH_I = 0x000000f0;
constexpr uint32_t SH_Q = 0x00000100;
constexpr uint32_t SH_M = 0x00000200;
constexpr uint32_t FD = 0x00008000;
constexpr uint32_t BL = 0x10000000;
constexpr uint32_t sRB = 0x20000000;
constexpr uint32_t MD = 0x40000000;
constexpr uint32_t SH34_FLAGS = MD | sRB | BL | FD | SH_M | SH_Q | SH_I | SH_S | SH_T;
constexpr uint32_t SH34_AM = 0x1fffffff;

constexpr uint32_t REG_N(uint16_t opcode) { return (opcode >> 8) & 15; }
constexpr uint32_t REG_M(uint16_t opcode) { return (opcode >> 4) & 15; }

constexpr uint32_t sext8(uint32_t v) { return static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(v))); }
constexpr uint32_t sext12(uint32_t v) { return (v & 0x800) ? (v | 0xfffff000u) : (v & 0xfff); }
constexpr uint32_t sext16(uint32_t v) {
  return static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(v)));
}
constexpr uint32_t bit31(uint32_t v) { return v >> 31; }

// sh4comn.h: the priority word of an exception. Higher compares first; bits 8-15 are the interrupt level.
constexpr uint32_t EXPPRI(uint32_t pl, uint32_t po, uint32_t p, uint32_t n) {
  return ((4 - pl) << 24) | ((15 - po) << 16) | (p << 8) | (255 - n);
}
constexpr uint32_t INTPRI(uint32_t p, uint32_t n) { return EXPPRI(4, 2, p, n); }

// sh4comn.cpp exception_priority_default, up to the NMI.
constexpr uint32_t kExceptionPriorityDefault[] = {
    EXPPRI(1, 1, 0, 0),  EXPPRI(1, 2, 0, 1),  EXPPRI(1, 1, 0, 2),  EXPPRI(1, 3, 0, 3),  EXPPRI(1, 4, 0, 4),
    EXPPRI(2, 0, 0, 5),  EXPPRI(2, 1, 0, 6),  EXPPRI(2, 2, 0, 7),  EXPPRI(2, 3, 0, 8),  EXPPRI(2, 4, 0, 9),
    EXPPRI(2, 4, 0, 10), EXPPRI(2, 4, 0, 11), EXPPRI(2, 4, 0, 12), EXPPRI(2, 5, 0, 13), EXPPRI(2, 5, 0, 14),
    EXPPRI(2, 6, 0, 15), EXPPRI(2, 6, 0, 16), EXPPRI(2, 7, 0, 17), EXPPRI(2, 7, 0, 18), EXPPRI(2, 8, 0, 19),
    EXPPRI(2, 9, 0, 20), EXPPRI(2, 4, 0, 21), EXPPRI(2, 10, 0, 22), EXPPRI(3, 0, 16, Sh3::kIntcNmi),
};
static_assert(std::size(kExceptionPriorityDefault) == Sh3::kIntcNmi + 1);

// sh4comn.cpp exception_codes (EXPEVT) and sh3_intevt2_exception_codes (INTEVT2) for the sources the runner can
// request: IRL0-IRL3, DMTE0-DMTE3 and TUNI0-TUNI2. -1 where MAME stops with a fatal error.
int expevt_code(int e) {
  if (e >= Sh3::kIntcIrl0 && e <= Sh3::kIntcIrl0 + 3) {
    constexpr int codes[] = {0x240, 0x2a0, 0x300, 0x360};
    return codes[e - Sh3::kIntcIrl0];
  }
  if (e >= Sh3::kIntcDmte0 && e <= Sh3::kIntcDmte0 + 3) return 0x640 + 0x20 * (e - Sh3::kIntcDmte0);
  if (e >= Sh3::kIntcTuni0 && e <= Sh3::kIntcTuni0 + 2) return 0x400 + 0x20 * (e - Sh3::kIntcTuni0);
  return -1;
}

int intevt2_code(int e) {
  if (e >= Sh3::kIntcIrl0 && e <= Sh3::kIntcIrl0 + 3) return 0x600 + 0x20 * (e - Sh3::kIntcIrl0);
  if (e >= Sh3::kIntcDmte0 && e <= Sh3::kIntcDmte0 + 3) return 0x800 + 0x20 * (e - Sh3::kIntcDmte0);
  if (e >= Sh3::kIntcTuni0 && e <= Sh3::kIntcTuni0 + 2) return 0x400 + 0x20 * (e - Sh3::kIntcTuni0);
  return -1;
}

// ---- What MAME's recompiler makes of each opcode, for its timing (cache timing only) ----
//
// The cycles are the front end's (sh_fe.cpp `describe` and its groups, sh4fe.cpp for the SH-3/4 opcodes): 1 unless
// set otherwise. The kind says where the generated code (sh.cpp, sh4.cpp generate_*) takes the cycles it has
// gathered off icount and may stop (generate_update_cycles).
enum DrcKind : uint8_t {
  kDrcPlain,    // nothing of its own: its cycles go on gathering
  kDrcAccess,   // after a memory access through the generated accessors (or a PC-relative load, folded into a constant
                // with SH2DRC_FASTEST_OPTIONS), outside a delay slot: taken off, and the CPU may stop
  kDrcCond,     // BT, BF: taken off, and the CPU may stop, when the branch is taken. The subtraction sits on the taken
                // path only, yet zeroes the compiler's count for the code after it, so on the path not taken the
                // cycles gathered so far (the branch's own included) are never taken off
  kDrcDelayed,  // BRA, BSR, BRAF, BSRF, JMP, JSR, RTS: taken off, and the CPU may stop, after the delay slot
  kDrcCondDelayed,  // BT/S, BF/S: as BRA when taken; when not, the gathered cycles are lost as for BT and BF
  kDrcRte,      // RTE: after the delay slot, an interrupt check and a jump; the cycles gathered are never taken off
  kDrcLdcSr,    // LDC Rm,SR ends its sequence: an interrupt check and a jump, the cycles never taken off
  kDrcLdcmSr,   // LDC.L @Rm+,SR: the same, outside a delay slot
  kDrcTrapa,    // TRAPA: a jump to the vector; the cycles gathered are never taken off
  kDrcSleep,    // SLEEP: taken off, and the CPU may stop (unless leaving sleep mode); never repeated as the
                // interpreter repeats it
};

struct DrcOp {
  uint8_t cycles = 1;
  uint8_t kind = kDrcPlain;
  bool arg0 = false;        // the generated code stores the opcode in m_sh2_state->arg0 (a C function, or illegal)
  bool no_penalty = false;  // its memory accesses are a C function's (the interpreter's): no access_penalty
  bool illegal = false;     // generate_opcode fails: the PC is stored, then cfunc_unimplemented
};

DrcOp drc_op(uint16_t op) {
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
      switch (lo8) {  // sh34_base_device::generate_group_0, before the SH-2's
        case 0x52: case 0x62: case 0x43: case 0x63: case 0xe3: case 0x68: case 0xe8: case 0x4a: case 0xca:
        case 0x93: case 0xa3: case 0xb3: case 0x32: case 0x42: case 0x3a: case 0xba: case 0x5a: case 0xda:
        case 0x6a: case 0xea: case 0x7a: case 0xfa:
          return d;
        case 0x82: case 0x92: case 0xa2: case 0xb2: case 0xc2: case 0xd2: case 0xe2: case 0xf2:  // STC Rm_BANK
        case 0x83:                                                                              // PREF
        case 0x38: case 0xb8: case 0x48: case 0xc8: case 0x58: case 0xd8:                       // LDTLB CLRS SETS
          return cfunc(false);
        case 0xc3: return d;  // MOVCA.L: write32, no cycle update
        default: break;
      }
      switch (lo6) {
        case 0x03: return set(1, kDrcDelayed);  // BSRF
        case 0x04: case 0x05: case 0x06: case 0x14: case 0x15: case 0x16:
        case 0x24: case 0x25: case 0x26: case 0x34: case 0x35: case 0x36:  // MOV.x Rm,@(R0,Rn)
        case 0x0c: case 0x0d: case 0x0e: case 0x1c: case 0x1d: case 0x1e:
        case 0x2c: case 0x2d: case 0x2e: case 0x3c: case 0x3d: case 0x3e:  // MOV.x @(R0,Rm),Rn
          return set(1, kDrcAccess);
        case 0x07: case 0x17: case 0x27: case 0x37: return set(2, kDrcPlain);  // MUL.L
        case 0x0b: return set(2, kDrcDelayed);                                 // RTS
        case 0x0f: case 0x1f: case 0x2f: case 0x3f: d.cycles = 3; return cfunc(true);  // MAC.L
        case 0x1b: return set(3, kDrcSleep);
        case 0x23: return set(2, kDrcDelayed);  // BRAF
        case 0x2b: return set(4, kDrcRte);
        case 0x00: case 0x01: case 0x10: case 0x11: case 0x13: case 0x20: case 0x21: case 0x30: case 0x31:
        case 0x32: case 0x33: case 0x38: case 0x39: case 0x3a: case 0x3b:
          return illegal();
        default: return d;
      }
    case 1: return set(1, kDrcAccess);  // MOV.L Rm,@(disp,Rn)
    case 2:
      switch (lo4) {
        case 0: case 1: case 2: case 4: case 5: case 6: return set(1, kDrcAccess);
        case 3: return illegal();
        case 14: case 15: return set(2, kDrcPlain);  // MULU.W, MULS.W
        default: return d;
      }
    case 3:
      switch (lo4) {
        case 4: case 11: case 15: return cfunc(false);  // DIV1, SUBV, ADDV
        case 5: case 13: return set(2, kDrcPlain);      // DMULU.L, DMULS.L
        case 1: case 9: return illegal();
        default: return d;
      }
    case 4:
      switch (lo8) {  // sh34_base_device::generate_group_4, before the SH-2's
        case 0x42: case 0x46: case 0x4a: case 0x53: case 0x57: case 0x5e: case 0x63: case 0x67: case 0x6e:
        case 0x82: case 0x86: case 0x8a: case 0x92: case 0x96: case 0x9a: case 0xa2: case 0xa6: case 0xaa:
        case 0xc2: case 0xc6: case 0xca: case 0xd2: case 0xd6: case 0xda: case 0xe2: case 0xe6: case 0xea:
        case 0x3e: case 0x4e: case 0x5a:  // also LDC Rm,SSR; LDC Rm,SPC; LDS Rm,FPUL
          return d;
        case 0x32: case 0x33: case 0x37: case 0x43: case 0x47: case 0x52: case 0x56: case 0x62: case 0x66:
        case 0xf2: case 0xf6:  // STC.L/LDC.L SGR SSR SPC DBR, STS.L/LDS.L FPUL FPSCR
          return cfunc(true);
        case 0x6a: case 0xfa: return cfunc(false);  // LDS Rm,FPSCR; LDC Rm,DBR
        default: break;
      }
      if (lo4 == 0x0c || lo4 == 0x0d) return cfunc(false);  // SHAD, SHLD
      if ((lo8 & 0x8f) == 0x8e) return cfunc(false);        // LDC Rm,Rn_BANK
      if ((lo8 & 0x8f) == 0x83 || (lo8 & 0x8f) == 0x87) return cfunc(true);  // STC.L / LDC.L Rn_BANK
      switch (lo6) {
        case 0x02: case 0x06: case 0x12: case 0x13: case 0x16: case 0x17: case 0x22: case 0x23: case 0x26:
        case 0x27:
          return set(1, kDrcAccess);
        case 0x03: return set(2, kDrcAccess);  // STC.L SR,@-Rn
        case 0x1b: return set(4, kDrcAccess);  // TAS.B
        case 0x07: d.cycles = 3; d.kind = kDrcLdcmSr; return cfunc(true);
        case 0x0e: d.kind = kDrcLdcSr; return cfunc(false);
        case 0x0b: case 0x2b: return set(1, kDrcDelayed);  // JSR, JMP
        case 0x0f: case 0x1f: case 0x2f: case 0x3f: d.cycles = 3; return cfunc(true);  // MAC.W
        case 0x0c: case 0x0d: case 0x14: case 0x1c: case 0x1d: case 0x2c: case 0x2d: case 0x30: case 0x31:
        case 0x32: case 0x33: case 0x34: case 0x35: case 0x36: case 0x37: case 0x38: case 0x39: case 0x3a:
        case 0x3b: case 0x3c: case 0x3d: case 0x3e:
          return illegal();
        default: return d;
      }
    case 5: return set(1, kDrcAccess);  // MOV.L @(disp,Rm),Rn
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
        case 9: case 11: return set(3, kDrcCond);       // BT, BF
        case 13: case 15: return set(2, kDrcCondDelayed);  // BT/S, BF/S
        default: return illegal();
      }
    case 9: case 13:  // MOV.W/MOV.L @(disp,PC),Rn: a constant, but the cycles are taken off after it
      d.kind = kDrcAccess;
      d.no_penalty = true;
      return d;
    case 10: case 11: return set(2, kDrcDelayed);  // BRA, BSR
    case 12:
      switch (mid) {
        case 0: case 1: case 2: case 4: case 5: case 6: return set(1, kDrcAccess);
        case 3: d.cycles = 8; d.kind = kDrcTrapa; return cfunc(false);
        default: return d;  // MOVA, TST/AND/XOR/OR #imm, and their .B @(R0,GBR) forms (accesses, no cycle update)
      }
    default: return d;  // MOV #imm,Rn; floating point
  }
}

// drc_op for every opcode, packed in 16 bits so that the table stays small in the host's caches: the cycles in bits
// 0-3, the kind in 4-7, then arg0, no_penalty and illegal.
constexpr uint32_t kDrcArg0 = 0x100, kDrcNoPenalty = 0x200, kDrcIllegal = 0x400;
struct DrcTable {
  uint16_t op[65536];
  DrcTable() {
    for (uint32_t i = 0; i < 65536; ++i) {
      const DrcOp d = drc_op(static_cast<uint16_t>(i));
      op[i] = static_cast<uint16_t>(d.cycles | (d.kind << 4) | (d.arg0 ? kDrcArg0 : 0) |
                                    (d.no_penalty ? kDrcNoPenalty : 0) | (d.illegal ? kDrcIllegal : 0));
    }
  }
};
static_assert(kDrcSleep < 16);

const DrcTable kDrcTable;

// What run_until_cache does after the delay slot in progress (Sh3::slot_update_).
constexpr uint8_t kSlotNone = 0, kSlotUpdate = 1, kSlotRte = 2;

}  // namespace

// ---- Decoding (sh.cpp and sh4.cpp) ----
//
// MAME decodes each opcode through nested switches (execute_one, then execute_one_0000, op0010 and the rest, and for
// groups 0 and 4 the SH-3/4 opcodes by their low byte before the SH-2's by their low six bits). Here those switches are
// run once for all 65,536 opcodes, at start-up, into a table of what each one is (decode); each instruction executed is
// then one table lookup and one switch (execute_one). The instructions and their arguments are MAME's.

namespace {

enum Op : uint8_t {
  kNop,  // ILLEGAL, NOP, and the opcodes MAME's SH-3 does nothing for
  kUnimplemented,
  // group 0
  kStcRbank, kStcSsr, kStcSpc, kPref, kMovcaL, kClrs, kSets, kStcSgr, kStcDbr, kStcSr, kBsrf, kMovbs0, kMovws0, kMovls0,
  kMull, kClrt, kStsMach, kRts, kMovbl0, kMovwl0, kMovll0, kMacL, kStcGbr, kSett, kDiv0u, kStsMacl, kSleep, kStcVbr,
  kBraf, kClrmac, kMovt, kStsPr, kRte,
  // groups 1, 5, 7, 9-11, 13, 14
  kMovls4, kMovll4, kAddi, kMovwi, kBra, kBsr, kMovli, kMovi,
  // group 2
  kMovbs, kMovws, kMovls, kMovbm, kMovwm, kMovlm, kDiv0s, kTst, kAnd, kXor, kOr, kCmpstr, kXtrct, kMulu, kMuls,
  // group 3
  kCmpeq, kCmphs, kCmpge, kDiv1, kDmulu, kCmphi, kCmpgt, kSub, kSubc, kSubv, kAdd, kDmuls, kAddc, kAddv,
  // group 4
  kShad, kShld, kLdcRbank, kStcmRbank, kLdcmRbank, kStcmSgr, kStcmSsr, kLdcmSsr, kLdcSsr, kStcmSpc, kLdcmSpc, kLdcSpc,
  kStcmDbr, kLdcmDbr, kLdcDbr, kShll, kShlr, kStsmMach, kStcmSr, kRotl, kRotr, kLdsmMach, kLdcmSr, kShll2, kShlr2,
  kLdsMach, kJsr, kLdcSr, kMacW, kDt, kCmppz, kStsmMacl, kStcmGbr, kCmppl, kLdsmMacl, kLdcmGbr, kShll8, kShlr8,
  kLdsMacl, kTas, kLdcGbr, kShal, kShar, kStsmPr, kStcmVbr, kRotcl, kRotcr, kLdsmPr, kLdcmVbr, kShll16, kShlr16, kLdsPr,
  kJmp, kLdcVbr,
  // group 6
  kMovbl, kMovwl, kMovll, kMov, kMovbp, kMovwp, kMovlp, kNot, kSwapb, kSwapw, kNegc, kNeg, kExtub, kExtuw, kExtsb,
  kExtsw,
  // group 8
  kMovbs4, kMovws4, kMovbl4, kMovwl4, kCmpim, kBt, kBf, kBts, kBfs,
  // group 12
  kMovbsg, kMovwsg, kMovlsg, kTrapa, kMovblg, kMovwlg, kMovllg, kMova, kTsti, kAndi, kXori, kOri, kTstm, kAndm, kXorm,
  kOrm,
  kOpCount
};
static_assert(kOpCount <= 256);

// sh34_base_device::execute_one_0000 and sh_common_execution::execute_one_0000's switches.
Op decode_0000(uint16_t opcode) {
  switch (opcode & 0xff) {
    case 0x52: case 0x62: case 0x43: case 0x63: case 0xe3: case 0x68: case 0xe8: case 0x4a: case 0xca:
      return kNop;  // ILLEGAL
    case 0x93: case 0xa3: case 0xb3:
      return kNop;  // TODO in MAME: nothing
    case 0x82: case 0x92: case 0xa2: case 0xb2: case 0xc2: case 0xd2: case 0xe2: case 0xf2: return kStcRbank;
    case 0x32: return kStcSsr;
    case 0x42: return kStcSpc;
    case 0x83: return kPref;
    case 0xc3: return kMovcaL;
    case 0x38: case 0xb8: return kNop;  // LDTLB: only logged for an SH-3
    case 0x48: case 0xc8: return kClrs;
    case 0x58: case 0xd8: return kSets;
    case 0x3a: case 0xba: return kStcSgr;
    case 0x5a: case 0xda: case 0x6a: case 0xea: return kUnimplemented;  // STS FPUL/FPSCR,Rn
    case 0x7a: case 0xfa: return kStcDbr;
    default: break;
  }
  switch (opcode & 0x3f) {
    case 0x02: return kStcSr;
    case 0x03: return kBsrf;
    case 0x04: case 0x14: case 0x24: case 0x34: return kMovbs0;
    case 0x05: case 0x15: case 0x25: case 0x35: return kMovws0;
    case 0x06: case 0x16: case 0x26: case 0x36: return kMovls0;
    case 0x07: case 0x17: case 0x27: case 0x37: return kMull;
    case 0x08: return kClrt;
    case 0x09: return kNop;
    case 0x0a: return kStsMach;
    case 0x0b: return kRts;
    case 0x0c: case 0x1c: case 0x2c: case 0x3c: return kMovbl0;
    case 0x0d: case 0x1d: case 0x2d: case 0x3d: return kMovwl0;
    case 0x0e: case 0x1e: case 0x2e: case 0x3e: return kMovll0;
    case 0x0f: case 0x1f: case 0x2f: case 0x3f: return kMacL;
    case 0x12: return kStcGbr;
    case 0x18: return kSett;
    case 0x19: return kDiv0u;
    case 0x1a: return kStsMacl;
    case 0x1b: return kSleep;
    case 0x22: return kStcVbr;
    case 0x23: return kBraf;
    case 0x28: return kClrmac;
    case 0x29: return kMovt;
    case 0x2a: return kStsPr;
    case 0x2b: return kRte;
    default: return kNop;  // ILLEGAL
  }
}

// sh34_base_device::execute_one_4000 and sh_common_execution::execute_one_4000's switches.
Op decode_4000(uint16_t opcode) {
  switch (opcode & 0xff) {
    case 0x42: case 0x46: case 0x4a: case 0x53: case 0x57: case 0x5e: case 0x63: case 0x67: case 0x6e:
    case 0x82: case 0x86: case 0x8a: case 0x92: case 0x96: case 0x9a: case 0xa2: case 0xa6: case 0xaa:
    case 0xc2: case 0xc6: case 0xca: case 0xd2: case 0xd6: case 0xda: case 0xe2: case 0xe6: case 0xea:
      return kNop;  // ILLEGAL
    case 0x0c: case 0x1c: case 0x2c: case 0x3c: case 0x4c: case 0x5c: case 0x6c: case 0x7c:
    case 0x8c: case 0x9c: case 0xac: case 0xbc: case 0xcc: case 0xdc: case 0xec: case 0xfc:
      return kShad;
    case 0x0d: case 0x1d: case 0x2d: case 0x3d: case 0x4d: case 0x5d: case 0x6d: case 0x7d:
    case 0x8d: case 0x9d: case 0xad: case 0xbd: case 0xcd: case 0xdd: case 0xed: case 0xfd:
      return kShld;
    case 0x8e: case 0x9e: case 0xae: case 0xbe: case 0xce: case 0xde: case 0xee: case 0xfe: return kLdcRbank;
    case 0x83: case 0x93: case 0xa3: case 0xb3: case 0xc3: case 0xd3: case 0xe3: case 0xf3: return kStcmRbank;
    case 0x87: case 0x97: case 0xa7: case 0xb7: case 0xc7: case 0xd7: case 0xe7: case 0xf7: return kLdcmRbank;
    case 0x32: return kStcmSgr;
    case 0x33: return kStcmSsr;
    case 0x37: return kLdcmSsr;
    case 0x3e: return kLdcSsr;
    case 0x43: return kStcmSpc;
    case 0x47: return kLdcmSpc;
    case 0x4e: return kLdcSpc;
    case 0x52: case 0x56: case 0x5a: case 0x62: case 0x66: case 0x6a: return kUnimplemented;  // FPUL and FPSCR
    case 0xf2: return kStcmDbr;
    case 0xf6: return kLdcmDbr;
    case 0xfa: return kLdcDbr;
    default: break;
  }
  switch (opcode & 0x3f) {
    case 0x00: return kShll;
    case 0x01: return kShlr;
    case 0x02: return kStsmMach;
    case 0x03: return kStcmSr;
    case 0x04: return kRotl;
    case 0x05: return kRotr;
    case 0x06: return kLdsmMach;
    case 0x07: return kLdcmSr;
    case 0x08: return kShll2;
    case 0x09: return kShlr2;
    case 0x0a: return kLdsMach;
    case 0x0b: return kJsr;
    case 0x0e: return kLdcSr;
    case 0x0f: case 0x1f: case 0x2f: case 0x3f: return kMacW;
    case 0x10: return kDt;
    case 0x11: return kCmppz;
    case 0x12: return kStsmMacl;
    case 0x13: return kStcmGbr;
    case 0x15: return kCmppl;
    case 0x16: return kLdsmMacl;
    case 0x17: return kLdcmGbr;
    case 0x18: return kShll8;
    case 0x19: return kShlr8;
    case 0x1a: return kLdsMacl;
    case 0x1b: return kTas;
    case 0x1e: return kLdcGbr;
    case 0x20: return kShal;
    case 0x21: return kShar;
    case 0x22: return kStsmPr;
    case 0x23: return kStcmVbr;
    case 0x24: return kRotcl;
    case 0x25: return kRotcr;
    case 0x26: return kLdsmPr;
    case 0x27: return kLdcmVbr;
    case 0x28: return kShll16;
    case 0x29: return kShlr16;
    case 0x2a: return kLdsPr;
    case 0x2b: return kJmp;
    case 0x2e: return kLdcVbr;
    default: return kNop;  // ILLEGAL
  }
}

// execute_one, op0010, op0011, op0110, op1000 and op1100's switches.
Op decode(uint16_t opcode) {
  switch ((opcode >> 12) & 15) {
    case 0: return decode_0000(opcode);
    case 1: return kMovls4;
    case 2: {
      constexpr Op ops[16] = {kMovbs, kMovws, kMovls, kNop, kMovbm, kMovwm, kMovlm, kDiv0s,
                              kTst,   kAnd,   kXor,   kOr,  kCmpstr, kXtrct, kMulu, kMuls};
      return ops[opcode & 15];
    }
    case 3: {
      constexpr Op ops[16] = {kCmpeq, kNop, kCmphs, kCmpge, kDiv1, kDmulu, kCmphi, kCmpgt,
                              kSub,   kNop, kSubc,  kSubv,  kAdd,  kDmuls, kAddc,  kAddv};
      return ops[opcode & 15];
    }
    case 4: return decode_4000(opcode);
    case 5: return kMovll4;
    case 6: {
      constexpr Op ops[16] = {kMovbl, kMovwl, kMovll, kMov,  kMovbp, kMovwp, kMovlp, kNot,
                              kSwapb, kSwapw, kNegc,  kNeg,  kExtub, kExtuw, kExtsb, kExtsw};
      return ops[opcode & 15];
    }
    case 7: return kAddi;
    case 8:
      switch ((opcode >> 8) & 15) {
        case 0: return kMovbs4;
        case 1: return kMovws4;
        case 4: return kMovbl4;
        case 5: return kMovwl4;
        case 8: return kCmpim;
        case 9: return kBt;
        case 11: return kBf;
        case 13: return kBts;
        case 15: return kBfs;
        default: return kNop;  // ILLEGAL
      }
    case 9: return kMovwi;
    case 10: return kBra;
    case 11: return kBsr;
    case 12: {
      constexpr Op ops[16] = {kMovbsg, kMovwsg, kMovlsg, kTrapa, kMovblg, kMovwlg, kMovllg, kMova,
                              kTsti,   kAndi,   kXori,   kOri,   kTstm,   kAndm,   kXorm,   kOrm};
      return ops[(opcode >> 8) & 15];
    }
    case 13: return kMovli;
    case 14: return kMovi;
    default: return kUnimplemented;  // floating point: the SH7709S has no FPU
  }
}

struct OpTable {
  uint8_t op[65536];
  OpTable() {
    for (uint32_t i = 0; i < 65536; ++i) op[i] = decode(static_cast<uint16_t>(i));
  }
};
const OpTable kOpTable;

// An opcode's decode for the cache timing's loop: its Op in bits 0-7, its packed DrcTable entry above.
inline uint32_t op_info(uint16_t opcode) { return kOpTable.op[opcode] | (uint32_t{kDrcTable.op[opcode]} << 8); }

}  // namespace

// sh34_base_device::device_reset, for the state the interpreter uses.
void Sh3::reset() {
  s_ = State{};
  s_.pc = 0xa0000000;
  s_.r[15] = read_long(4);
  s_.sr = 0x700000f0;
  s_.sleep_mode = 0;
  tra_ = 0;
  expevt_ = 0;
  intevt_ = 0;
  intevt2_ = 0;
  icount_ = 0;
  cycles_ = 0;
  running_ = aborted_ = false;
  spin_end_.reset();
  pending_irq_ = 0;
  test_irq_ = false;
  for (bool &r : exception_requesting_) r = false;
  for (bool &l : irq_line_state_) l = false;
  for (bool &h : irq_line_held_) h = false;
  default_exception_priorities();
  // sh7709s_device::device_reset; the recompiler starts with no code and its state at the reset PC.
  cache_.reset();
  cache_.set_bsc(Sh7709sCache::Bsc{});
  pending_ = 0;
  drc_pc_ = s_.pc;
  arg0_ = 0;
  slot_update_ = 0;
  no_penalty_ = false;
  interpreter_body_ = false;
  code_.reset();
  desc_info_.clear();
}

// desc_info_ for the instructions compiled since it was last made.
void Sh3::sync_desc_info() {
  for (size_t i = desc_info_.size(); i < code_.size(); ++i)
    desc_info_.push_back(op_info(code_.desc(static_cast<uint32_t>(i)).opcode));
}

// sh4_default_exception_priorities
void Sh3::default_exception_priorities() {
  for (int a = 0; a < kIntcCount; ++a) exception_priority_[a] = 0;
  for (int a = 0; a <= kIntcNmi; a++) exception_priority_[a] = kExceptionPriorityDefault[a];
  for (int a = kIntcIrln0; a < kIntcIrl0; a++)
    exception_priority_[a] = INTPRI(static_cast<uint32_t>(15 - (a - kIntcIrln0)), static_cast<uint32_t>(a));
  exception_priority_[kIntcIrl0 + 0] = INTPRI(13, kIntcIrl0 + 0);
  exception_priority_[kIntcIrl0 + 1] = INTPRI(10, kIntcIrl0 + 1);
  exception_priority_[kIntcIrl0 + 2] = INTPRI(7, kIntcIrl0 + 2);
  exception_priority_[kIntcIrl0 + 3] = INTPRI(4, kIntcIrl0 + 3);
  for (int a = kIntcHudi; a < kIntcCount; a++) exception_priority_[a] = INTPRI(0, static_cast<uint32_t>(a));
}

void Sh3::set_exception_priority(int exception, int level) {
  exception_priority_[exception] = INTPRI(static_cast<uint32_t>(level), static_cast<uint32_t>(exception));
}

// sh4_exception_recompute: whether a request is pending that SR lets through, to be checked after the next
// instruction.
void Sh3::exception_recompute() {
  test_irq_ = false;
  if (!pending_irq_ || ((s_.sr & BL) && !exception_requesting_[kIntcNmi])) return;
  const int z = (s_.sr >> 4) & 15;
  for (int a = 0; a < kIntcCount; a++) {
    if (exception_requesting_[a]) {
      const int pri = static_cast<int>(exception_priority_[a] >> 8) & 255;
      if (pri > z) {
        test_irq_ = true;
        break;
      }
    }
  }
}

void Sh3::exception_request(int exception) {
  if (!exception_requesting_[exception]) {
    exception_requesting_[exception] = true;
    pending_irq_++;
    exception_recompute();
  }
}

void Sh3::exception_unrequest(int exception) {
  if (exception_requesting_[exception]) {
    exception_requesting_[exception] = false;
    pending_irq_--;
    exception_recompute();
  }
}

// execute_set_input, SH-3 branch: unlike the SH-4's, it does not look for the interrupt at once; the CPU does after
// its next instruction.
void Sh3::execute_set_input(int line, bool asserted) {
  if (irq_line_state_[line] == asserted) return;
  irq_line_state_[line] = asserted;
  if (asserted)
    exception_request(kIntcIrl0 + line);
  else
    exception_unrequest(kIntcIrl0 + line);
}

// device_input::empty_event_queue: the line's state, then execute_set_input.
void Sh3::set_irq_line(int line, bool asserted) {
  irq_line_held_[line] = false;  // m_curstate is ASSERT_LINE or CLEAR_LINE
  execute_set_input(line, asserted);
}

void Sh3::hold_irq_line(int line) {
  irq_line_held_[line] = true;  // m_curstate is HOLD_LINE, which asserts the line
  execute_set_input(line, true);
}

// standard_irq_callback -> device_input::default_irq_callback: a held line is cleared when acknowledged.
void Sh3::irq_acknowledge(int line) {
  if (!irq_line_held_[line]) return;
  irq_line_held_[line] = false;
  execute_set_input(line, false);
}

// sh4_check_pending_irq: the requesting source with the highest priority word.
void Sh3::check_pending_irq() {
  int irq = 0;
  int64_t z = -1;
  for (int a = 0; a < kIntcCount; a++) {
    if (exception_requesting_[a] && static_cast<int64_t>(exception_priority_[a]) > z) {
      z = exception_priority_[a];
      irq = a;
    }
  }
  if (z >= 0) exception(irq);
}

// sh4_exception, SH-3 branch, for interrupt sources (MAME ignores exceptions below the NMI and the NMI itself here).
void Sh3::exception(int e) {
  if (e <= kIntcNmi) return;
  if (s_.sr & BL) return;
  if (static_cast<int>((exception_priority_[e] >> 8) & 255) <= static_cast<int>((s_.sr >> 4) & 15)) return;

  // standard_irq_callback: line 0-3 for IRL0-IRL3, line 4 (SH4_IRLn, never held here) for the rest.
  if (e >= kIntcIrl0 && e <= kIntcIrl0 + 3) irq_acknowledge(e - kIntcIrl0);

  const int code2 = intevt2_code(e);
  if (code2 < 0) {
    std::fprintf(stderr, "ibara-headless: interrupt source %d has no INTEVT2 code (MAME stops here)\n", e);
    return;
  }
  intevt2_ = static_cast<uint32_t>(code2);
  expevt_ = static_cast<uint32_t>(expevt_code(e));
  if (code2 >= 0x600)
    intevt_ = 0x3e0 - ((exception_priority_[e] >> 8) & 255) * 0x20;
  else
    intevt_ = static_cast<uint32_t>(code2);
  // sh4_exception_process starts with sh4_exception_checkunrequest: a DMA end stops requesting once taken.
  if (e >= kIntcDmte0 && e <= kIntcDmte0 + 3) exception_unrequest(e);
  exception_process(0x600);
}

// sh4_exception_process, after sh4_exception_checkunrequest.
void Sh3::exception_process(uint32_t vector) {
  s_.spc = s_.pc;
  s_.ssr = s_.sr;
  s_.sgr = s_.r[15];
  s_.sr |= MD;
  if (!(s_.sr & sRB)) change_register_bank(1);
  s_.sr |= sRB;
  s_.sr |= BL;
  exception_recompute();
  s_.pc = s_.vbr + vector;
  if (s_.sleep_mode == 1) s_.sleep_mode = 2;  // wake up if a sleep opcode is triggered
}

uint64_t Sh3::now() const {
  if (!running_) return cycles_;
  return slice_start_ + static_cast<uint64_t>(static_cast<int64_t>(slice_budget_) - slice_stolen_ - icount_);
}

// device_execute_interface::abort_timeslice: swallow the remaining cycles, if any.
void Sh3::abort_timeslice() {
  if (!running_) return;
  aborted_ = true;
  if (icount_ <= 0) return;
  const int delta = icount_;
  slice_stolen_ += delta;
  icount_ -= delta;
}

// device_execute_interface::spin_until_time: suspend_until_trigger(..., eatcycles = true), which also aborts the
// timeslice if the CPU is running, then the spin-end timer. A second spin before the first ends moves that timer.
void Sh3::spin_until(When end) {
  spin_end_ = end;
  abort_timeslice();
}

// The scheduler's turn for a suspended CPU that eats its cycles: its time moves on to the target's whole cycles.
void Sh3::eat_until(uint64_t target) {
  aborted_ = false;
  if (cycles_ < target) cycles_ = target;
}

// sh34_base_device::execute_run (interpreter). The scheduler side is MAME's device_scheduler::timeslice: the CPU
// is given the whole cycles up to the next event and runs while icount > 0; what it ran past is kept
// (ran = cycles given - icount - cycles stolen by an abort).
void Sh3::run_until(uint64_t target) {
  aborted_ = false;
  if (cycles_ >= target) return;
  slice_start_ = cycles_;
  slice_budget_ = static_cast<int>(target - cycles_);
  slice_stolen_ = 0;
  icount_ = slice_budget_;
  running_ = true;
  if (cache_timing_) {
    run_until_cache();
    running_ = false;
    cycles_ = slice_start_ + static_cast<uint64_t>(static_cast<int64_t>(slice_budget_) - icount_ - slice_stolen_);
    return;
  }
  do {
    if (observe_) observe();
    const uint16_t opcode = fetch(s_.pc);
    if (s_.delay) {
      s_.pc = s_.delay;
      s_.delay = 0;
    } else {
      s_.pc += 2;
    }
    execute_one(opcode);
    if (test_irq_ && !s_.delay) check_pending_irq();
    icount_--;
  } while (icount_ > 0);
  running_ = false;
  cycles_ = slice_start_ + static_cast<uint64_t>(static_cast<int64_t>(slice_budget_) - icount_ - slice_stolen_);
}

// sh34_base_device::execute_run_drc with sh7709s_device's code generation, for the timing only: the instructions
// themselves run as the interpreter runs them, so the machine computes what it computes with interpreter timing, only
// at other times. What the generated code does that decides the timing:
// - The CPU runs the code compiled in blocks (code_, sh_drc_code.h): sequences of instructions, each sequence head in
//   a hash table that every jump goes through.
// - Each instruction adds its front end cycle count to the compiler's (generate_sequence_instruction); the count is
//   taken off icount at the points drc_op's kinds name and at each sequence end, and there, when icount has gone
//   below zero, the CPU stops (out_of_cycles, which stores the next PC). The count is the compiler's, kept while it
//   writes the code in order, not one the code keeps as it runs: a delay slot is compiled into its branch, so its
//   cycles are taken off with the branch's and the CPU never stops between them; a conditional branch's subtraction
//   sits on its taken path but zeroes the count, so the path not taken loses the cycles gathered before it; and where
//   the generated code jumps away before the subtraction it emitted (after an interrupt check, at TRAPA), the cycles
//   gathered are never taken off.
// - Every memory access through the generated accessors pays access_penalty at once (drc_access), and every
//   instruction of groups 0, 4 and 15 starts with drc_update_icache: access_penalty for m_sh2_state->pc, which the
//   generated code stores only now and then (drc_pc_), not the instruction's own address. Instructions the generated
//   code leaves to the interpreter's body (a C function) charge what that body takes off icount.
// - Interrupts are looked for when the CPU starts (the entry point), at the interrupt checks after LDC SR, LDC.L SR
//   and RTE, and when the CPU jumps to code not yet compiled (the nocode handler stores the PC and leaves; the code is
//   compiled and the entry point runs again).
void Sh3::run_until_cache() {
  enum { kActNone, kActTake, kActTakeJump, kActCheck, kActDrop, kActLose };
  const uint32_t *const flushes = pc_flushes_.data();
  const size_t flush_count = pc_flushes_.size();
  if (s_.delay) {
    // Only a save state made under interpreter timing (which can stop between a delayed branch and its slot; the
    // generated code never does) gets here: finish the slot as the interpreter would before the entry point's
    // interrupt check, so no interrupt lands between the two.
    if (observe_) observe();
    const uint16_t opcode = fetch(s_.pc);
    s_.pc = s_.delay;
    s_.delay = 0;
    slot_update_ = kSlotNone;
    execute_one(opcode);
    icount_--;
  }
  // static_generate_entry_point: callc CHECKIRQ, then hashjmp [pc] (the PC the CPU stopped at).
  drc_pc_ = s_.pc;
  drc_check_irq();
  uint32_t at = drc_jump();  // where the generated code is: the instruction about to run, outside a delay slot
  for (;;) {
    if (observe_) observe();
    const uint32_t insn_pc = s_.pc;
    const uint16_t opcode = fetch(insn_pc);
    const bool in_slot = s_.delay != 0;
    // The generated code follows the instructions as they run, so it is always at the PC. (Should an instruction
    // leave the PC anywhere else, the CPU goes on from the code compiled for there.)
    if (!in_slot && code_.desc(at).pc != insn_pc) at = drc_jump();
    if (in_slot) {
      s_.pc = s_.delay;
      s_.delay = 0;
    } else {
      s_.pc += 2;
    }
    // The decode compiled with the code, when the opcode is still the one compiled (always, but in a delay slot or for
    // code changed since).
    const ShDrcCode::Desc &desc = code_.desc(at);
    const uint32_t info = !in_slot && desc.opcode == opcode ? desc_info_[at] : op_info(opcode);
    const uint32_t d = info >> 8;
    const uint32_t d_kind = (d >> 4) & 15;
    // generate_sequence_instruction: a driver-selected PC flush, then the cycles join the sequence's.
    for (size_t f = 0; f < flush_count; ++f)
      if (flushes[f] == insn_pc) drc_pc_ = insn_pc;
    pending_ += static_cast<int>(d & 15);
    // sh7709s_device::generate_group_0/4/15: callc cfunc_drc_update_icache before the instruction.
    const uint32_t group = opcode >> 12;
    if (group == 0 || group == 4 || group == 15) {
      cache_.update_icache_tick();
      icount_ -= static_cast<int>(cache_.access_penalty(drc_pc_, false));
    }
    if (d & kDrcArg0) arg0_ = opcode;
    if (d & kDrcIllegal) drc_pc_ = insn_pc;
    const bool t = (s_.sr & SH_T) != 0;
    int act = kActNone;
    if (d_kind == kDrcSleep && !in_slot) {
      // generate_group_0 SLEEP: with sleep_mode 2 it becomes 0 and the code goes on (on a path whose count the
      // other one zeroed); otherwise sleep_mode becomes 1, the cycles are taken off, and the CPU stops to come back
      // to the SLEEP if icount went below zero, else goes on to the next instruction.
      if (s_.sleep_mode == 2) {
        s_.sleep_mode = 0;
        act = kActLose;
      } else {
        s_.sleep_mode = 1;
        icount_ -= pending_;
        pending_ = 0;
        if (icount_ < 0) {
          s_.pc = insn_pc;
          drc_pc_ = insn_pc;
          return;
        }
      }
    } else {
      no_penalty_ = (d & kDrcNoPenalty) != 0;
      interpreter_body_ = (d & (kDrcArg0 | kDrcIllegal)) == kDrcArg0;
      execute_op(info & 0xff, opcode);
      no_penalty_ = false;
      interpreter_body_ = false;
    }

    if (in_slot) {
      if (slot_update_ == kSlotUpdate) act = kActTakeJump;
      if (slot_update_ == kSlotRte) act = kActCheck;
      slot_update_ = kSlotNone;
    } else {
      switch (d_kind) {
        case kDrcAccess: act = kActTake; break;
        case kDrcCond:
          // BT taken with T set, BF with T clear
          act = ((((opcode >> 8) & 15) == 9) == t) ? kActTakeJump : kActLose;
          break;
        case kDrcDelayed: slot_update_ = kSlotUpdate; break;
        case kDrcCondDelayed:
          if (s_.delay)
            slot_update_ = kSlotUpdate;
          else
            act = kActLose;
          break;
        case kDrcRte: slot_update_ = kSlotRte; break;
        case kDrcLdcSr:
        case kDrcLdcmSr: act = kActCheck; break;
        case kDrcTrapa: act = kActDrop; break;
        default: break;
      }
    }
    switch (act) {
      case kActTake:
      case kActTakeJump:
        // generate_update_cycles: sub icount,icount,cycles; exh out_of_cycles,nextpc when it went negative.
        icount_ -= pending_;
        pending_ = 0;
        if (icount_ < 0) {
          drc_pc_ = s_.pc;
          return;
        }
        if (act == kActTakeJump) {
          at = drc_jump();  // hashjmp to the branch target
          continue;
        }
        break;
      case kActCheck:
        // generate_update_cycles with checkints: mov [pc],nextpc; callc CHECKIRQ; hashjmp [pc]. The subtraction
        // emitted after the jump is never reached.
        pending_ = 0;
        drc_pc_ = s_.pc;
        drc_check_irq();
        at = drc_jump();
        continue;
      case kActLose:
        // A conditional branch not taken (or SLEEP leaving sleep mode): the code after it counts from zero again.
        pending_ = 0;
        break;
      case kActDrop:
        // TRAPA: mov [pc],pc+2; callc TRAPA (which leaves the vector in [pc]); hashjmp [pc]. No subtraction.
        pending_ = 0;
        drc_pc_ = s_.pc;
        at = drc_jump();
        continue;
      default: break;
    }
    // A delayed branch: its delay slot runs next, compiled into it.
    if (s_.delay) continue;

    if (!(code_.desc(at).flags & ShDrcCode::kEndSequence)) {
      ++at;  // the next instruction of the sequence
      continue;
    }
    // code_compile_block at a sequence end: generate_update_cycles(nextpc), then the next sequence of the block if it
    // starts at nextpc, else hashjmp nextpc.
    if (pending_ > 0) {
      icount_ -= pending_;
      pending_ = 0;
      if (icount_ < 0) {
        drc_pc_ = s_.pc;
        return;
      }
    }
    uint32_t following = 0;
    if (code_.next(at, following) && code_.desc(following).pc == s_.pc &&
        !(code_.desc(following).flags & ShDrcCode::kRedirect)) {
      at = following;
      // generate_checksum_block: code changed since it was compiled goes to the nocode handler.
      if (!code_.valid(at, bus_)) at = drc_nocode();
    } else {
      at = drc_jump();
    }
  }
}

// static_generate_memory_accessor (sh7709s.cpp): an address below 0xE0000000 is stored in arg0 first; one at or
// above it jumps past that store, so access_penalty then charges for whatever arg0 last held.
IBARA_INLINE void Sh3::drc_access(uint32_t address, bool write) {
  if (no_penalty_) return;
  if (address < 0xe0000000) arg0_ = address;
  icount_ -= static_cast<int>(cache_.access_penalty(arg0_, write));
}

// func_CHECKIRQ: sh4_check_pending_irq when an interrupt may be pending; a taken interrupt leaves its vector in [pc].
void Sh3::drc_check_irq() {
  if (test_irq_) check_pending_irq();
  drc_pc_ = s_.pc;
}

// hashjmp [pc],nocode: to the code compiled for the PC, through its check that the code there is unchanged.
IBARA_INLINE uint32_t Sh3::drc_jump() {
  uint32_t at = 0;
  if (code_.find(s_.pc, at) && code_.valid(at, bus_)) return at;
  return drc_nocode();
}

// The nocode handler stores the PC and leaves; execute_run_drc compiles the block there (code_compile_block), and the
// entry point runs again: an interrupt check, then hashjmp [pc].
uint32_t Sh3::drc_nocode() {
  for (;;) {
    drc_pc_ = s_.pc;
    code_.compile(s_.pc, bus_);
    sync_desc_info();
    drc_check_irq();
    uint32_t at = 0;
    if (code_.find(s_.pc, at) && code_.valid(at, bus_)) return at;
  }
}

// sh7709s_device::cache_address_array_w: flushing a dirty line costs its write-back at once.
void Sh3::cache_address_array_write(uint32_t offset, uint32_t data) {
  const unsigned cycles = cache_.address_array_write(offset, data);
  if (running_) icount_ -= static_cast<int>(cycles);
}

void Sh3::trace_line() {
  const uint32_t v[23] = {s_.pc,    s_.r[0],  s_.r[1],  s_.r[2],  s_.r[3],  s_.r[4],  s_.r[5], s_.r[6],
                          s_.r[7],  s_.r[8],  s_.r[9],  s_.r[10], s_.r[11], s_.r[12], s_.r[13], s_.r[14],
                          s_.r[15], s_.pr,    s_.sr,    s_.gbr,   s_.vbr,   s_.mach,  s_.macl};
  char line[23 * 9 + 2];
  static const char hex[] = "0123456789ABCDEF";
  char *p = line;
  for (uint32_t x : v) {
    for (int shift = 28; shift >= 0; shift -= 4) *p++ = hex[(x >> shift) & 15];
    *p++ = ' ';
  }
  *p++ = '\n';
  if (std::fwrite(line, 1, static_cast<size_t>(p - line), trace_) != static_cast<size_t>(p - line))
    trace_failed_ = true;
}

void Sh3::set_watch(std::vector<uint32_t> pcs, Watch watch) {
  for (uint32_t &pc : pcs) pc &= 0x1fffffff;
  watched_ = watch ? std::move(pcs) : std::vector<uint32_t>{};
  watch_ = watched_.empty() ? Watch{} : std::move(watch);
  watch_filter_.fill(0);
  for (uint32_t pc : watched_) {
    const uint32_t i = (pc >> 1) & (kWatchFilterBits - 1);
    watch_filter_[i >> 6] |= uint64_t{1} << (i & 63);
  }
  observe_ = trace_ || !watched_.empty();
}

void Sh3::watch_scan() {
  if (watch_muted_) return;
  const uint32_t pc = s_.pc & 0x1fffffff;
  for (uint32_t w : watched_)
    if (w == pc) {
      watch_(*this, pc);
      return;
    }
}

void Sh3::report_unimplemented(uint16_t opcode) {
  // Floating-point and other instructions the SH7709S has no use for; MAME's interpreter decodes them, the runner
  // does not. Said once, then they do nothing.
  if (reported_unimplemented_) return;
  reported_unimplemented_ = true;
  std::fprintf(stderr, "ibara-headless: instruction %04X at %08X is not implemented; it does nothing\n", opcode,
               s_.pc - 2);
}

// sh34_base_device::read_byte and friends with the MMU off: P0 and P1-P3 are masked to 29 bits, the on-chip area at
// 0xE0000000 and above is not.
// With cache timing each access then pays access_penalty, after the device has seen it, as the recompiler's memory
// accessors call it after the read or write (drc_access).
// Plain RAM and ROM are read and written directly (Sh3Bus::Direct), the rest through the bus.
IBARA_INLINE_SHARED uint8_t Sh3::read_byte(uint32_t a) {
  const uint32_t pa = a >= 0xe0000000 ? a : a & SH34_AM;
  uint32_t v;
  if (!direct_read<1>(direct_, pa, v)) v = bus_.read8(pa);
  if (cache_timing_) drc_access(a, false);
  return static_cast<uint8_t>(v);
}
IBARA_INLINE_SHARED uint16_t Sh3::read_word(uint32_t a) {
  const uint32_t pa = a >= 0xe0000000 ? a : a & SH34_AM;
  uint32_t v;
  if (!direct_read<2>(direct_, pa, v)) v = bus_.read16(pa);
  if (cache_timing_) drc_access(a, false);
  return static_cast<uint16_t>(v);
}
IBARA_INLINE_SHARED uint32_t Sh3::read_long(uint32_t a) {
  const uint32_t pa = a >= 0xe0000000 ? a : a & SH34_AM;
  uint32_t v;
  if (!direct_read<4>(direct_, pa, v)) v = bus_.read32(pa);
  if (cache_timing_) drc_access(a, false);
  return v;
}
IBARA_INLINE_SHARED void Sh3::write_byte(uint32_t a, uint8_t d) {
  const uint32_t pa = a >= 0xe0000000 ? a : a & SH34_AM;
  if (!direct_write<1>(direct_, pa, d)) bus_.write8(pa, d);
  if (cache_timing_) drc_access(a, true);
}
IBARA_INLINE_SHARED void Sh3::write_word(uint32_t a, uint16_t d) {
  const uint32_t pa = a >= 0xe0000000 ? a : a & SH34_AM;
  if (!direct_write<2>(direct_, pa, d)) bus_.write16(pa, d);
  if (cache_timing_) drc_access(a, true);
}
IBARA_INLINE_SHARED void Sh3::write_long(uint32_t a, uint32_t d) {
  const uint32_t pa = a >= 0xe0000000 ? a : a & SH34_AM;
  if (!direct_write<4>(direct_, pa, d)) bus_.write32(pa, d);
  if (cache_timing_) drc_access(a, true);
}

// The instruction fetch: the PC masked to 29 bits, whatever its region.
IBARA_INLINE uint16_t Sh3::fetch(uint32_t pc) {
  const uint32_t pa = pc & SH34_AM;
  uint32_t v;
  if (!direct_read<2>(direct_, pa, v)) v = bus_.read16(pa);
  return static_cast<uint16_t>(v);
}

// sh34_base_device::sh4_change_register_bank
void Sh3::change_register_bank(int to) {
  if (to) {
    for (int i = 0; i < 8; i++) {
      s_.rbnk[0][i] = s_.r[i];
      s_.r[i] = s_.rbnk[1][i];
    }
  } else {
    for (int i = 0; i < 8; i++) {
      s_.rbnk[1][i] = s_.r[i];
      s_.r[i] = s_.rbnk[0][i];
    }
  }
}

// ---- Instructions shared by the SH family (sh.cpp) ----

void Sh3::ADD(uint32_t m, uint32_t n) { s_.r[n] += s_.r[m]; }
void Sh3::ADDI(uint32_t i, uint32_t n) { s_.r[n] += sext8(i); }

void Sh3::ADDC(uint32_t m, uint32_t n) {
  uint32_t tmp1 = s_.r[n] + s_.r[m];
  uint32_t tmp0 = s_.r[n];
  s_.r[n] = tmp1 + (s_.sr & SH_T);
  if (tmp0 > tmp1)
    s_.sr |= SH_T;
  else
    s_.sr &= ~SH_T;
  if (tmp1 > s_.r[n]) s_.sr |= SH_T;
}

void Sh3::ADDV(uint32_t m, uint32_t n) {
  int32_t dest = static_cast<int32_t>(bit31(s_.r[n]));
  int32_t src = static_cast<int32_t>(bit31(s_.r[m]));
  src += dest;
  s_.r[n] += s_.r[m];
  int32_t ans = static_cast<int32_t>(bit31(s_.r[n]));
  ans += dest;
  if (src != 1) {
    if (ans == 1)
      s_.sr |= SH_T;
    else
      s_.sr &= ~SH_T;
  } else {
    s_.sr &= ~SH_T;
  }
}

void Sh3::AND(uint32_t m, uint32_t n) { s_.r[n] &= s_.r[m]; }
void Sh3::ANDI(uint32_t i) { s_.r[0] &= i; }

void Sh3::ANDM(uint32_t i) {
  s_.ea = s_.gbr + s_.r[0];
  uint32_t temp = i & read_byte(s_.ea);
  write_byte(s_.ea, static_cast<uint8_t>(temp));
  extra_cycles(2);
}

void Sh3::BF(uint32_t d) {
  if ((s_.sr & SH_T) == 0) {
    s_.pc = s_.ea = s_.pc + sext8(d) * 2 + 2;
    extra_cycles(2);
  }
}

void Sh3::BFS(uint32_t d) {
  if ((s_.sr & SH_T) == 0) {
    s_.delay = s_.ea = s_.pc + sext8(d) * 2 + 2;
    extra_cycles(1);
  }
}

// MAME's BUSY_LOOP_HACKS are 0 in 0.289, so `BRA $` gets no special treatment.
void Sh3::BRA(uint32_t d) {
  s_.delay = s_.ea = s_.pc + sext12(d) * 2 + 2;
  extra_cycles(1);
}

void Sh3::BRAF(uint32_t m) {
  s_.delay = s_.pc + s_.r[m] + 2;
  extra_cycles(1);
}

void Sh3::BSR(uint32_t d) {
  s_.pr = s_.pc + 2;
  s_.delay = s_.ea = s_.pc + sext12(d) * 2 + 2;
  extra_cycles(1);
}

void Sh3::BSRF(uint32_t m) {
  s_.pr = s_.pc + 2;
  s_.delay = s_.pc + s_.r[m] + 2;
  extra_cycles(1);
}

void Sh3::BT(uint32_t d) {
  if ((s_.sr & SH_T) != 0) {
    s_.pc = s_.ea = s_.pc + sext8(d) * 2 + 2;
    extra_cycles(2);
  }
}

void Sh3::BTS(uint32_t d) {
  if ((s_.sr & SH_T) != 0) {
    s_.delay = s_.ea = s_.pc + sext8(d) * 2 + 2;
    extra_cycles(1);
  }
}

void Sh3::CLRMAC() {
  s_.mach = 0;
  s_.macl = 0;
}

void Sh3::CLRT() { s_.sr &= ~SH_T; }

void Sh3::CMPEQ(uint32_t m, uint32_t n) {
  if (s_.r[n] == s_.r[m])
    s_.sr |= SH_T;
  else
    s_.sr &= ~SH_T;
}

void Sh3::CMPGE(uint32_t m, uint32_t n) {
  if (static_cast<int32_t>(s_.r[n]) >= static_cast<int32_t>(s_.r[m]))
    s_.sr |= SH_T;
  else
    s_.sr &= ~SH_T;
}

void Sh3::CMPGT(uint32_t m, uint32_t n) {
  if (static_cast<int32_t>(s_.r[n]) > static_cast<int32_t>(s_.r[m]))
    s_.sr |= SH_T;
  else
    s_.sr &= ~SH_T;
}

void Sh3::CMPHI(uint32_t m, uint32_t n) {
  if (s_.r[n] > s_.r[m])
    s_.sr |= SH_T;
  else
    s_.sr &= ~SH_T;
}

void Sh3::CMPHS(uint32_t m, uint32_t n) {
  if (s_.r[n] >= s_.r[m])
    s_.sr |= SH_T;
  else
    s_.sr &= ~SH_T;
}

void Sh3::CMPPL(uint32_t n) {
  if (static_cast<int32_t>(s_.r[n]) > 0)
    s_.sr |= SH_T;
  else
    s_.sr &= ~SH_T;
}

void Sh3::CMPPZ(uint32_t n) {
  if (static_cast<int32_t>(s_.r[n]) >= 0)
    s_.sr |= SH_T;
  else
    s_.sr &= ~SH_T;
}

void Sh3::CMPSTR(uint32_t m, uint32_t n) {
  uint32_t temp = s_.r[n] ^ s_.r[m];
  uint8_t upper_byte = (temp >> 24) & 0xff;
  uint8_t mid_upper_byte = (temp >> 16) & 0xff;
  uint8_t mid_lower_byte = (temp >> 8) & 0xff;
  uint8_t lower_byte = temp & 0xff;
  if (upper_byte && mid_upper_byte && mid_lower_byte && lower_byte)
    s_.sr &= ~SH_T;
  else
    s_.sr |= SH_T;
}

void Sh3::CMPIM(uint32_t i) {
  uint32_t imm = sext8(i);
  if (s_.r[0] == imm)
    s_.sr |= SH_T;
  else
    s_.sr &= ~SH_T;
}

void Sh3::DIV0S(uint32_t m, uint32_t n) {
  if (!bit31(s_.r[n]))
    s_.sr &= ~SH_Q;
  else
    s_.sr |= SH_Q;
  if (!bit31(s_.r[m]))
    s_.sr &= ~SH_M;
  else
    s_.sr |= SH_M;
  if (bit31(s_.r[m] ^ s_.r[n]))
    s_.sr |= SH_T;
  else
    s_.sr &= ~SH_T;
}

void Sh3::DIV0U() { s_.sr &= ~(SH_M | SH_Q | SH_T); }

void Sh3::DIV1(uint32_t m, uint32_t n) {
  uint32_t old_q = s_.sr & SH_Q;
  if (0x80000000 & s_.r[n])
    s_.sr |= SH_Q;
  else
    s_.sr &= ~SH_Q;

  s_.r[n] = (s_.r[n] << 1) | (s_.sr & SH_T);

  if (!old_q) {
    if (!(s_.sr & SH_M)) {
      uint32_t tmp = s_.r[n];
      s_.r[n] -= s_.r[m];
      if (!(s_.sr & SH_Q)) {
        if (s_.r[n] > tmp)
          s_.sr |= SH_Q;
        else
          s_.sr &= ~SH_Q;
      } else {
        if (s_.r[n] > tmp)
          s_.sr &= ~SH_Q;
        else
          s_.sr |= SH_Q;
      }
    } else {
      uint32_t tmp = s_.r[n];
      s_.r[n] += s_.r[m];
      if (!(s_.sr & SH_Q)) {
        if (s_.r[n] < tmp)
          s_.sr &= ~SH_Q;
        else
          s_.sr |= SH_Q;
      } else {
        if (s_.r[n] < tmp)
          s_.sr |= SH_Q;
        else
          s_.sr &= ~SH_Q;
      }
    }
  } else {
    if (!(s_.sr & SH_M)) {
      uint32_t tmp = s_.r[n];
      s_.r[n] += s_.r[m];
      if (!(s_.sr & SH_Q)) {
        if (s_.r[n] < tmp)
          s_.sr |= SH_Q;
        else
          s_.sr &= ~SH_Q;
      } else {
        if (s_.r[n] < tmp)
          s_.sr &= ~SH_Q;
        else
          s_.sr |= SH_Q;
      }
    } else {
      uint32_t tmp = s_.r[n];
      s_.r[n] -= s_.r[m];
      if (!(s_.sr & SH_Q)) {
        if (s_.r[n] > tmp)
          s_.sr &= ~SH_Q;
        else
          s_.sr |= SH_Q;
      } else {
        if (s_.r[n] > tmp)
          s_.sr |= SH_Q;
        else
          s_.sr &= ~SH_Q;
      }
    }
  }

  uint32_t tmp = s_.sr & (SH_Q | SH_M);
  if (tmp == 0 || tmp == 0x300)  // if Q == M set T else clear T
    s_.sr |= SH_T;
  else
    s_.sr &= ~SH_T;
}

void Sh3::DMULS(uint32_t m, uint32_t n) {
  int32_t tempn = static_cast<int32_t>(s_.r[n]);
  int32_t tempm = static_cast<int32_t>(s_.r[m]);
  bool fnlml = bit31(static_cast<uint32_t>(tempn ^ tempm)) != 0;
  if (tempn < 0) tempn = static_cast<int32_t>(0u - static_cast<uint32_t>(tempn));
  if (tempm < 0) tempm = static_cast<int32_t>(0u - static_cast<uint32_t>(tempm));
  uint32_t rn_l = static_cast<uint32_t>(tempn) & 0x0000ffff;
  uint32_t rn_h = static_cast<uint32_t>(tempn) >> 16;
  uint32_t rm_l = static_cast<uint32_t>(tempm) & 0x0000ffff;
  uint32_t rm_h = static_cast<uint32_t>(tempm) >> 16;
  uint32_t temp0 = rm_l * rn_l;
  uint32_t temp1 = rm_h * rn_l;
  uint32_t temp2 = rm_l * rn_h;
  uint32_t temp3 = rm_h * rn_h;
  uint32_t res2 = 0;
  uint32_t res1 = temp1 + temp2;
  if (res1 < temp1) res2 += 0x00010000;
  temp1 = res1 << 16;
  uint32_t res0 = temp0 + temp1;
  if (res0 < temp0) res2++;
  res2 = res2 + (res1 >> 16) + temp3;
  if (fnlml) {
    res2 = ~res2;
    if (res0 == 0)
      res2++;
    else
      res0 = (~res0) + 1;
  }
  s_.mach = res2;
  s_.macl = res0;
  extra_cycles(1);
}

void Sh3::DMULU(uint32_t m, uint32_t n) {
  uint32_t rn_l = s_.r[n] & 0x0000ffff;
  uint32_t rn_h = s_.r[n] >> 16;
  uint32_t rm_l = s_.r[m] & 0x0000ffff;
  uint32_t rm_h = s_.r[m] >> 16;
  uint32_t temp0 = rm_l * rn_l;
  uint32_t temp1 = rm_h * rn_l;
  uint32_t temp2 = rm_l * rn_h;
  uint32_t temp3 = rm_h * rn_h;
  uint32_t res2 = 0;
  uint32_t res1 = temp1 + temp2;
  if (res1 < temp1) res2 += 0x00010000;
  temp1 = res1 << 16;
  uint32_t res0 = temp0 + temp1;
  if (res0 < temp0) res2++;
  res2 = res2 + (res1 >> 16) + temp3;
  s_.mach = res2;
  s_.macl = res0;
  extra_cycles(1);
}

void Sh3::DT(uint32_t n) {
  s_.r[n]--;
  if (s_.r[n] == 0)
    s_.sr |= SH_T;
  else
    s_.sr &= ~SH_T;
}

void Sh3::EXTSB(uint32_t m, uint32_t n) { s_.r[n] = sext8(s_.r[m]); }
void Sh3::EXTSW(uint32_t m, uint32_t n) { s_.r[n] = sext16(s_.r[m]); }
void Sh3::EXTUB(uint32_t m, uint32_t n) { s_.r[n] = s_.r[m] & 0x000000ff; }
void Sh3::EXTUW(uint32_t m, uint32_t n) { s_.r[n] = s_.r[m] & 0x0000ffff; }

// MAME charges no extra cycle for JMP ("not in SH4 implementation?").
void Sh3::JMP(uint32_t m) { s_.delay = s_.ea = s_.r[m]; }

void Sh3::JSR(uint32_t m) {
  s_.pr = s_.pc + 2;
  s_.delay = s_.ea = s_.r[m];
  extra_cycles(1);
}

void Sh3::LDCGBR(uint32_t m) { s_.gbr = s_.r[m]; }
void Sh3::LDCVBR(uint32_t m) { s_.vbr = s_.r[m]; }

void Sh3::LDCMGBR(uint32_t m) {
  s_.ea = s_.r[m];
  s_.gbr = read_long(s_.ea);
  s_.r[m] += 4;
  extra_cycles(2);
}

void Sh3::LDCMVBR(uint32_t m) {
  s_.ea = s_.r[m];
  s_.vbr = read_long(s_.ea);
  s_.r[m] += 4;
  extra_cycles(2);
}

void Sh3::LDSMACH(uint32_t m) { s_.mach = s_.r[m]; }
void Sh3::LDSMACL(uint32_t m) { s_.macl = s_.r[m]; }
void Sh3::LDSPR(uint32_t m) { s_.pr = s_.r[m]; }

void Sh3::LDSMMACH(uint32_t m) {
  s_.ea = s_.r[m];
  s_.mach = read_long(s_.ea);
  s_.r[m] += 4;
}

void Sh3::LDSMMACL(uint32_t m) {
  s_.ea = s_.r[m];
  s_.macl = read_long(s_.ea);
  s_.r[m] += 4;
}

void Sh3::LDSMPR(uint32_t m) {
  s_.ea = s_.r[m];
  s_.pr = read_long(s_.ea);
  s_.r[m] += 4;
}

void Sh3::MAC_L(uint32_t m, uint32_t n) {
  int32_t tempn = static_cast<int32_t>(read_long(s_.r[n]));
  s_.r[n] += 4;
  int32_t tempm = static_cast<int32_t>(read_long(s_.r[m]));
  s_.r[m] += 4;
  bool fnlml = bit31(static_cast<uint32_t>(tempn ^ tempm)) != 0;
  if (tempn < 0) tempn = static_cast<int32_t>(0u - static_cast<uint32_t>(tempn));
  if (tempm < 0) tempm = static_cast<int32_t>(0u - static_cast<uint32_t>(tempm));
  uint32_t rn_l = static_cast<uint32_t>(tempn) & 0x0000ffff;
  uint32_t rn_h = static_cast<uint32_t>(tempn) >> 16;
  uint32_t rm_l = static_cast<uint32_t>(tempm) & 0x0000ffff;
  uint32_t rm_h = static_cast<uint32_t>(tempm) >> 16;
  uint32_t temp0 = rm_l * rn_l;
  uint32_t temp1 = rm_h * rn_l;
  uint32_t temp2 = rm_l * rn_h;
  uint32_t temp3 = rm_h * rn_h;
  uint32_t res2 = 0;
  uint32_t res1 = temp1 + temp2;
  if (res1 < temp1) res2 += 0x00010000;
  temp1 = res1 << 16;
  uint32_t res0 = temp0 + temp1;
  if (res0 < temp0) res2++;
  res2 = res2 + (res1 >> 16) + temp3;
  if (fnlml) {
    res2 = ~res2;
    if (res0 == 0)
      res2++;
    else
      res0 = (~res0) + 1;
  }
  if (s_.sr & SH_S) {
    res0 = s_.macl + res0;
    if (s_.macl > res0) res2++;
    res2 += s_.mach & 0x0000ffff;
    if (static_cast<int32_t>(res2) < 0 && res2 < 0xffff8000) {
      res2 = 0x00008000;
      res0 = 0x00000000;
    } else if (static_cast<int32_t>(res2) > 0 && res2 > 0x00007fff) {
      res2 = 0x00007fff;
      res0 = 0xffffffff;
    }
    s_.mach = res2;
    s_.macl = res0;
  } else {
    res0 = s_.macl + res0;
    if (s_.macl > res0) res2++;
    res2 += s_.mach;
    s_.mach = res2;
    s_.macl = res0;
  }
  extra_cycles(2);
}

void Sh3::MAC_W(uint32_t m, uint32_t n) {
  int32_t tempn = static_cast<int32_t>(static_cast<int16_t>(read_word(s_.r[n])));
  s_.r[n] += 2;
  int32_t tempm = static_cast<int32_t>(static_cast<int16_t>(read_word(s_.r[m])));
  s_.r[m] += 2;
  uint32_t templ = s_.macl;
  tempm = static_cast<int32_t>(static_cast<uint32_t>(tempm) * static_cast<uint32_t>(tempn));
  int32_t dest = static_cast<int32_t>(bit31(s_.macl));
  int32_t src = static_cast<int32_t>(bit31(static_cast<uint32_t>(tempm))) + dest;
  tempn = bit31(static_cast<uint32_t>(tempm)) ? -1 : 0;
  s_.macl += static_cast<uint32_t>(tempm);
  int32_t ans = static_cast<int32_t>(bit31(s_.macl)) + dest;
  if (s_.sr & SH_S) {
    if (ans == 1) {
      if (src == 0)
        s_.macl = 0x7fffffff;
      else if (src == 2)
        s_.macl = 0x80000000;
    }
  } else {
    s_.mach += static_cast<uint32_t>(tempn);
    if (templ > s_.macl) s_.mach += 1;
  }
  extra_cycles(2);
}

void Sh3::MOV(uint32_t m, uint32_t n) { s_.r[n] = s_.r[m]; }

void Sh3::MOVBS(uint32_t m, uint32_t n) {
  s_.ea = s_.r[n];
  write_byte(s_.ea, static_cast<uint8_t>(s_.r[m] & 0x000000ff));
}

void Sh3::MOVWS(uint32_t m, uint32_t n) {
  s_.ea = s_.r[n];
  write_word(s_.ea, static_cast<uint16_t>(s_.r[m] & 0x0000ffff));
}

void Sh3::MOVLS(uint32_t m, uint32_t n) {
  s_.ea = s_.r[n];
  write_long(s_.ea, s_.r[m]);
}

void Sh3::MOVBL(uint32_t m, uint32_t n) {
  s_.ea = s_.r[m];
  s_.r[n] = sext8(read_byte(s_.ea));
}

void Sh3::MOVWL(uint32_t m, uint32_t n) {
  s_.ea = s_.r[m];
  s_.r[n] = sext16(read_word(s_.ea));
}

void Sh3::MOVLL(uint32_t m, uint32_t n) {
  s_.ea = s_.r[m];
  s_.r[n] = read_long(s_.ea);
}

void Sh3::MOVBM(uint32_t m, uint32_t n) {
  uint8_t data = static_cast<uint8_t>(s_.r[m]);
  s_.r[n] -= 1;
  write_byte(s_.r[n], data);
}

void Sh3::MOVWM(uint32_t m, uint32_t n) {
  uint16_t data = static_cast<uint16_t>(s_.r[m]);
  s_.r[n] -= 2;
  write_word(s_.r[n], data);
}

void Sh3::MOVLM(uint32_t m, uint32_t n) {
  uint32_t data = s_.r[m];
  s_.r[n] -= 4;
  write_long(s_.r[n], data);
}

void Sh3::MOVBP(uint32_t m, uint32_t n) {
  s_.r[n] = sext8(read_byte(s_.r[m]));
  if (n != m) s_.r[m] += 1;
}

void Sh3::MOVWP(uint32_t m, uint32_t n) {
  s_.r[n] = sext16(read_word(s_.r[m]));
  if (n != m) s_.r[m] += 2;
}

void Sh3::MOVLP(uint32_t m, uint32_t n) {
  s_.r[n] = read_long(s_.r[m]);
  if (n != m) s_.r[m] += 4;
}

void Sh3::MOVBS0(uint32_t m, uint32_t n) {
  s_.ea = s_.r[n] + s_.r[0];
  write_byte(s_.ea, static_cast<uint8_t>(s_.r[m]));
}

void Sh3::MOVWS0(uint32_t m, uint32_t n) {
  s_.ea = s_.r[n] + s_.r[0];
  write_word(s_.ea, static_cast<uint16_t>(s_.r[m]));
}

void Sh3::MOVLS0(uint32_t m, uint32_t n) {
  s_.ea = s_.r[n] + s_.r[0];
  write_long(s_.ea, s_.r[m]);
}

void Sh3::MOVBL0(uint32_t m, uint32_t n) {
  s_.ea = s_.r[m] + s_.r[0];
  s_.r[n] = sext8(read_byte(s_.ea));
}

void Sh3::MOVWL0(uint32_t m, uint32_t n) {
  s_.ea = s_.r[m] + s_.r[0];
  s_.r[n] = sext16(read_word(s_.ea));
}

void Sh3::MOVLL0(uint32_t m, uint32_t n) {
  s_.ea = s_.r[m] + s_.r[0];
  s_.r[n] = read_long(s_.ea);
}

void Sh3::MOVI(uint32_t i, uint32_t n) { s_.r[n] = sext8(i); }

void Sh3::MOVWI(uint32_t d, uint32_t n) {
  uint32_t disp = d & 0xff;
  s_.ea = s_.pc + disp * 2 + 2;
  s_.r[n] = sext16(read_word(s_.ea));
}

void Sh3::MOVLI(uint32_t d, uint32_t n) {
  uint32_t disp = d & 0xff;
  s_.ea = ((s_.pc + 2) & ~3u) + disp * 4;
  s_.r[n] = read_long(s_.ea);
}

void Sh3::MOVBLG(uint32_t d) {
  s_.ea = s_.gbr + (d & 0xff);
  s_.r[0] = sext8(read_byte(s_.ea));
}

void Sh3::MOVWLG(uint32_t d) {
  s_.ea = s_.gbr + (d & 0xff) * 2;
  s_.r[0] = sext16(read_word(s_.ea));
}

void Sh3::MOVLLG(uint32_t d) {
  s_.ea = s_.gbr + (d & 0xff) * 4;
  s_.r[0] = read_long(s_.ea);
}

void Sh3::MOVBSG(uint32_t d) {
  s_.ea = s_.gbr + (d & 0xff);
  write_byte(s_.ea, static_cast<uint8_t>(s_.r[0]));
}

void Sh3::MOVWSG(uint32_t d) {
  s_.ea = s_.gbr + (d & 0xff) * 2;
  write_word(s_.ea, static_cast<uint16_t>(s_.r[0]));
}

void Sh3::MOVLSG(uint32_t d) {
  s_.ea = s_.gbr + (d & 0xff) * 4;
  write_long(s_.ea, s_.r[0]);
}

void Sh3::MOVBS4(uint32_t d, uint32_t n) {
  s_.ea = s_.r[n] + (d & 0x0f);
  write_byte(s_.ea, static_cast<uint8_t>(s_.r[0]));
}

void Sh3::MOVWS4(uint32_t d, uint32_t n) {
  s_.ea = s_.r[n] + (d & 0x0f) * 2;
  write_word(s_.ea, static_cast<uint16_t>(s_.r[0]));
}

void Sh3::MOVLS4(uint32_t m, uint32_t d, uint32_t n) {
  s_.ea = s_.r[n] + (d & 0x0f) * 4;
  write_long(s_.ea, s_.r[m]);
}

void Sh3::MOVBL4(uint32_t m, uint32_t d) {
  s_.ea = s_.r[m] + (d & 0x0f);
  s_.r[0] = sext8(read_byte(s_.ea));
}

void Sh3::MOVWL4(uint32_t m, uint32_t d) {
  s_.ea = s_.r[m] + (d & 0x0f) * 2;
  s_.r[0] = sext16(read_word(s_.ea));
}

void Sh3::MOVLL4(uint32_t m, uint32_t d, uint32_t n) {
  s_.ea = s_.r[m] + (d & 0x0f) * 4;
  s_.r[n] = read_long(s_.ea);
}

void Sh3::MOVA(uint32_t d) {
  s_.ea = ((s_.pc + 2) & ~3u) + (d & 0xff) * 4;
  s_.r[0] = s_.ea;
}

void Sh3::MOVT(uint32_t n) { s_.r[n] = s_.sr & SH_T; }

void Sh3::MULL(uint32_t m, uint32_t n) {
  s_.macl = s_.r[n] * s_.r[m];
  extra_cycles(1);
}

void Sh3::MULS(uint32_t m, uint32_t n) {
  s_.macl = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(s_.r[n])) *
                                  static_cast<int32_t>(static_cast<int16_t>(s_.r[m])));
}

void Sh3::MULU(uint32_t m, uint32_t n) {
  s_.macl = static_cast<uint32_t>(static_cast<uint16_t>(s_.r[n])) * static_cast<uint16_t>(s_.r[m]);
}

void Sh3::NEG(uint32_t m, uint32_t n) { s_.r[n] = 0 - s_.r[m]; }

void Sh3::NEGC(uint32_t m, uint32_t n) {
  uint32_t temp = s_.r[m];
  s_.r[n] = 0u - temp - (s_.sr & SH_T);
  if (temp || (s_.sr & SH_T))
    s_.sr |= SH_T;
  else
    s_.sr &= ~SH_T;
}

void Sh3::NOT(uint32_t m, uint32_t n) { s_.r[n] = ~s_.r[m]; }
void Sh3::OR(uint32_t m, uint32_t n) { s_.r[n] |= s_.r[m]; }

// MAME charges OR #imm,R0 two extra cycles, and OR.B #imm,@(R0,GBR) none.
void Sh3::ORI(uint32_t i) {
  s_.r[0] |= i;
  extra_cycles(2);
}

void Sh3::ORM(uint32_t i) {
  s_.ea = s_.gbr + s_.r[0];
  write_byte(s_.ea, static_cast<uint8_t>(read_byte(s_.ea) | static_cast<uint8_t>(i)));
}

void Sh3::ROTCL(uint32_t n) {
  uint32_t temp = (s_.r[n] >> 31) & SH_T;
  s_.r[n] = (s_.r[n] << 1) | (s_.sr & SH_T);
  s_.sr = (s_.sr & ~SH_T) | temp;
}

void Sh3::ROTCR(uint32_t n) {
  uint32_t temp = (s_.sr & SH_T) << 31;
  if (s_.r[n] & SH_T)
    s_.sr |= SH_T;
  else
    s_.sr &= ~SH_T;
  s_.r[n] = (s_.r[n] >> 1) | temp;
}

void Sh3::ROTL(uint32_t n) {
  s_.sr = (s_.sr & ~SH_T) | ((s_.r[n] >> 31) & SH_T);
  s_.r[n] = (s_.r[n] << 1) | (s_.r[n] >> 31);
}

void Sh3::ROTR(uint32_t n) {
  s_.sr = (s_.sr & ~SH_T) | (s_.r[n] & SH_T);
  s_.r[n] = (s_.r[n] >> 1) | (s_.r[n] << 31);
}

void Sh3::RTS() {
  s_.delay = s_.ea = s_.pr;
  extra_cycles(1);
}

void Sh3::SETT() { s_.sr |= SH_T; }

void Sh3::SHAL(uint32_t n) {
  s_.sr = (s_.sr & ~SH_T) | ((s_.r[n] >> 31) & SH_T);
  s_.r[n] <<= 1;
}

void Sh3::SHAR(uint32_t n) {
  s_.sr = (s_.sr & ~SH_T) | (s_.r[n] & SH_T);
  s_.r[n] = static_cast<uint32_t>(static_cast<int32_t>(s_.r[n]) >> 1);
}

void Sh3::SHLL(uint32_t n) {
  s_.sr = (s_.sr & ~SH_T) | ((s_.r[n] >> 31) & SH_T);
  s_.r[n] <<= 1;
}

void Sh3::SHLR(uint32_t n) {
  s_.sr = (s_.sr & ~SH_T) | (s_.r[n] & SH_T);
  s_.r[n] >>= 1;
}

void Sh3::SLEEP() {
  // 0 = normal mode, 1 = enters into power-down mode, 2 = go out the power-down mode after an exception
  if (s_.sleep_mode != 2) s_.pc -= 2;
  extra_cycles(2);
  if (s_.sleep_mode == 0)
    s_.sleep_mode = 1;
  else if (s_.sleep_mode == 2)
    s_.sleep_mode = 0;
}

void Sh3::STCMSR(uint32_t n) {
  s_.r[n] -= 4;
  s_.ea = s_.r[n];
  write_long(s_.ea, s_.sr);
  extra_cycles(1);
}

void Sh3::STCMGBR(uint32_t n) {
  s_.r[n] -= 4;
  s_.ea = s_.r[n];
  write_long(s_.ea, s_.gbr);
  extra_cycles(1);
}

void Sh3::STCMVBR(uint32_t n) {
  s_.r[n] -= 4;
  s_.ea = s_.r[n];
  write_long(s_.ea, s_.vbr);
  extra_cycles(1);
}

void Sh3::STSMMACH(uint32_t n) {
  s_.r[n] -= 4;
  s_.ea = s_.r[n];
  write_long(s_.ea, s_.mach);
}

void Sh3::STSMMACL(uint32_t n) {
  s_.r[n] -= 4;
  s_.ea = s_.r[n];
  write_long(s_.ea, s_.macl);
}

void Sh3::STSMPR(uint32_t n) {
  s_.r[n] -= 4;
  s_.ea = s_.r[n];
  write_long(s_.ea, s_.pr);
}

void Sh3::SUB(uint32_t m, uint32_t n) { s_.r[n] -= s_.r[m]; }

void Sh3::SUBC(uint32_t m, uint32_t n) {
  uint32_t tmp1 = s_.r[n] - s_.r[m];
  uint32_t tmp0 = s_.r[n];
  s_.r[n] = tmp1 - (s_.sr & SH_T);
  if (tmp0 < tmp1)
    s_.sr |= SH_T;
  else
    s_.sr &= ~SH_T;
  if (tmp1 < s_.r[n]) s_.sr |= SH_T;
}

void Sh3::SUBV(uint32_t m, uint32_t n) {
  int32_t dest = static_cast<int32_t>(bit31(s_.r[n]));
  int32_t src = static_cast<int32_t>(bit31(s_.r[m]));
  src += dest;
  s_.r[n] -= s_.r[m];
  int32_t ans = static_cast<int32_t>(bit31(s_.r[n]));
  ans += dest;
  if (src == 1 && ans == 1)
    s_.sr |= SH_T;
  else
    s_.sr &= ~SH_T;
}

void Sh3::SWAPB(uint32_t m, uint32_t n) {
  uint32_t temp = s_.r[m] & 0xffff0000;
  temp |= (s_.r[m] & 0x000000ff) << 8;
  s_.r[n] = static_cast<uint8_t>(s_.r[m] >> 8);
  s_.r[n] = s_.r[n] | temp;
}

void Sh3::SWAPW(uint32_t m, uint32_t n) {
  uint32_t temp = s_.r[m] >> 16;
  s_.r[n] = (s_.r[m] << 16) | temp;
}

void Sh3::TAS(uint32_t n) {
  s_.ea = s_.r[n];
  uint32_t temp = read_byte(s_.ea);
  if (temp == 0)
    s_.sr |= SH_T;
  else
    s_.sr &= ~SH_T;
  temp |= 0x80;
  write_byte(s_.ea, static_cast<uint8_t>(temp));
  extra_cycles(3);
}

void Sh3::TST(uint32_t m, uint32_t n) {
  if ((s_.r[n] & s_.r[m]) == 0)
    s_.sr |= SH_T;
  else
    s_.sr &= ~SH_T;
}

void Sh3::TSTI(uint32_t i) {
  if (((i & 0xff) & s_.r[0]) == 0)
    s_.sr |= SH_T;
  else
    s_.sr &= ~SH_T;
}

void Sh3::TSTM(uint32_t i) {
  uint32_t imm = i & 0xff;
  s_.ea = s_.gbr + s_.r[0];
  if ((imm & read_byte(s_.ea)) == 0)
    s_.sr |= SH_T;
  else
    s_.sr &= ~SH_T;
  extra_cycles(2);
}

void Sh3::XOR(uint32_t m, uint32_t n) { s_.r[n] ^= s_.r[m]; }
void Sh3::XORI(uint32_t i) { s_.r[0] ^= i & 0x000000ff; }

void Sh3::XORM(uint32_t i) {
  s_.ea = s_.gbr + s_.r[0];
  write_byte(s_.ea, static_cast<uint8_t>(read_byte(s_.ea) ^ static_cast<uint8_t>(i)));
  extra_cycles(2);
}

void Sh3::XTRCT(uint32_t m, uint32_t n) { s_.r[n] = (s_.r[n] >> 16) | (s_.r[m] << 16); }

// ---- SH-3/SH-4 instructions (sh4.cpp) ----

void Sh3::LDCSR(uint16_t opcode) {
  // important to store the value now so that it doesn't get affected by the bank change
  uint32_t reg = s_.r[REG_N(opcode)];
  if ((s_.r[REG_N(opcode)] & sRB) != (s_.sr & sRB)) change_register_bank(s_.r[REG_N(opcode)] & sRB ? 1 : 0);
  s_.sr = reg & SH34_FLAGS;
  exception_recompute();
}

void Sh3::LDCMSR(uint16_t opcode) {
  uint32_t old = s_.sr;
  s_.ea = s_.r[REG_N(opcode)];
  s_.sr = read_long(s_.ea) & SH34_FLAGS;
  if ((old & sRB) != (s_.sr & sRB)) change_register_bank(s_.sr & sRB ? 1 : 0);
  s_.r[REG_N(opcode)] += 4;
  extra_cycles(2);
  exception_recompute();
}

void Sh3::RTE() {
  s_.delay = s_.ea = s_.spc;
  if ((s_.ssr & sRB) != (s_.sr & sRB)) change_register_bank(s_.ssr & sRB ? 1 : 0);
  s_.sr = s_.ssr;
  extra_cycles(1);
  exception_recompute();
}

void Sh3::TRAPA(uint32_t i) {
  uint32_t imm = i & 0xff;
  tra_ = imm << 2;
  s_.ssr = s_.sr;
  s_.spc = s_.pc;
  s_.sgr = s_.r[15];
  s_.sr |= MD;
  if (!(s_.sr & sRB)) change_register_bank(1);
  s_.sr |= sRB;
  s_.sr |= BL;
  exception_recompute();
  expevt_ = 0x00000160;
  s_.pc = s_.vbr + 0x00000100;
  extra_cycles(7);
}

void Sh3::STCRBANK(uint16_t opcode) {
  s_.r[REG_N(opcode)] = s_.rbnk[s_.sr & sRB ? 0 : 1][REG_M(opcode) & 7];
}

void Sh3::STCMRBANK(uint16_t opcode) {
  uint32_t n = REG_N(opcode);
  s_.r[n] -= 4;
  s_.ea = s_.r[n];
  write_long(s_.ea, s_.rbnk[s_.sr & sRB ? 0 : 1][REG_M(opcode) & 7]);
  extra_cycles(1);
}

void Sh3::LDCRBANK(uint16_t opcode) {
  s_.rbnk[s_.sr & sRB ? 0 : 1][REG_M(opcode) & 7] = s_.r[REG_N(opcode)];
}

void Sh3::LDCMRBANK(uint16_t opcode) {
  uint32_t n = REG_N(opcode);
  s_.ea = s_.r[n];
  s_.rbnk[s_.sr & sRB ? 0 : 1][REG_M(opcode) & 7] = read_long(s_.ea);
  s_.r[n] += 4;
}

void Sh3::SHAD(uint16_t opcode) {
  uint32_t m = REG_M(opcode);
  uint32_t n = REG_N(opcode);
  if ((s_.r[m] & 0x80000000) == 0)
    s_.r[n] = s_.r[n] << (s_.r[m] & 0x1F);
  else if ((s_.r[m] & 0x1F) == 0)
    s_.r[n] = (s_.r[n] & 0x80000000) == 0 ? 0 : 0xFFFFFFFF;
  else
    s_.r[n] = static_cast<uint32_t>(static_cast<int32_t>(s_.r[n]) >> ((~s_.r[m] & 0x1F) + 1));
}

void Sh3::SHLD(uint16_t opcode) {
  uint32_t m = REG_M(opcode);
  uint32_t n = REG_N(opcode);
  if ((s_.r[m] & 0x80000000) == 0)
    s_.r[n] = s_.r[n] << (s_.r[m] & 0x1F);
  else if ((s_.r[m] & 0x1F) == 0)
    s_.r[n] = 0;
  else
    s_.r[n] = s_.r[n] >> ((~s_.r[m] & 0x1F) + 1);
}

// ---- Dispatch (sh.cpp and sh4.cpp): the decode is at the top of this file ----

IBARA_INLINE_SHARED void Sh3::execute_one(uint16_t opcode) { execute_op(kOpTable.op[opcode], opcode); }

IBARA_INLINE void Sh3::execute_op(uint32_t op, uint16_t opcode) {
  const uint32_t m = REG_M(opcode), n = REG_N(opcode);
  const uint32_t i8 = opcode & 0xff, d4 = opcode & 0x0f;
  switch (static_cast<Op>(op)) {
    case kNop: break;
    case kUnimplemented: report_unimplemented(opcode); break;
    // group 0
    case kStcRbank: STCRBANK(opcode); break;
    case kStcSsr: s_.r[n] = s_.ssr; break;  // STC SSR,Rn
    case kStcSpc: s_.r[n] = s_.spc; break;  // STC SPC,Rn
    case kPref:  // PREF @Rn: MAME stops with a fatal error for an SH-3 in 0xE0000000-0xE3FFFFFF
      if (s_.r[n] >= 0xE0000000 && s_.r[n] <= 0xE3FFFFFF) report_unimplemented(opcode);
      break;
    case kMovcaL:  // MOVCA.L R0,@Rn
      s_.ea = s_.r[n];
      write_long(s_.ea, s_.r[0]);
      break;
    case kClrs: s_.sr &= ~SH_S; break;
    case kSets: s_.sr |= SH_S; break;
    case kStcSgr: s_.r[n] = s_.sgr; break;  // STC SGR,Rn
    case kStcDbr: s_.r[n] = s_.dbr; break;  // STC DBR,Rn
    case kStcSr: s_.r[n] = s_.sr; break;    // STC SR,Rn
    case kBsrf: BSRF(n); break;
    case kMovbs0: MOVBS0(m, n); break;
    case kMovws0: MOVWS0(m, n); break;
    case kMovls0: MOVLS0(m, n); break;
    case kMull: MULL(m, n); break;
    case kClrt: CLRT(); break;
    case kStsMach: s_.r[n] = s_.mach; break;  // STS MACH,Rn
    case kRts: RTS(); break;
    case kMovbl0: MOVBL0(m, n); break;
    case kMovwl0: MOVWL0(m, n); break;
    case kMovll0: MOVLL0(m, n); break;
    case kMacL: MAC_L(m, n); break;
    case kStcGbr: s_.r[n] = s_.gbr; break;  // STC GBR,Rn
    case kSett: SETT(); break;
    case kDiv0u: DIV0U(); break;
    case kStsMacl: s_.r[n] = s_.macl; break;  // STS MACL,Rn
    case kSleep: SLEEP(); break;
    case kStcVbr: s_.r[n] = s_.vbr; break;  // STC VBR,Rn
    case kBraf: BRAF(n); break;
    case kClrmac: CLRMAC(); break;
    case kMovt: MOVT(n); break;
    case kStsPr: s_.r[n] = s_.pr; break;  // STS PR,Rn
    case kRte: RTE(); break;
    // groups 1, 5, 7, 9-11, 13, 14
    case kMovls4: MOVLS4(m, d4, n); break;
    case kMovll4: MOVLL4(m, d4, n); break;
    case kAddi: ADDI(i8, n); break;
    case kMovwi: MOVWI(i8, n); break;
    case kBra: BRA(opcode & 0xfff); break;
    case kBsr: BSR(opcode & 0xfff); break;
    case kMovli: MOVLI(i8, n); break;
    case kMovi: MOVI(i8, n); break;
    // group 2
    case kMovbs: MOVBS(m, n); break;
    case kMovws: MOVWS(m, n); break;
    case kMovls: MOVLS(m, n); break;
    case kMovbm: MOVBM(m, n); break;
    case kMovwm: MOVWM(m, n); break;
    case kMovlm: MOVLM(m, n); break;
    case kDiv0s: DIV0S(m, n); break;
    case kTst: TST(m, n); break;
    case kAnd: AND(m, n); break;
    case kXor: XOR(m, n); break;
    case kOr: OR(m, n); break;
    case kCmpstr: CMPSTR(m, n); break;
    case kXtrct: XTRCT(m, n); break;
    case kMulu: MULU(m, n); break;
    case kMuls: MULS(m, n); break;
    // group 3
    case kCmpeq: CMPEQ(m, n); break;
    case kCmphs: CMPHS(m, n); break;
    case kCmpge: CMPGE(m, n); break;
    case kDiv1: DIV1(m, n); break;
    case kDmulu: DMULU(m, n); break;
    case kCmphi: CMPHI(m, n); break;
    case kCmpgt: CMPGT(m, n); break;
    case kSub: SUB(m, n); break;
    case kSubc: SUBC(m, n); break;
    case kSubv: SUBV(m, n); break;
    case kAdd: ADD(m, n); break;
    case kDmuls: DMULS(m, n); break;
    case kAddc: ADDC(m, n); break;
    case kAddv: ADDV(m, n); break;
    // group 4
    case kShad: SHAD(opcode); break;
    case kShld: SHLD(opcode); break;
    case kLdcRbank: LDCRBANK(opcode); break;
    case kStcmRbank: STCMRBANK(opcode); break;
    case kLdcmRbank: LDCMRBANK(opcode); break;
    case kStcmSgr:  // STC.L SGR,@-Rn
      s_.r[n] -= 4;
      s_.ea = s_.r[n];
      write_long(s_.ea, s_.sgr);
      break;
    case kStcmSsr:  // STC.L SSR,@-Rn
      s_.r[n] -= 4;
      s_.ea = s_.r[n];
      write_long(s_.ea, s_.ssr);
      break;
    case kLdcmSsr:  // LDC.L @Rn+,SSR
      s_.ea = s_.r[n];
      s_.ssr = read_long(s_.ea);
      s_.r[n] += 4;
      break;
    case kLdcSsr: s_.ssr = s_.r[n]; break;  // LDC Rn,SSR
    case kStcmSpc:                          // STC.L SPC,@-Rn
      s_.r[n] -= 4;
      s_.ea = s_.r[n];
      write_long(s_.ea, s_.spc);
      break;
    case kLdcmSpc:  // LDC.L @Rn+,SPC
      s_.ea = s_.r[n];
      s_.spc = read_long(s_.ea);
      s_.r[n] += 4;
      break;
    case kLdcSpc: s_.spc = s_.r[n]; break;  // LDC Rn,SPC
    case kStcmDbr:                          // STC.L DBR,@-Rn
      s_.r[n] -= 4;
      s_.ea = s_.r[n];
      write_long(s_.ea, s_.dbr);
      break;
    case kLdcmDbr:  // LDC.L @Rn+,DBR
      s_.ea = s_.r[n];
      s_.dbr = read_long(s_.ea);
      s_.r[n] += 4;
      break;
    case kLdcDbr: s_.dbr = s_.r[n]; break;  // LDC Rn,DBR
    case kShll: SHLL(n); break;
    case kShlr: SHLR(n); break;
    case kStsmMach: STSMMACH(n); break;
    case kStcmSr: STCMSR(n); break;
    case kRotl: ROTL(n); break;
    case kRotr: ROTR(n); break;
    case kLdsmMach: LDSMMACH(n); break;
    case kLdcmSr: LDCMSR(opcode); break;
    case kShll2: s_.r[n] <<= 2; break;  // SHLL2
    case kShlr2: s_.r[n] >>= 2; break;  // SHLR2
    case kLdsMach: LDSMACH(n); break;
    case kJsr: JSR(n); break;
    case kLdcSr: LDCSR(opcode); break;
    case kMacW: MAC_W(m, n); break;
    case kDt: DT(n); break;
    case kCmppz: CMPPZ(n); break;
    case kStsmMacl: STSMMACL(n); break;
    case kStcmGbr: STCMGBR(n); break;
    case kCmppl: CMPPL(n); break;
    case kLdsmMacl: LDSMMACL(n); break;
    case kLdcmGbr: LDCMGBR(n); break;
    case kShll8: s_.r[n] <<= 8; break;  // SHLL8
    case kShlr8: s_.r[n] >>= 8; break;  // SHLR8
    case kLdsMacl: LDSMACL(n); break;
    case kTas: TAS(n); break;
    case kLdcGbr: LDCGBR(n); break;
    case kShal: SHAL(n); break;
    case kShar: SHAR(n); break;
    case kStsmPr: STSMPR(n); break;
    case kStcmVbr: STCMVBR(n); break;
    case kRotcl: ROTCL(n); break;
    case kRotcr: ROTCR(n); break;
    case kLdsmPr: LDSMPR(n); break;
    case kLdcmVbr: LDCMVBR(n); break;
    case kShll16: s_.r[n] <<= 16; break;  // SHLL16
    case kShlr16: s_.r[n] >>= 16; break;  // SHLR16
    case kLdsPr: LDSPR(n); break;
    case kJmp: JMP(n); break;
    case kLdcVbr: LDCVBR(n); break;
    // group 6
    case kMovbl: MOVBL(m, n); break;
    case kMovwl: MOVWL(m, n); break;
    case kMovll: MOVLL(m, n); break;
    case kMov: MOV(m, n); break;
    case kMovbp: MOVBP(m, n); break;
    case kMovwp: MOVWP(m, n); break;
    case kMovlp: MOVLP(m, n); break;
    case kNot: NOT(m, n); break;
    case kSwapb: SWAPB(m, n); break;
    case kSwapw: SWAPW(m, n); break;
    case kNegc: NEGC(m, n); break;
    case kNeg: NEG(m, n); break;
    case kExtub: EXTUB(m, n); break;
    case kExtuw: EXTUW(m, n); break;
    case kExtsb: EXTSB(m, n); break;
    case kExtsw: EXTSW(m, n); break;
    // group 8: the register is in the Rm field
    case kMovbs4: MOVBS4(d4, m); break;
    case kMovws4: MOVWS4(d4, m); break;
    case kMovbl4: MOVBL4(m, d4); break;
    case kMovwl4: MOVWL4(m, d4); break;
    case kCmpim: CMPIM(i8); break;
    case kBt: BT(i8); break;
    case kBf: BF(i8); break;
    case kBts: BTS(i8); break;
    case kBfs: BFS(i8); break;
    // group 12
    case kMovbsg: MOVBSG(i8); break;
    case kMovwsg: MOVWSG(i8); break;
    case kMovlsg: MOVLSG(i8); break;
    case kTrapa: TRAPA(i8); break;
    case kMovblg: MOVBLG(i8); break;
    case kMovwlg: MOVWLG(i8); break;
    case kMovllg: MOVLLG(i8); break;
    case kMova: MOVA(i8); break;
    case kTsti: TSTI(i8); break;
    case kAndi: ANDI(i8); break;
    case kXori: XORI(i8); break;
    case kOri: ORI(i8); break;
    case kTstm: TSTM(i8); break;
    case kAndm: ANDM(i8); break;
    case kXorm: XORM(i8); break;
    case kOrm: ORM(i8); break;
    default: break;
  }
}

}  // namespace ibara
