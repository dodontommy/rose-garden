// The program ibara-recomp-check --forms runs (every_form.h): made here, from opcodes written out, no ROM bytes.
#include "every_form.h"

#include <cstdio>
#include <cstring>
#include <set>
#include <vector>

#include "sh3_access.h"
#include "sh3_asm.h"

namespace ibara::recomp {
namespace {

using A = Sh3Access;

// Where it lies in work RAM (offsets), high, above written_over.cpp's programs, where nothing at reset is.
constexpr uint32_t kCode = 0x740000, kCodeSize = 0x20000;        // the loop, then the pieces
constexpr uint32_t kScratch = 0x760000, kScratchSize = 0x1000;   // what the pieces read and write
constexpr uint32_t kValues = 0x761000;                           // the pass's 16 words
constexpr uint32_t kState = 0x761100;  // +0 the next piece's table entry, +4 the generator, +8 passes begun
constexpr uint32_t kTable = 0x762000, kTableSize = 0x4000;       // each piece's address, then 0
constexpr uint32_t kP1 = 0x8C000000, kP2 = 0xAC000000;           // work RAM cached (as the games run) and uncached
constexpr int kVariants = 4;   // pieces of each form, each with other registers and immediates
constexpr int kMixPieces = 16;  // long pieces of random register-only instructions
constexpr int kMixLength = 40;

// What a register is to a piece.
enum Role : uint8_t {
  kNo,     // not an operand
  kData,   // one of the pass's words
  kIndex,  // R0 as an index beside a base register: 0 to 252, a multiple of 4
  kAddr,   // an address in the scratch area, a multiple of 4
  kBank,   // (m field only) a bank register's number, 8 + 0..7
};
enum Imm : uint8_t { kNone, kImm8, kDisp4, kDisp8, kPcWord, kPcLong, kMova };
enum : uint8_t {
  kAlu = 1,    // registers only: no memory, no branch, PR left alone (a delay slot's, a long piece's)
  kNotN0 = 2,  // the n field is not R0 (R0 is the index beside it)
  kNotM0 = 4,  // the m field is not R0
  kGbr = 8,    // GBR points into the scratch area first
  kDiv = 16,   // DIV0S or DIV0U first, then the form 1 to 8 times
  kMac = 32,   // SETS or CLRS first
};

struct Form {
  const char *name;
  uint16_t op;
  Role n, m, r0;
  Imm imm;
  uint8_t flags;
};

// Every SH-3 integer instruction but those that end a block before it is run (RTE, TRAPA, SLEEP, LDC to SR, MAME's
// illegal opcodes), LDTLB, PREF and MOVCA.L (the MMU and the cache's own), the FPU's and the branches (pieces of their
// own, below). The translator's own list: translator.cpp, `body`; those it hands to the interpreter are here too.
constexpr Form kForms[] = {
    {"STC SR,Rn", 0x0002, kData, kNo, kNo, kNone, kAlu},
    {"STC GBR,Rn", 0x0012, kData, kNo, kNo, kNone, kAlu},
    {"STC VBR,Rn", 0x0022, kData, kNo, kNo, kNone, kAlu},
    {"STC SSR,Rn", 0x0032, kData, kNo, kNo, kNone, kAlu},
    {"STC SPC,Rn", 0x0042, kData, kNo, kNo, kNone, kAlu},
    {"STC SGR,Rn", 0x003A, kData, kNo, kNo, kNone, kAlu},
    {"STC DBR,Rn", 0x00FA, kData, kNo, kNo, kNone, kAlu},
    {"STC Rm_BANK,Rn", 0x0002, kData, kBank, kNo, kNone, 0},
    {"MOV.B Rm,@(R0,Rn)", 0x0004, kAddr, kData, kIndex, kNone, kNotN0},
    {"MOV.W Rm,@(R0,Rn)", 0x0005, kAddr, kData, kIndex, kNone, kNotN0},
    {"MOV.L Rm,@(R0,Rn)", 0x0006, kAddr, kData, kIndex, kNone, kNotN0},
    {"MUL.L Rm,Rn", 0x0007, kData, kData, kNo, kNone, kAlu},
    {"CLRT", 0x0008, kNo, kNo, kNo, kNone, kAlu},
    {"NOP", 0x0009, kNo, kNo, kNo, kNone, kAlu},
    {"STS MACH,Rn", 0x000A, kData, kNo, kNo, kNone, kAlu},
    {"MOV.B @(R0,Rm),Rn", 0x000C, kData, kAddr, kIndex, kNone, kNotM0},
    {"MOV.W @(R0,Rm),Rn", 0x000D, kData, kAddr, kIndex, kNone, kNotM0},
    {"MOV.L @(R0,Rm),Rn", 0x000E, kData, kAddr, kIndex, kNone, kNotM0},
    {"MAC.L @Rm+,@Rn+", 0x000F, kAddr, kAddr, kNo, kNone, kMac},
    {"SETT", 0x0018, kNo, kNo, kNo, kNone, kAlu},
    {"DIV0U", 0x0019, kNo, kNo, kNo, kNone, kAlu},
    {"STS MACL,Rn", 0x001A, kData, kNo, kNo, kNone, kAlu},
    {"CLRMAC", 0x0028, kNo, kNo, kNo, kNone, kAlu},
    {"MOVT Rn", 0x0029, kData, kNo, kNo, kNone, kAlu},
    {"STS PR,Rn", 0x002A, kData, kNo, kNo, kNone, kAlu},
    {"CLRS", 0x0048, kNo, kNo, kNo, kNone, 0},
    {"SETS", 0x0058, kNo, kNo, kNo, kNone, 0},
    {"OCBI @Rn", 0x0093, kAddr, kNo, kNo, kNone, 0},
    {"OCBP @Rn", 0x00A3, kAddr, kNo, kNo, kNone, 0},
    {"OCBWB @Rn", 0x00B3, kAddr, kNo, kNo, kNone, 0},
    {"MOV.L Rm,@(disp,Rn)", 0x1000, kAddr, kData, kNo, kDisp4, 0},
    {"MOV.B Rm,@Rn", 0x2000, kAddr, kData, kNo, kNone, 0},
    {"MOV.W Rm,@Rn", 0x2001, kAddr, kData, kNo, kNone, 0},
    {"MOV.L Rm,@Rn", 0x2002, kAddr, kData, kNo, kNone, 0},
    {"MOV.B Rm,@-Rn", 0x2004, kAddr, kData, kNo, kNone, 0},
    {"MOV.W Rm,@-Rn", 0x2005, kAddr, kData, kNo, kNone, 0},
    {"MOV.L Rm,@-Rn", 0x2006, kAddr, kData, kNo, kNone, 0},
    {"DIV0S Rm,Rn", 0x2007, kData, kData, kNo, kNone, kAlu},
    {"TST Rm,Rn", 0x2008, kData, kData, kNo, kNone, kAlu},
    {"AND Rm,Rn", 0x2009, kData, kData, kNo, kNone, kAlu},
    {"XOR Rm,Rn", 0x200A, kData, kData, kNo, kNone, kAlu},
    {"OR Rm,Rn", 0x200B, kData, kData, kNo, kNone, kAlu},
    {"CMP/STR Rm,Rn", 0x200C, kData, kData, kNo, kNone, kAlu},
    {"XTRCT Rm,Rn", 0x200D, kData, kData, kNo, kNone, kAlu},
    {"MULU.W Rm,Rn", 0x200E, kData, kData, kNo, kNone, kAlu},
    {"MULS.W Rm,Rn", 0x200F, kData, kData, kNo, kNone, kAlu},
    {"CMP/EQ Rm,Rn", 0x3000, kData, kData, kNo, kNone, kAlu},
    {"CMP/HS Rm,Rn", 0x3002, kData, kData, kNo, kNone, kAlu},
    {"CMP/GE Rm,Rn", 0x3003, kData, kData, kNo, kNone, kAlu},
    {"DIV1 Rm,Rn", 0x3004, kData, kData, kNo, kNone, kAlu | kDiv},
    {"DMULU.L Rm,Rn", 0x3005, kData, kData, kNo, kNone, kAlu},
    {"CMP/HI Rm,Rn", 0x3006, kData, kData, kNo, kNone, kAlu},
    {"CMP/GT Rm,Rn", 0x3007, kData, kData, kNo, kNone, kAlu},
    {"SUB Rm,Rn", 0x3008, kData, kData, kNo, kNone, kAlu},
    {"SUBC Rm,Rn", 0x300A, kData, kData, kNo, kNone, kAlu},
    {"SUBV Rm,Rn", 0x300B, kData, kData, kNo, kNone, kAlu},
    {"ADD Rm,Rn", 0x300C, kData, kData, kNo, kNone, kAlu},
    {"DMULS.L Rm,Rn", 0x300D, kData, kData, kNo, kNone, kAlu},
    {"ADDC Rm,Rn", 0x300E, kData, kData, kNo, kNone, kAlu},
    {"ADDV Rm,Rn", 0x300F, kData, kData, kNo, kNone, kAlu},
    {"SHLL Rn", 0x4000, kData, kNo, kNo, kNone, kAlu},
    {"SHLR Rn", 0x4001, kData, kNo, kNo, kNone, kAlu},
    {"STS.L MACH,@-Rn", 0x4002, kAddr, kNo, kNo, kNone, 0},
    {"STC.L SR,@-Rn", 0x4003, kAddr, kNo, kNo, kNone, 0},
    {"ROTL Rn", 0x4004, kData, kNo, kNo, kNone, kAlu},
    {"ROTR Rn", 0x4005, kData, kNo, kNo, kNone, kAlu},
    {"LDS.L @Rm+,MACH", 0x4006, kAddr, kNo, kNo, kNone, 0},
    {"SHLL2 Rn", 0x4008, kData, kNo, kNo, kNone, kAlu},
    {"SHLR2 Rn", 0x4009, kData, kNo, kNo, kNone, kAlu},
    {"LDS Rm,MACH", 0x400A, kData, kNo, kNo, kNone, kAlu},
    {"SHAD Rm,Rn", 0x400C, kData, kData, kNo, kNone, kAlu},
    {"SHLD Rm,Rn", 0x400D, kData, kData, kNo, kNone, kAlu},
    {"MAC.W @Rm+,@Rn+", 0x400F, kAddr, kAddr, kNo, kNone, kMac},
    {"DT Rn", 0x4010, kData, kNo, kNo, kNone, kAlu},
    {"CMP/PZ Rn", 0x4011, kData, kNo, kNo, kNone, kAlu},
    {"STS.L MACL,@-Rn", 0x4012, kAddr, kNo, kNo, kNone, 0},
    {"STC.L GBR,@-Rn", 0x4013, kAddr, kNo, kNo, kNone, 0},
    {"CMP/PL Rn", 0x4015, kData, kNo, kNo, kNone, kAlu},
    {"LDS.L @Rm+,MACL", 0x4016, kAddr, kNo, kNo, kNone, 0},
    {"LDC.L @Rm+,GBR", 0x4017, kAddr, kNo, kNo, kNone, 0},
    {"SHLL8 Rn", 0x4018, kData, kNo, kNo, kNone, kAlu},
    {"SHLR8 Rn", 0x4019, kData, kNo, kNo, kNone, kAlu},
    {"LDS Rm,MACL", 0x401A, kData, kNo, kNo, kNone, kAlu},
    {"TAS.B @Rn", 0x401B, kAddr, kNo, kNo, kNone, 0},
    {"LDC Rm,GBR", 0x401E, kData, kNo, kNo, kNone, kAlu},
    {"SHAL Rn", 0x4020, kData, kNo, kNo, kNone, kAlu},
    {"SHAR Rn", 0x4021, kData, kNo, kNo, kNone, kAlu},
    {"STS.L PR,@-Rn", 0x4022, kAddr, kNo, kNo, kNone, 0},
    {"STC.L VBR,@-Rn", 0x4023, kAddr, kNo, kNo, kNone, 0},
    {"ROTCL Rn", 0x4024, kData, kNo, kNo, kNone, kAlu},
    {"ROTCR Rn", 0x4025, kData, kNo, kNo, kNone, kAlu},
    {"LDS.L @Rm+,PR", 0x4026, kAddr, kNo, kNo, kNone, 0},
    {"LDC.L @Rm+,VBR", 0x4027, kAddr, kNo, kNo, kNone, 0},
    {"SHLL16 Rn", 0x4028, kData, kNo, kNo, kNone, kAlu},
    {"SHLR16 Rn", 0x4029, kData, kNo, kNo, kNone, kAlu},
    {"LDS Rm,PR", 0x402A, kData, kNo, kNo, kNone, 0},
    {"LDC Rm,VBR", 0x402E, kData, kNo, kNo, kNone, kAlu},
    {"STC.L SGR,@-Rn", 0x4032, kAddr, kNo, kNo, kNone, 0},
    {"STC.L SSR,@-Rn", 0x4033, kAddr, kNo, kNo, kNone, 0},
    {"LDC.L @Rm+,SSR", 0x4037, kAddr, kNo, kNo, kNone, 0},
    {"LDC Rm,SSR", 0x403E, kData, kNo, kNo, kNone, kAlu},
    {"STC.L SPC,@-Rn", 0x4043, kAddr, kNo, kNo, kNone, 0},
    {"LDC.L @Rm+,SPC", 0x4047, kAddr, kNo, kNo, kNone, 0},
    {"LDC Rm,SPC", 0x404E, kData, kNo, kNo, kNone, kAlu},
    {"STC.L Rm_BANK,@-Rn", 0x4003, kAddr, kBank, kNo, kNone, 0},
    {"LDC.L @Rm+,Rn_BANK", 0x4007, kAddr, kBank, kNo, kNone, 0},
    {"LDC Rm,Rn_BANK", 0x400E, kData, kBank, kNo, kNone, 0},
    {"STC.L DBR,@-Rn", 0x40F2, kAddr, kNo, kNo, kNone, 0},
    {"LDC.L @Rm+,DBR", 0x40F6, kAddr, kNo, kNo, kNone, 0},
    {"LDC Rm,DBR", 0x40FA, kData, kNo, kNo, kNone, 0},
    {"MOV.L @(disp,Rm),Rn", 0x5000, kData, kAddr, kNo, kDisp4, 0},
    {"MOV.B @Rm,Rn", 0x6000, kData, kAddr, kNo, kNone, 0},
    {"MOV.W @Rm,Rn", 0x6001, kData, kAddr, kNo, kNone, 0},
    {"MOV.L @Rm,Rn", 0x6002, kData, kAddr, kNo, kNone, 0},
    {"MOV Rm,Rn", 0x6003, kData, kData, kNo, kNone, kAlu},
    {"MOV.B @Rm+,Rn", 0x6004, kData, kAddr, kNo, kNone, 0},
    {"MOV.W @Rm+,Rn", 0x6005, kData, kAddr, kNo, kNone, 0},
    {"MOV.L @Rm+,Rn", 0x6006, kData, kAddr, kNo, kNone, 0},
    {"NOT Rm,Rn", 0x6007, kData, kData, kNo, kNone, kAlu},
    {"SWAP.B Rm,Rn", 0x6008, kData, kData, kNo, kNone, kAlu},
    {"SWAP.W Rm,Rn", 0x6009, kData, kData, kNo, kNone, kAlu},
    {"NEGC Rm,Rn", 0x600A, kData, kData, kNo, kNone, kAlu},
    {"NEG Rm,Rn", 0x600B, kData, kData, kNo, kNone, kAlu},
    {"EXTU.B Rm,Rn", 0x600C, kData, kData, kNo, kNone, kAlu},
    {"EXTU.W Rm,Rn", 0x600D, kData, kData, kNo, kNone, kAlu},
    {"EXTS.B Rm,Rn", 0x600E, kData, kData, kNo, kNone, kAlu},
    {"EXTS.W Rm,Rn", 0x600F, kData, kData, kNo, kNone, kAlu},
    {"ADD #imm,Rn", 0x7000, kData, kNo, kNo, kImm8, kAlu},
    {"MOV.B R0,@(disp,Rn)", 0x8000, kNo, kAddr, kData, kDisp4, 0},
    {"MOV.W R0,@(disp,Rn)", 0x8100, kNo, kAddr, kData, kDisp4, 0},
    {"MOV.B @(disp,Rm),R0", 0x8400, kNo, kAddr, kData, kDisp4, 0},
    {"MOV.W @(disp,Rm),R0", 0x8500, kNo, kAddr, kData, kDisp4, 0},
    {"CMP/EQ #imm,R0", 0x8800, kNo, kNo, kData, kImm8, kAlu},
    {"MOV.W @(disp,PC),Rn", 0x9000, kData, kNo, kNo, kPcWord, 0},
    {"MOV.B R0,@(disp,GBR)", 0xC000, kNo, kNo, kData, kDisp8, kGbr},
    {"MOV.W R0,@(disp,GBR)", 0xC100, kNo, kNo, kData, kDisp8, kGbr},
    {"MOV.L R0,@(disp,GBR)", 0xC200, kNo, kNo, kData, kDisp8, kGbr},
    {"MOV.B @(disp,GBR),R0", 0xC400, kNo, kNo, kData, kDisp8, kGbr},
    {"MOV.W @(disp,GBR),R0", 0xC500, kNo, kNo, kData, kDisp8, kGbr},
    {"MOV.L @(disp,GBR),R0", 0xC600, kNo, kNo, kData, kDisp8, kGbr},
    {"MOVA @(disp,PC),R0", 0xC700, kNo, kNo, kData, kMova, 0},
    {"TST #imm,R0", 0xC800, kNo, kNo, kData, kImm8, kAlu},
    {"AND #imm,R0", 0xC900, kNo, kNo, kData, kImm8, kAlu},
    {"XOR #imm,R0", 0xCA00, kNo, kNo, kData, kImm8, kAlu},
    {"OR #imm,R0", 0xCB00, kNo, kNo, kData, kImm8, kAlu},
    {"TST.B #imm,@(R0,GBR)", 0xCC00, kNo, kNo, kIndex, kImm8, kGbr},
    {"AND.B #imm,@(R0,GBR)", 0xCD00, kNo, kNo, kIndex, kImm8, kGbr},
    {"XOR.B #imm,@(R0,GBR)", 0xCE00, kNo, kNo, kIndex, kImm8, kGbr},
    {"OR.B #imm,@(R0,GBR)", 0xCF00, kNo, kNo, kIndex, kImm8, kGbr},
    {"MOV.L @(disp,PC),Rn", 0xD000, kData, kNo, kNo, kPcLong, 0},
    {"MOV #imm,Rn", 0xE000, kData, kNo, kNo, kImm8, kAlu},
};

// The branches' pieces, besides: the conditional four, BRA, BSR, BRAF, BSRF, JMP, JSR, RTS (from LDS Rm,PR), and two
// delay loops.
constexpr const char *kBranches[] = {"BT", "BF", "BT/S", "BF/S", "BRA", "BSR", "BRAF", "BSRF", "JMP", "JSR",
                                     "RTS", "a delay loop (BF)", "a delay loop (BF/S)"};

uint32_t pick_rank(Role r) { return r == kAddr ? 3 : r == kIndex ? 2 : r == kData ? 1 : 0; }

class Maker {
 public:
  explicit Maker(Asm &a) : a_(a) {
    for (const Form &f : kForms)
      if (f.flags & kAlu) alu_.push_back(&f);
  }

