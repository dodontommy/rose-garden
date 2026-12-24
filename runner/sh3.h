// license:BSD-3-Clause
// copyright-holders:David Haywood, R. Belmont
// The SH7709S's integer core as MAME 0.289's interpreter runs it (`-nodrc`). Adapted from MAME's
// src/devices/cpu/sh/sh.cpp (instructions shared by the SH family), sh4.cpp (the SH-3/SH-4 interpreter loop,
// reset, SH-3/4 instructions and dispatch) and sh4comn.cpp (register banks).
//
// Cycles are charged exactly as MAME charges them: one per instruction from the execute loop, plus the extra
// cycles each instruction takes off MAME's icount (docs/notes/findings.md, "How MAME charges cycles").
//
// Interrupts are MAME's SH-3 model (sh4comn.cpp: sh4_exception_request, sh4_exception_recompute, sh4_exception,
// execute_set_input; sh4.h: sh4_check_pending_irq): each source has a request flag and a priority, and after each
// instruction outside a delay slot the CPU takes the highest one if SR lets it through. Only the sources the board
// and the game use so far are wired up (the IRL lines and the TMU's underflows).
//
// Cache timing (set_cache_timing, `--cpu-timing cache`): the same instructions with the same results, timed as MAME's
// recompiler times them instead (sh.cpp, sh4.cpp, sh_fe.cpp, sh4fe.cpp and sh7709s.cpp; docs/notes/findings.md,
// "The CPU's cache timing"). Each instruction costs its recompiler front end's cycle count, taken off the count only
// where the generated code does (after a memory access outside a delay slot, at a taken branch, at the end of each
// sequence of the blocks the recompiler compiles: sh_drc_code.h); every memory access the generated code makes, and
// every instruction of groups 0, 4 and 15, pays sh7709s.cpp's access_penalty (sh7709s_cache.h); interrupts are looked
// for where the generated code looks for them (when the CPU starts a timeslice, after LDC SR, LDC.L SR and RTE, and
// when new code is compiled).
#pragma once
#include <array>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <optional>
#include <vector>

#include "event_time.h"
#include "sh3_bus.h"
#include "sh7709s_cache.h"
#include "sh_drc_code.h"

namespace ibara {

class StateWriter;
class StateReader;
namespace recomp {
struct Sh3Access;  // the recompiler (runner/recomp/sh3_access.h): reads and writes the CPU's state, calls its bodies
}

class Sh3 {
 public:
  // Interrupt and exception sources, numbered as MAME's SH4_INTC_* (sh4.h).
  static constexpr int kIntcNmi = 23;
  static constexpr int kIntcIrln0 = 24;
  static constexpr int kIntcIrl0 = 39;  // IRL0-IRL3: 39-42
  static constexpr int kIntcHudi = 43;
  static constexpr int kIntcTuni0 = 56;  // TUNI0-TUNI2: 56-58
  static constexpr int kIntcTicpi2 = 59;
  static constexpr int kIntcAti = 60, kIntcPri = 61, kIntcCui = 62;
  static constexpr int kIntcCount = 74;  // SH4_INTC_ROVI + 1

  // The bus has its Direct memory set when the CPU is made; the CPU keeps a copy.
  explicit Sh3(Sh3Bus &bus) : bus_(bus), direct_(bus.direct) {}

  // MAME's sh34_base_device::device_reset: PC 0xA0000000, R15 from the long word at 4, SR 0x700000F0, default
  // interrupt priorities, no request pending.
  void reset();

  // Runs instructions while fewer than `target` cycles have been charged since reset, as MAME's execute loop does
  // when the scheduler hands it the cycles up to `target`: an instruction that starts before `target` runs to its
  // end, so the count may pass `target`. It returns early, after the instruction in progress, once
  // abort_timeslice() is called.
  void run_until(uint64_t target);
  uint64_t cycles() const { return cycles_; }
  // The CPU's time in cycles as a device it is accessing sees it (MAME's local_time): the cycles charged so far,
  // including those of the instruction in progress taken before the access.
  uint64_t now() const;
  // MAME's abort_timeslice: the scheduler has a new earliest event, so stop after the instruction in progress.
  void abort_timeslice();
  bool timeslice_aborted() const { return aborted_; }

