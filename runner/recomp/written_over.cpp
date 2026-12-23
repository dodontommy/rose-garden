#include "written_over.h"

#include <cstdio>
#include <cstring>
#include <vector>

#include "sh3_access.h"
#include "sh3_asm.h"

namespace ibara::recomp {
namespace {

using A = Sh3Access;

constexpr uint32_t kCount = 0xC00, kErrors = 0xC04;  // from each program's base

// R6 = &errors, R7 = &count, R4 = 1 (what the next instruction written puts in R0).
void prologue(Asm &a, uint32_t base) {
  a.movl(6, base + kErrors);
  a.movl(7, base + kCount);
  a.op(0xE401);  // MOV #1,R4
}

// After the code written over ran, R0 holds what it put there: CMP/EQ R4,R0; an error counted if it is not R4; the
// count; R4 = 3 - R4; back to `loop`.
void epilogue(Asm &a, int loop) {
  const int ok = a.label();
  a.op(0x3040);  // CMP/EQ R4,R0
  a.bt(ok);
  a.op(0x6162);  // MOV.L @R6,R1
  a.op(0x7101);  // ADD #1,R1
  a.op(0x2612);  // MOV.L R1,@R6
  a.bind(ok);
  a.op(0x6172);  // MOV.L @R7,R1
  a.op(0x7101);  // ADD #1,R1
  a.op(0x2712);  // MOV.L R1,@R7
  a.op(0xE103);  // MOV #3,R1
  a.op(0x3148);  // SUB R4,R1
  a.op(0x6413);  // MOV R1,R4
  a.bra(loop);
  a.op(0x0009);  // NOP
}

// R5 = MOV #R4,R0 (0xE000 | R4).
void next_opcode(Asm &a) {
  a.movw(5, 0xE000);
  a.op(0x254B);  // OR R4,R5
}

std::vector<uint8_t> inside_a_block(uint32_t base) {
  Asm a(base);
  const int loop = a.label(), target = a.label();
  a.movl_label(3, target);
  prologue(a, base);
  a.bind(loop);
  next_opcode(a);
  a.op(0x2351);  // MOV.W R5,@R3: over `target`, two instructions on in this block
  a.op(0x0009);  // NOP
  a.bind(target);
  a.op(0xE000);  // MOV #0,R0 (written over)
  epilogue(a, loop);
  return a.finish();
}

std::vector<uint8_t> another_block(uint32_t base) {
  Asm a(base);
  const int loop = a.label(), writer = a.label(), f = a.label(), after = a.label();
  a.movl_label(3, f);
  prologue(a, base);
  a.bind(loop);
  next_opcode(a);
  a.bsr(writer);
  a.op(0x0009);
  a.bsr(f);
  a.op(0x0009);
  epilogue(a, loop);
  a.bind(writer);
  a.op(0x2351);  // MOV.W R5,@R3: over f's first instruction
  a.op(0x000B);  // RTS
  a.op(0x0009);
  a.bind(f);
  a.op(0xE000);  // MOV #0,R0 (written over)
  a.op(0x000B);  // RTS
  a.op(0x0009);
  a.bind(after);
  return a.finish();
}

std::vector<uint8_t> by_dma(uint32_t base) {
  Asm a(base);
  const int loop = a.label(), f = a.label(), src = a.label();
  a.movl(3, 0xA4000020);  // SAR0; DAR0, DMATCR0, CHCR0 follow; DMAOR at +0x40
  a.movl_label(8, src);
  a.movl_label(9, f);
  prologue(a, base);
  a.bind(loop);
  a.op(0x6143);  // MOV R4,R1
  a.op(0x71FF);  // ADD #-1,R1
  a.op(0x4100);  // SHLL R1
  a.op(0x318C);  // ADD R8,R1: the word MOV #R4,R0 at src + 2 * (R4 - 1)
  a.op(0x2312);  // MOV.L R1,@R3: SAR0
  a.op(0x1391);  // MOV.L R9,@(4,R3): DAR0 = f
  a.op(0xE101);  // MOV #1,R1
  a.op(0x1312);  // MOV.L R1,@(8,R3): DMATCR0 = 1
  a.movl(1, 0x5409);  // CHCR0: destination and source incremented, auto request, 16-bit units, enabled
  a.op(0x1313);  // MOV.L R1,@(12,R3) (with DMAOR's DME set, the transfer is made here)
  a.op(0x6233);  // MOV R3,R2
  a.op(0x7240);  // ADD #0x40,R2
  a.op(0xE101);  // MOV #1,R1
  a.op(0x2211);  // MOV.W R1,@R2: DMAOR = DME (the first time, the transfer is made here)
  a.bsr(f);
  a.op(0x0009);
  epilogue(a, loop);
  a.bind(f);
  a.op(0xE000);  // MOV #0,R0 (written over by the DMA)
  a.op(0x000B);  // RTS
  a.op(0x0009);
  a.bind(src);
  a.op(0xE001);
  a.op(0xE002);
  return a.finish();
}

uint32_t ram_long(const std::vector<uint8_t> &ram, uint32_t offset) {
  return (uint32_t{ram[offset]} << 24) | (uint32_t{ram[offset + 1]} << 16) | (uint32_t{ram[offset + 2]} << 8) |
         ram[offset + 3];
}

}  // namespace

std::string run_written_over(PlayMachine &play, BlockChecker &checker, uint64_t frames, std::string &report) {
  struct Program {
    const char *name;
    std::vector<uint8_t> (*make)(uint32_t);
  };
  const Program programs[] = {
      {"inside a block", inside_a_block}, {"from another block", another_block}, {"by DMA", by_dma}};
  constexpr uint32_t kRamBase = 0x0C000000, kWhere = 0x00700000;  // high in work RAM, which nothing at reset uses
  Engine &engine = play.engine();
  std::vector<uint8_t> &ram = play.probe().ram();
  uint8_t *flags = play.probe().ram_written();
  std::string failure;
  for (const Program &p : programs) {
    const uint32_t offset = kWhere + static_cast<uint32_t>(&p - programs) * 0x10000;
    const uint32_t base = 0x80000000u | (kRamBase + offset);  // P1: cached, as the games run their code
    const std::vector<uint8_t> code = p.make(base);
    std::memset(ram.data() + offset, 0, 0x1000);
    std::memcpy(ram.data() + offset, code.data(), code.size());
    flags[offset >> Sh3Bus::kRamPageShift] = 1;  // the proof's copy of RAM takes the page
    engine.ram_changed();
    auto &s = A::s(play.cpu());
    s.pc = base;
    s.delay = 0;
    s.sr = 0x700000F0;  // MD, RB, BL and the interrupt mask all set: no interrupt is taken
    s.r[15] = base + 0xF00;
    const Engine::Stats before = engine.stats();
    for (uint64_t f = 0; f < frames && checker.first_difference().empty(); ++f) play.run_frame();
    const Engine::Stats &after = engine.stats();
    const uint32_t count = ram_long(ram, offset + kCount), errors = ram_long(ram, offset + kErrors);
    // The code written over is translated anew each loop: as the same block again (its RAM changed), or, in the cache
    // timing, as a block at the code model's new position for it (the model compiled the changed code anew).
    const uint64_t retranslated = after.retranslated - before.retranslated;
    const uint64_t made = after.blocks - before.blocks;
    char line[256];
    std::snprintf(line, sizeof line,
                  "written over %s: %u loops, %u errors, %llu blocks made (%llu of them again), %llu code writes "
                  "seen\n",
                  p.name, count, errors, static_cast<unsigned long long>(made),
                  static_cast<unsigned long long>(retranslated),
                  static_cast<unsigned long long>(after.code_writes - before.code_writes));
    report += line;
    if (!checker.first_difference().empty()) return checker.first_difference();
    if (failure.empty() && (count < 100 || errors != 0 || made < count / 2))
      failure = std::string("written over ") + p.name + ": the program did not run as it should (" + line + ")";
  }
  return failure;
}

}  // namespace ibara::recomp