  uint32_t next() {  // xorshift32: the same program every run
    seed_ ^= seed_ << 13;
    seed_ ^= seed_ >> 17;
    seed_ ^= seed_ << 5;
    return seed_;
  }
  int below(int n) { return static_cast<int>(next() % static_cast<uint32_t>(n)); }
  std::set<uint16_t> &opcodes() { return opcodes_; }

  void emit(uint16_t o) {
    opcodes_.insert(o);
    a_.op(o);
  }

  // MOV.L @(k*4,Rb),Rr: one of the pass's words.
  void word(int b, int r) { emit(static_cast<uint16_t>(0x5000 | r << 8 | b << 4 | below(16))); }

  // Loads every register with a role (role[r]), T from a word's low bit, GBR when asked. Returns the register that
  // held the words' address (still holding it unless R0 is an address).
  int setup(const Role (&role)[16], bool gbr, uint32_t &scratch) {
    scratch = (below(2) ? kP1 : kP2) + kScratch + 0x400 + 4 * static_cast<uint32_t>(below(64));
    int b;
    do b = 1 + below(15);
    while (role[b] != kNo);
    a_.movl(b, (below(2) ? kP1 : kP2) + kValues);
    int t;
    do t = below(16);
    while (t == b);
    word(b, t);
    emit(static_cast<uint16_t>(0x4001 | t << 8));  // SHLR Rt: T
    if (gbr) {
      a_.movl(0, scratch);
      emit(0x401E);  // LDC R0,GBR
    }
    for (int r = 1; r < 16; ++r) {
      if (role[r] != kAddr) continue;
      word(b, 0);
      emit(0xC9FC);  // AND #0xFC,R0
      a_.movl(r, scratch);
      emit(static_cast<uint16_t>(0x300C | r << 8));  // ADD R0,Rr
    }
    for (int r = 1; r < 16; ++r)
      if (role[r] == kData) word(b, r);
    if (role[0] != kNo) {
      word(b, 0);
      if (role[0] == kAddr || role[0] == kIndex) emit(0xC9FC);
      if (role[0] == kAddr) {
        a_.movl(b, scratch);
        emit(static_cast<uint16_t>(0x300C | b << 4));  // ADD Rb,R0
      }
    }
    return b;
  }