  // MAME's pc() (state_export of STATE_GENPC): the PC as the interpreter holds it while an instruction runs, already
  // past the instruction, or the branch target in a delay slot. With cache timing, the PC as the recompiler's
  // generated code last stored it (`m_sh2_state->pc`), which it does not keep up to date (run_until_cache).
  uint32_t pc() const { return cache_timing_ ? drc_pc_ : s_.pc; }

  // The recompiler's timing (see the top of this file), or the interpreter's. Off at power-on; set it before the
  // first frame.
  void set_cache_timing(bool on) { cache_timing_ = on; }
  bool cache_timing() const { return cache_timing_; }
  // sh2drc_add_pcflush: the generated code stores the PC before the instruction at `pc` (the driver's idle loop).
  void add_pc_flush(uint32_t pc) { pc_flushes_.push_back(pc); }
  // The bus state controller's registers the cache timing reads, as the game writes them.
  void set_bsc(const Sh7709sCache::Bsc &bsc) { cache_.set_bsc(bsc); }
  // The cache's memory-mapped address array (0xF0000000-0xF0FFFFFF) and CCR's cache-invalidate bit, as the
  // SH7709S's own handlers take them (sh7709s.cpp). `offset` is the handler's: the 32-bit word index from 0xF0000000.
  uint32_t cache_address_array_read(uint32_t offset) const { return cache_.address_array_read(offset); }
  void cache_address_array_write(uint32_t offset, uint32_t data);
  void cache_invalidate() { cache_.invalidate(); }

  // MAME's spin_until_time: the CPU stops after the instruction in progress and stays suspended, its time moving on
  // with the scheduler's (eat_until), until the spin-end timer fires at `end`; then the machine calls resume().
  // `end` is the scheduler's time when the spin was asked for (the CPU's own while it runs) plus the duration.
  void spin_until(When end);
  bool suspended() const { return spin_end_.has_value(); }
  std::optional<When> spin_end() const { return spin_end_; }
  void resume() { spin_end_.reset(); }
  void eat_until(uint64_t target);

  // An external interrupt line, 0-3 (IRL0-IRL3; execute_set_input). A held line (MAME's HOLD_LINE) is cleared when
  // the CPU takes its interrupt (standard_irq_callback).
  void set_irq_line(int line, bool asserted);
  void hold_irq_line(int line);
  // An on-chip source starts or stops requesting (sh4_exception_request / sh4_exception_unrequest).
  void exception_request(int exception);
  void exception_unrequest(int exception);
  // The priority level (0-15) the interrupt controller gives a source (INTPRI), as IPRA-IPRC writes set them.
  void set_exception_priority(int exception, int level);
  void exception_recompute();

  // execute_set_input alone, without changing what MAME's device_input holds for the line (IRR0 writes do this).
  void execute_set_input(int line, bool asserted);

  // The exception registers the CPU writes when it takes an exception: INTEVT2 (0x04000000), INTEVT, EXPEVT, TRA.
  uint32_t intevt2() const { return intevt2_; }
  void set_intevt2(uint32_t v) { intevt2_ = v; }
  uint32_t intevt() const { return intevt_; }
  void set_intevt(uint32_t v) { intevt_ = v; }
  uint32_t expevt() const { return expevt_; }
  void set_expevt(uint32_t v) { expevt_ = v; }
  uint32_t tra() const { return tra_; }
  void set_tra(uint32_t v) { tra_ = v; }

  // The CPU's program space, as the on-chip DMA controller reaches it.
  Sh3Bus &bus() { return bus_; }

  static constexpr int kIntcDmte0 = 45;  // DMTE0-DMTE3: 45-48

  // When set, one line per instruction before it executes: PC R0-R15 PR SR GBR VBR MACH MACL, 8 hex digits and a
  // space each, as `ibara cputrace` writes them up to its `|`.
  void set_trace(std::FILE *file) {
    trace_ = file;
    observe_ = trace_ || !watched_.empty();
  }
  bool trace_failed() const { return trace_failed_; }

