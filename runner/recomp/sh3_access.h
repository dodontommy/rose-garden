// The recompiler's way into the CPU (runner/sh3.h makes it a friend): its registers and the state that decides its
// timing, and the interpreter's own bodies, which the recompiler calls for whatever it does not translate. Nothing
// here changes what the CPU does; it only names what is there.
#pragma once
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "sh3.h"

namespace ibara::recomp {

struct Sh3Access {
  using State = Sh3::State;

  static State &s(Sh3 &c) { return c.s_; }
  static const State &s(const Sh3 &c) { return c.s_; }
  static Sh3Bus &bus(Sh3 &c) { return c.bus_; }

  // Every field below is a reference to the CPU's own.
  static int &icount(Sh3 &c) { return c.icount_; }
  static uint64_t &cycles(Sh3 &c) { return c.cycles_; }
  static bool &running(Sh3 &c) { return c.running_; }
  static bool &aborted(Sh3 &c) { return c.aborted_; }
  static uint64_t &slice_start(Sh3 &c) { return c.slice_start_; }
  static int &slice_budget(Sh3 &c) { return c.slice_budget_; }
  static int &slice_stolen(Sh3 &c) { return c.slice_stolen_; }
  static std::optional<When> &spin_end(Sh3 &c) { return c.spin_end_; }
  static uint32_t &tra(Sh3 &c) { return c.tra_; }
  static uint32_t &expevt(Sh3 &c) { return c.expevt_; }
  static uint32_t &intevt(Sh3 &c) { return c.intevt_; }
  static uint32_t &intevt2(Sh3 &c) { return c.intevt2_; }
  static uint32_t *exception_priority(Sh3 &c) { return c.exception_priority_; }
  static bool *exception_requesting(Sh3 &c) { return c.exception_requesting_; }
  static int &pending_irq(Sh3 &c) { return c.pending_irq_; }
  static bool &test_irq(Sh3 &c) { return c.test_irq_; }
  static bool *irq_line_state(Sh3 &c) { return c.irq_line_state_; }
  static bool *irq_line_held(Sh3 &c) { return c.irq_line_held_; }
  static std::FILE *trace(Sh3 &c) { return c.trace_; }
  static bool observe(const Sh3 &c) { return c.observe_; }  // a trace or a watch (Sh3::set_watch)
  static const std::vector<uint32_t> &watched(const Sh3 &c) { return c.watched_; }
  static bool &reported_unimplemented(Sh3 &c) { return c.reported_unimplemented_; }
  static bool cache_timing(const Sh3 &c) { return c.cache_timing_; }
  static Sh7709sCache &cache(Sh3 &c) { return c.cache_; }
  static const std::vector<uint32_t> &pc_flushes(Sh3 &c) { return c.pc_flushes_; }
  static int &pending(Sh3 &c) { return c.pending_; }
  static uint32_t &drc_pc(Sh3 &c) { return c.drc_pc_; }
  static uint32_t &arg0(Sh3 &c) { return c.arg0_; }
  static uint8_t &slot_update(Sh3 &c) { return c.slot_update_; }
  static bool &no_penalty(Sh3 &c) { return c.no_penalty_; }
  static bool &interpreter_body(Sh3 &c) { return c.interpreter_body_; }
  static ShDrcCode &code(Sh3 &c) { return c.code_; }

  // The byte offset of a field from the CPU object's start, the same for every CPU: generated code addresses the
  // CPU's fields from one base register holding the CPU's address.
  static ptrdiff_t offset(Sh3 &c, const void *field) {
    return reinterpret_cast<const char *>(field) - reinterpret_cast<const char *>(&c);
  }

  // The interpreter's bodies.
  static void trace_line(Sh3 &c) { c.trace_line(); }
  static void observe_line(Sh3 &c) { c.observe(); }
  static void execute_one(Sh3 &c, uint16_t opcode) { c.execute_one(opcode); }
  static void check_pending_irq(Sh3 &c) { c.check_pending_irq(); }
  static uint8_t read_byte(Sh3 &c, uint32_t a) { return c.read_byte(a); }
  static uint16_t read_word(Sh3 &c, uint32_t a) { return c.read_word(a); }
  static uint32_t read_long(Sh3 &c, uint32_t a) { return c.read_long(a); }
  static void write_byte(Sh3 &c, uint32_t a, uint8_t d) { c.write_byte(a, d); }
  static void write_word(Sh3 &c, uint32_t a, uint16_t d) { c.write_word(a, d); }
  static void write_long(Sh3 &c, uint32_t a, uint32_t d) { c.write_long(a, d); }
  static void drc_check_irq(Sh3 &c) { c.drc_check_irq(); }
  static uint32_t drc_nocode(Sh3 &c) { return c.drc_nocode(); }
};

}  // namespace ibara::recomp