  // A random register-only instruction; `keep` (if not -1) is a register it does not write.
  void alu(int keep = -1) {
    for (;;) {
      const Form &f = *alu_[static_cast<size_t>(below(static_cast<int>(alu_.size())))];
      const int n = below(16), m = below(16);
      if (keep >= 0 && f.n != kNo && n == keep) continue;  // (none writes its m field; `keep` is never R0)
      uint16_t o = f.op;
      if (f.n != kNo) o = static_cast<uint16_t>(o | n << 8);
      if (f.m != kNo) o = static_cast<uint16_t>(o | m << 4);
      if (f.imm == kImm8) o = static_cast<uint16_t>(o | below(256));
      emit(o);
      return;
    }
  }

  // Back to the loop: MOV.L #loop,Rx; JMP @Rx; a slot; the piece's literals.
  void end(int loop) {
    const int x = below(16);
    a_.movl_label(x, loop);
    emit(static_cast<uint16_t>(0x402B | x << 8));
    if (below(2))
      alu();
    else
      emit(0x0009);
    a_.pool();
  }

  void form(const Form &f, int loop) {
    Role role[16] = {};
    int n = -1, m = -1;
    auto pick = [&](bool not0) { return not0 ? 1 + below(15) : below(16); };
    if (f.n != kNo) n = pick(f.flags & kNotN0);
    if (f.m == kBank) {
      m = 8 + below(8);
    } else if (f.m != kNo) {
      const bool same_ok = n >= 0 && !((f.flags & kNotM0) && n == 0);
      m = same_ok && below(5) == 0 ? n : pick(f.flags & kNotM0);
    }
    auto give = [&](int r, Role want) {
      if (pick_rank(want) > pick_rank(role[r])) role[r] = want;
    };
    if (n >= 0) give(n, f.n);
    if (m >= 0 && f.m != kBank) give(m, f.m);
    if (f.r0 != kNo) give(0, f.r0);
    uint32_t scratch = 0;
    setup(role, f.flags & kGbr, scratch);
    if (f.flags & kMac) emit(below(2) ? 0x0058 : 0x0048);  // SETS or CLRS
    uint16_t o = f.op;
    if (n >= 0) o = static_cast<uint16_t>(o | n << 8);
    if (m >= 0) o = static_cast<uint16_t>(o | m << 4);
    int times = 1;
    if (f.flags & kDiv) {
      emit(below(3) ? static_cast<uint16_t>(0x2007 | n << 8 | m << 4) : 0x0019);  // DIV0S Rm,Rn or DIV0U
      times = 1 + below(8);
    }
    for (int i = 0; i < times; ++i) {
      switch (f.imm) {
        case kNone: emit(o); break;
        case kImm8: emit(static_cast<uint16_t>(o | below(256))); break;
        case kDisp4: emit(static_cast<uint16_t>(o | below(16))); break;
        case kDisp8: emit(static_cast<uint16_t>(o | below(256))); break;
        case kPcWord: opcodes_.insert(o); a_.movw(n, static_cast<uint16_t>(next())); break;
        case kPcLong: opcodes_.insert(o); a_.movl(n, next()); break;
        case kMova: opcodes_.insert(o); a_.mova(next()); break;
      }
    }
    end(loop);
  }

