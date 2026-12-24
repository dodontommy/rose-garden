#include "machine_engine.h"

#include <memory>

#include "engine.h"
#include "exec_memory.h"
#include "translator.h"

namespace ibara::recomp {
namespace {

// The machine's CPU engine: the code memory the translator reads (the machine's own ROM and RAM) and the Engine.
class MachineEngine final : public CpuEngine {
 public:
  // A frame of the board is 16.7 ms; the recompiler's frame of play takes 1-3 ms on the PC findings.md measures.
  static constexpr uint64_t kTranslatePerFrame = 3'000'000;  // nanoseconds

  explicit MachineEngine(const CpuEngineParts &p)
      : code_(p.roms.program, p.work_ram, Cv1kBus::kRamBase + p.roms.game->idle_ram_offset),
        engine_(p.cpu, code_, p.bus.direct) {}
  bool available() const { return engine_.available(); }

  void run_until(uint64_t target) override { engine_.run_until(target); }
  // Every block from RAM is compared with RAM before it next runs.
  void ram_changed() override { engine_.ram_changed(); }
  // The blocks were made for the code model and the RAM before the load: none is kept.
  void state_loaded() override {
    engine_.forget_all();
    engine_.ram_changed();
  }
  // Blocks made before were made without regard to the instructions watched now (Engine::translate).
  void watch_changed() override { engine_.forget_all(); }
  void code_cut(size_t size) override {
    engine_.code_cut(size);
    engine_.ram_changed();
  }
  const char *name() const override { return "recompiler"; }
  // No hitch: at most kTranslatePerFrame of a frame goes to translating; what is left runs on the interpreter's loop
  // this frame and is translated in the next ones.
  void begin_frame() override { engine_.set_translate_budget(kTranslatePerFrame); }
  Stats stats() const override {
    const Engine::Stats &s = engine_.stats();
    return {.blocks = s.blocks,
            .make_ns = s.translate_ns,
            .flushes = s.flushes,
            .remade = s.retranslated,
            .deferred = s.deferred,
            .code_bytes = engine_.code_bytes()};
  }

 private:
  Cv1kCodeMemory code_;
  Engine engine_;
};

}  // namespace

bool use_recompiler(Machine &machine) {
  bool ok = false;
  machine.set_cpu_engine([&ok](const CpuEngineParts &p) -> std::unique_ptr<CpuEngine> {
    auto e = std::make_unique<MachineEngine>(p);
    if (!e->available()) return nullptr;
    ok = true;
    return e;
  });
  return ok;
}

bool recompiler_available() {
  ExecMemory probe(ExecMemory::kChunkSize);
  return probe.available();
}

void refuse_exec_memory(bool on) { ExecMemory::set_refused(on); }

}  // namespace ibara::recomp