  // Instructions watched: before the CPU runs the instruction at one of `pcs` (addresses masked to 29 bits), in or out
  // of a delay slot, `watch` is called with the CPU as it stands then (its registers: r(), pr()). It reads; it must
  // change nothing. The recompiler runs no block that holds a watched instruction (its engine leaves those to the
  // interpreter's loop), so a watch costs only the instructions near it. An empty list stops it. Not state.
  // What it is for: app/src/rank_story.h, which tells what moved the game's rank by the instruction that wrote it.
  using Watch = std::function<void(const Sh3 &cpu, uint32_t pc)>;
  void set_watch(std::vector<uint32_t> pcs, Watch watch);
  const std::vector<uint32_t> &watched() const { return watched_; }
  // While muted the watch is not called (the instructions stay watched, so nothing the recompiler made changes): for
  // frames that are run and then undone (run_ahead.h), which the watch must not see as played.
  void mute_watch(bool on) { watch_muted_ = on; }
  uint32_t r(int n) const { return s_.r[n & 15]; }
  uint32_t pr() const { return s_.pr; }

  // Save states (state.h, machine_state.cpp): every field that decides what the CPU does next.
  void save(StateWriter &w) const;
  void load(StateReader &r);
  // The code model alone (a quick state leaves it out of save and load: Machine::quick_save), and how many times it
  // has changed.
  void save_code(StateWriter &w) const;
  void load_code(StateReader &r);
  uint64_t code_changes() const { return code_.changes(); }
  // Machine's quick state: the code model marked, and put back as it was at the mark (ShDrcCode::back: true when
  // only the entries compiled since were cut off).
  void code_mark() { code_.mark(); }
  bool code_back();
  void code_unmark() { code_.unmark(); }
  size_t code_size() const { return code_.size(); }

 private:
  friend struct recomp::Sh3Access;

  struct State {
    uint32_t pc = 0, pr = 0, sr = 0, gbr = 0, vbr = 0, mach = 0, macl = 0;
    uint32_t r[16] = {};
    uint32_t ea = 0;
    uint32_t delay = 0;  // MAME's m_delay: the branch target once a delayed branch has run, else 0
    uint32_t ssr = 0, spc = 0, sgr = 0, dbr = 0;
    uint32_t rbnk[2][8] = {};  // the banked R0-R7 not in use
    uint8_t sleep_mode = 0;
  };

  void trace_line();
  // What the loops do before an instruction while observe_ is set: the trace's line, then any watch. Inline, and the
  // watch first asked of a filter of the instruction's address bits, so an instruction no watch can be about costs a
  // test of one bit (on the interpreter every instruction comes here while a watch is set).
  void observe() {
    if (trace_) trace_line();
    const uint32_t i = (s_.pc >> 1) & (kWatchFilterBits - 1);
    if ((watch_filter_[i >> 6] >> (i & 63)) & 1) watch_scan();
  }
  void watch_scan();
  void report_unimplemented(uint16_t opcode);
  // The interpreter's charge for an instruction beyond its one cycle (MAME's `icount -= n` in the instruction's
  // body). With cache timing the recompiler's front end gives the instruction's cost instead, except where the
  // generated code calls the interpreter's body (a C function), which then charges this as well.
  void extra_cycles(int n) {
    if (!cache_timing_ || interpreter_body_) icount_ -= n;
  }
  void run_until_cache();
  void drc_access(uint32_t address, bool write);
  void drc_check_irq();
  uint32_t drc_jump();
  uint32_t drc_nocode();
  void default_exception_priorities();
  void check_pending_irq();
  void exception(int exception);
  void exception_process(uint32_t vector);
  void irq_acknowledge(int line);

  uint8_t read_byte(uint32_t a);
  uint16_t read_word(uint32_t a);
  uint32_t read_long(uint32_t a);
  void write_byte(uint32_t a, uint8_t d);
  void write_word(uint32_t a, uint16_t d);
  void write_long(uint32_t a, uint32_t d);

  uint16_t fetch(uint32_t pc);
  void execute_one(uint16_t opcode);
  // execute_one when the opcode's decode is known: `op` its Op (sh3.cpp).
  void execute_op(uint32_t op, uint16_t opcode);
  void sync_desc_info();
  void change_register_bank(int to);