  // A few registers with words in them, and T.
  int some_data() {
    Role role[16] = {};
    for (int i = 0; i < 4; ++i) role[below(16)] = kData;
    uint32_t scratch = 0;
    return setup(role, false, scratch);
  }

  void branch(int which, int loop) {
    const int b = some_data();
    const int to = a_.label(), sub = a_.label(), from = a_.label();
    const int r = below(16);
    bool has_sub = false;
    switch (which) {
      case 0: case 1: case 2: case 3: {  // BT, BF, BT/S, BF/S
        const uint16_t kinds[] = {0x8900, 0x8B00, 0x8D00, 0x8F00};
        opcodes_.insert(kinds[which]);
        if (which == 0) a_.bt(to);
        if (which == 1) a_.bf(to);
        if (which == 2) a_.bts(to);
        if (which == 3) a_.bfs(to);
        if (which >= 2) alu();
        alu();
        alu();
        break;
      }
      case 4:  // BRA
        opcodes_.insert(0xA000);
        a_.bra(to);
        alu();
        alu();
        break;
      case 5:  // BSR
        opcodes_.insert(0xB000);
        a_.bsr(sub);
        alu();
        has_sub = true;
        break;
      case 6: case 7:  // BRAF Rn, BSRF Rn: Rn = the target less the branch's address and 4
        a_.movl_diff(r, which == 6 ? to : sub, from, static_cast<uint32_t>(-4));
        a_.bind(from);
        emit(static_cast<uint16_t>((which == 6 ? 0x0023 : 0x0003) | r << 8));
        alu();
        if (which == 6) alu();
        has_sub = which == 7;
        break;
      case 8: case 9:  // JMP @Rn, JSR @Rn
        a_.movl_label(r, which == 8 ? to : sub);
        emit(static_cast<uint16_t>((which == 8 ? 0x402B : 0x400B) | r << 8));
        alu();
        if (which == 8) alu();
        has_sub = which == 9;
        break;
      case 10:  // LDS Rn,PR; RTS
        a_.movl_label(r, to);
        emit(static_cast<uint16_t>(0x402A | r << 8));
        emit(0x000B);
        alu();
        alu();
        break;
      default: {  // a delay loop: Rc = 1 to 16, then DT Rc; BF back to the loop's start (BF/S with a slot)
        int c;
        do c = 1 + below(15);
        while (c == b);
        word(b, 0);
        emit(0xC90F);  // AND #15,R0
        emit(0x7001);  // ADD #1,R0
        emit(static_cast<uint16_t>(0x6003 | c << 8));  // MOV R0,Rc
        const int top = a_.label();
        a_.bind(top);
        if (which == 11) {
          alu(c);
          alu(c);
          emit(static_cast<uint16_t>(0x4010 | c << 8));  // DT Rc
          opcodes_.insert(0x8B00);
          a_.bf(top);
        } else {
          emit(static_cast<uint16_t>(0x4010 | c << 8));
          opcodes_.insert(0x8F00);
          a_.bfs(top);
          alu(c);
        }
        break;
      }
    }
    a_.bind(to);
    alu();
    end(loop);
    if (has_sub) {  // the subroutine: something, RTS, a slot
      a_.bind(sub);
      alu();
      emit(0x000B);
      alu();
    }
  }

  // Every register a word, then kMixLength random register-only instructions over all 16.
  void mix(int loop) {
    Role role[16];
    for (Role &r : role) r = kData;
    const int keep = 1 + below(15);
    role[keep] = kNo;  // the words' address
    uint32_t scratch = 0;
    setup(role, false, scratch);
    for (int i = 0; i < kMixLength; ++i) alu();
    end(loop);
  }

 private:
  Asm &a_;
  std::vector<const Form *> alu_;
  std::set<uint16_t> opcodes_;
  uint32_t seed_ = 0x1F2E3D4Cu;
};

void put_long(std::vector<uint8_t> &ram, uint32_t offset, uint32_t v) {
  for (int i = 0; i < 4; ++i) ram[offset + static_cast<uint32_t>(i)] = static_cast<uint8_t>(v >> (24 - 8 * i));
}

uint32_t ram_long(const std::vector<uint8_t> &ram, uint32_t offset) {
  return (uint32_t{ram[offset]} << 24) | (uint32_t{ram[offset + 1]} << 16) | (uint32_t{ram[offset + 2]} << 8) |
         ram[offset + 3];
}

}  // namespace

std::string run_every_form(PlayMachine &play, BlockChecker &checker, uint64_t frames, std::string &report) {
  const uint32_t base = kP1 + kCode;
  const uint32_t state = kP1 + kState;
  Asm a(base);
  Maker mk(a);
  // The loop: the next piece from the table; at its end (0) a new pass: the 16 words from the generator
  // (seed = seed * 1664525 + 1013904223, each word the seed shifted right arithmetically by its own top 5 bits: from
  // the whole 32 bits to 0 and -1), the table from its start, the passes counted.
  const int loop = a.label(), refresh = a.label(), fill = a.label();
  a.movl(1, state);
  a.movl(2, kP1 + kTable);
  a.op(0x2122);  // MOV.L R2,@R1
  a.movl(2, 0x2545F491);
  a.op(0x1121);  // MOV.L R2,@(4,R1)
  a.op(0xE200);  // MOV #0,R2
  a.op(0x1122);  // MOV.L R2,@(8,R1)
  a.bra(refresh);
  a.op(0x0009);
  a.bind(loop);
  a.movl(1, state);
  a.op(0x6212);  // MOV.L @R1,R2
  a.op(0x6326);  // MOV.L @R2+,R3
  a.op(0x2338);  // TST R3,R3
  a.bt(refresh);
  a.op(0x2122);  // MOV.L R2,@R1
  a.op(0x432B);  // JMP @R3
  a.op(0x0009);
  a.bind(refresh);
  a.movl(1, state);
  a.op(0x5611);  // MOV.L @(4,R1),R6
  a.movl(2, kP1 + kValues);
  a.op(0xE310);  // MOV #16,R3
  a.movl(4, 1664525);
  a.movl(5, 1013904223);
  a.bind(fill);
  a.op(0x0647);  // MUL.L R4,R6
  a.op(0x061A);  // STS MACL,R6
  a.op(0x365C);  // ADD R5,R6
  a.op(0x6763);  // MOV R6,R7
  a.op(0x4729);  // SHLR16 R7
  a.op(0x4719);  // SHLR8 R7
  a.op(0x4709);  // SHLR2 R7
  a.op(0x4701);  // SHLR R7
  a.op(0x677B);  // NEG R7,R7
  a.op(0x6063);  // MOV R6,R0
  a.op(0x407C);  // SHAD R7,R0
  a.op(0x2202);  // MOV.L R0,@R2
  a.op(0x7204);  // ADD #4,R2
  a.op(0x4310);  // DT R3
  a.bf(fill);
  a.op(0x1161);  // MOV.L R6,@(4,R1)
  a.movl(2, kP1 + kTable);
  a.op(0x2122);  // MOV.L R2,@R1
  a.op(0x5212);  // MOV.L @(8,R1),R2
  a.op(0x7201);  // ADD #1,R2
  a.op(0x1122);  // MOV.L R2,@(8,R1)
  a.bra(loop);
  a.op(0x0009);
  a.pool();

  // The pieces, a round of every form at a time, then the branches' and the long ones.
  std::vector<int> pieces;
  auto piece = [&] {
    pieces.push_back(a.label());
    a.bind(pieces.back());
  };
  constexpr int kBranchCount = static_cast<int>(sizeof kBranches / sizeof kBranches[0]);
  for (int v = 0; v < kVariants; ++v) {
    for (const Form &f : kForms) {
      piece();
      mk.form(f, loop);
    }
    for (int b = 0; b < kBranchCount; ++b) {
      piece();
      mk.branch(b, loop);
    }
    for (int i = 0; i < kMixPieces / kVariants; ++i) {
      piece();
      mk.mix(loop);
    }
  }
  const std::vector<uint8_t> code = a.finish();
  if (code.size() > kCodeSize || (pieces.size() + 1) * 4 > kTableSize)
    return "every form: the program does not fit where it goes";

  std::vector<uint8_t> &ram = play.probe().ram();
  uint8_t *flags = play.probe().ram_written();
  auto clear = [&](uint32_t offset, uint32_t size) {
    std::memset(ram.data() + offset, 0, size);
    for (uint32_t p = offset >> Sh3Bus::kRamPageShift; p <= (offset + size - 1) >> Sh3Bus::kRamPageShift; ++p)
      flags[p] = 1;  // the proof's copy of RAM takes the page
  };
  clear(kCode, kCodeSize);
  clear(kScratch, kScratchSize);
  clear(kValues, 0x200);
  clear(kTable, kTableSize);
  std::memcpy(ram.data() + kCode, code.data(), code.size());
  for (size_t i = 0; i < pieces.size(); ++i)
    put_long(ram, kTable + 4 * static_cast<uint32_t>(i), a.address(pieces[i]));
  play.engine().ram_changed();
  auto &s = A::s(play.cpu());
  s.pc = base;
  s.delay = 0;
  s.sr = 0x700000F0;  // MD, RB, BL and the interrupt mask all set: no interrupt is taken
  s.r[15] = kP1 + kScratch + 0x800;

  Engine &engine = play.engine();
  const Engine::Stats before = engine.stats();
  for (uint64_t f = 0; f < frames && checker.first_difference().empty(); ++f) play.run_frame();
  const Engine::Stats &after = engine.stats();
  const uint32_t passes = ram_long(ram, kState + 8);
  char line[512];
  std::snprintf(line, sizeof line,
                "every form: %zu forms and %d branch pieces (%zu opcodes, %d of each with other registers), %d long "
                "pieces, %zu pieces in all, %zu bytes; %u passes begun, %llu blocks made, %llu instructions run in "
                "blocks (%llu handed to the interpreter)\n",
                sizeof kForms / sizeof kForms[0], kBranchCount, mk.opcodes().size(), kVariants, kMixPieces,
                pieces.size(), code.size(), passes, static_cast<unsigned long long>(after.blocks - before.blocks),
                static_cast<unsigned long long>((after.run_translated - before.run_translated) +
                                                (after.run_handed - before.run_handed)),
                static_cast<unsigned long long>(after.run_handed - before.run_handed));
  report += line;
  if (!checker.first_difference().empty()) return checker.first_difference();
  // Two whole passes at the least: every piece run with two sets of words.
  if (passes < 3) return std::string("every form: the program did not run as it should (") + line + ")";
  return {};
}

}  // namespace ibara::recomp