  // Instructions, named as in MAME.
  void ADD(uint32_t m, uint32_t n);
  void ADDI(uint32_t i, uint32_t n);
  void ADDC(uint32_t m, uint32_t n);
  void ADDV(uint32_t m, uint32_t n);
  void AND(uint32_t m, uint32_t n);
  void ANDI(uint32_t i);
  void ANDM(uint32_t i);
  void BF(uint32_t d);
  void BFS(uint32_t d);
  void BRA(uint32_t d);
  void BRAF(uint32_t m);
  void BSR(uint32_t d);
  void BSRF(uint32_t m);
  void BT(uint32_t d);
  void BTS(uint32_t d);
  void CLRMAC();
  void CLRT();
  void CMPEQ(uint32_t m, uint32_t n);
  void CMPGE(uint32_t m, uint32_t n);
  void CMPGT(uint32_t m, uint32_t n);
  void CMPHI(uint32_t m, uint32_t n);
  void CMPHS(uint32_t m, uint32_t n);
  void CMPPL(uint32_t n);
  void CMPPZ(uint32_t n);
  void CMPSTR(uint32_t m, uint32_t n);
  void CMPIM(uint32_t i);
  void DIV0S(uint32_t m, uint32_t n);
  void DIV0U();
  void DIV1(uint32_t m, uint32_t n);
  void DMULS(uint32_t m, uint32_t n);
  void DMULU(uint32_t m, uint32_t n);
  void DT(uint32_t n);
  void EXTSB(uint32_t m, uint32_t n);
  void EXTSW(uint32_t m, uint32_t n);
  void EXTUB(uint32_t m, uint32_t n);
  void EXTUW(uint32_t m, uint32_t n);
  void JMP(uint32_t m);
  void JSR(uint32_t m);
  void LDCGBR(uint32_t m);
  void LDCVBR(uint32_t m);
  void LDCMGBR(uint32_t m);
  void LDCMVBR(uint32_t m);
  void LDSMACH(uint32_t m);
  void LDSMACL(uint32_t m);
  void LDSPR(uint32_t m);
  void LDSMMACH(uint32_t m);
  void LDSMMACL(uint32_t m);
  void LDSMPR(uint32_t m);
  void MAC_L(uint32_t m, uint32_t n);
  void MAC_W(uint32_t m, uint32_t n);
  void MOV(uint32_t m, uint32_t n);
  void MOVBS(uint32_t m, uint32_t n);
  void MOVWS(uint32_t m, uint32_t n);
  void MOVLS(uint32_t m, uint32_t n);
  void MOVBL(uint32_t m, uint32_t n);
  void MOVWL(uint32_t m, uint32_t n);
  void MOVLL(uint32_t m, uint32_t n);
  void MOVBM(uint32_t m, uint32_t n);
  void MOVWM(uint32_t m, uint32_t n);
  void MOVLM(uint32_t m, uint32_t n);
  void MOVBP(uint32_t m, uint32_t n);
  void MOVWP(uint32_t m, uint32_t n);
  void MOVLP(uint32_t m, uint32_t n);
  void MOVBS0(uint32_t m, uint32_t n);
  void MOVWS0(uint32_t m, uint32_t n);
  void MOVLS0(uint32_t m, uint32_t n);
  void MOVBL0(uint32_t m, uint32_t n);
  void MOVWL0(uint32_t m, uint32_t n);
  void MOVLL0(uint32_t m, uint32_t n);
  void MOVI(uint32_t i, uint32_t n);
  void MOVWI(uint32_t d, uint32_t n);
  void MOVLI(uint32_t d, uint32_t n);
  void MOVBLG(uint32_t d);
  void MOVWLG(uint32_t d);
  void MOVLLG(uint32_t d);
  void MOVBSG(uint32_t d);
  void MOVWSG(uint32_t d);
  void MOVLSG(uint32_t d);
  void MOVBS4(uint32_t d, uint32_t n);
  void MOVWS4(uint32_t d, uint32_t n);
  void MOVLS4(uint32_t m, uint32_t d, uint32_t n);
  void MOVBL4(uint32_t m, uint32_t d);
  void MOVWL4(uint32_t m, uint32_t d);
  void MOVLL4(uint32_t m, uint32_t d, uint32_t n);
  void MOVA(uint32_t d);
  void MOVT(uint32_t n);
  void MULL(uint32_t m, uint32_t n);
  void MULS(uint32_t m, uint32_t n);
  void MULU(uint32_t m, uint32_t n);
  void NEG(uint32_t m, uint32_t n);
  void NEGC(uint32_t m, uint32_t n);
  void NOT(uint32_t m, uint32_t n);
  void OR(uint32_t m, uint32_t n);
  void ORI(uint32_t i);
  void ORM(uint32_t i);
  void ROTCL(uint32_t n);
  void ROTCR(uint32_t n);
  void ROTL(uint32_t n);
  void ROTR(uint32_t n);
  void RTS();
  void SETT();
  void SHAL(uint32_t n);
  void SHAR(uint32_t n);
  void SHLL(uint32_t n);
  void SHLR(uint32_t n);
  void SLEEP();
  void STCMSR(uint32_t n);
  void STCMGBR(uint32_t n);
  void STCMVBR(uint32_t n);
  void STSMMACH(uint32_t n);
  void STSMMACL(uint32_t n);
  void STSMPR(uint32_t n);
  void SUB(uint32_t m, uint32_t n);
  void SUBC(uint32_t m, uint32_t n);
  void SUBV(uint32_t m, uint32_t n);
  void SWAPB(uint32_t m, uint32_t n);
  void SWAPW(uint32_t m, uint32_t n);
  void TAS(uint32_t n);
  void TST(uint32_t m, uint32_t n);
  void TSTI(uint32_t i);
  void TSTM(uint32_t i);
  void XOR(uint32_t m, uint32_t n);
  void XORI(uint32_t i);
  void XORM(uint32_t i);
  void XTRCT(uint32_t m, uint32_t n);
  // SH-3/SH-4 only.
  void LDCSR(uint16_t opcode);
  void LDCMSR(uint16_t opcode);
  void RTE();
  void TRAPA(uint32_t i);
  void STCRBANK(uint16_t opcode);
  void STCMRBANK(uint16_t opcode);
  void LDCRBANK(uint16_t opcode);
  void LDCMRBANK(uint16_t opcode);
  void SHAD(uint16_t opcode);
  void SHLD(uint16_t opcode);

  Sh3Bus &bus_;
  const Sh3Bus::Direct direct_;
  State s_;
  int icount_ = 0;
  uint64_t cycles_ = 0;
  // The timeslice in progress: cycles at its start, the cycles it was given, the cycles an abort took back.
  bool running_ = false, aborted_ = false;
  uint64_t slice_start_ = 0;
  int slice_budget_ = 0, slice_stolen_ = 0;
  std::optional<When> spin_end_;  // suspended until the spin-end timer fires (spin_until)
  uint32_t tra_ = 0, expevt_ = 0, intevt_ = 0, intevt2_ = 0;
  // Interrupt controller (sh34_base_device): full priority words as MAME's EXPPRI/INTPRI build them.
  uint32_t exception_priority_[kIntcCount] = {};
  bool exception_requesting_[kIntcCount] = {};
  int pending_irq_ = 0;
  bool test_irq_ = false;
  bool irq_line_state_[5] = {};
  bool irq_line_held_[5] = {};  // MAME's device_input m_curstate == HOLD_LINE
  std::FILE *trace_ = nullptr;
  bool trace_failed_ = false;
  bool observe_ = false;  // a trace or a watch: the loops' one test before each instruction
  std::vector<uint32_t> watched_;
  Watch watch_;
  bool watch_muted_ = false;  // mute_watch
  // One bit for each value of address bits 1-12: set where a watched instruction's are (none without a watch).
  static constexpr uint32_t kWatchFilterBits = 4096;
  std::array<uint64_t, kWatchFilterBits / 64> watch_filter_{};
  bool reported_unimplemented_ = false;

  // Cache timing: the recompiler's state that decides what it charges (run_until_cache).
  bool cache_timing_ = false;
  Sh7709sCache cache_;
  std::vector<uint32_t> pc_flushes_;
  int pending_ = 0;            // the front end's cycles of instructions run but not yet taken off icount (MAPVAR_CYCLES)
  uint32_t drc_pc_ = 0;        // m_sh2_state->pc as the generated code last stored it
  uint32_t arg0_ = 0;          // m_sh2_state->arg0: the last address access_penalty was given, or an opcode
  uint8_t slot_update_ = 0;    // what the generated code does after the delay slot in progress (run_until_cache)
  bool no_penalty_ = false;    // the instruction in progress reaches memory through a C function, or not at all
  bool interpreter_body_ = false;  // the instruction in progress is the interpreter's, called from generated code
  ShDrcCode code_;                 // the code the recompiler has compiled
  // The decode of each instruction code_ holds, from the opcode it was compiled from (op_info in sh3.cpp), so that the
  // instruction's decode need not wait for its fetch. Not state: made again from code_ (sync_desc_info).
  std::vector<uint32_t> desc_info_;
};

}  // namespace ibara
