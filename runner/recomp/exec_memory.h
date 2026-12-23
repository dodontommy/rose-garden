// The memory the recompiler's machine code lives in, never writable and executable at once.
//
// Code is generated into chunks of memory the recompiler maps itself (SLJIT's own allocators map them writable and
// executable together, or one mapping per function). A chunk is filled from its start; the pages holding code are
// read-only and executable, the pages after them read-write and empty. To add a block, the page the last block ended
// in is made writable (no code runs while the translator writes: one thread does both), SLJIT writes the block, and
// every page the block touches is made executable again. That is two protection changes per block translated, a few
// microseconds, and nothing at all while the code runs.
//
// - Windows: VirtualAlloc (read-write), then VirtualProtect between PAGE_READWRITE and PAGE_EXECUTE_READ, and
//   FlushInstructionCache after each block.
// - Linux: mmap (read-write, anonymous), then mprotect between PROT_READ|PROT_WRITE and PROT_READ|PROT_EXEC. A system
//   that refuses executable mappings this way (an SELinux policy with deny_execmem) leaves the recompiler unavailable.
// - macOS: mmap with MAP_JIT, which arm64 requires; the pages keep one mapping and the thread switches between writing
//   and executing them with pthread_jit_write_protect_np (Apple's W^X for JIT pages), then sys_icache_invalidate.
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

struct sljit_compiler;

namespace ibara::recomp {

class ExecMemory {
 public:
  static constexpr size_t kChunkSize = size_t{8} << 20;
  // `limit` bytes at most, in chunks of kChunkSize.
  explicit ExecMemory(size_t limit = size_t{64} << 20);
  ~ExecMemory();
  ExecMemory(const ExecMemory &) = delete;
  ExecMemory &operator=(const ExecMemory &) = delete;

  // Whether the system gave the first chunk and lets its pages switch to executable.
  bool available() const { return available_; }
  // A test switch (RoseGarden's self-test, engine-fallback): while on, memory made from now on is refused as a system
  // without executable memory refuses it (available() false).
  static void set_refused(bool on);
  static bool refused();
  // Writes the compiler's code into the arena and returns its entry, or null when the arena is full (the caller
  // forgets every block and calls reset) or SLJIT failed. The compiler is spent either way.
  void *generate(sljit_compiler *compiler);
  // Forgets all code: every chunk but the first is given back, the first is emptied.
  void reset();
  size_t used() const;

 private:
  struct Chunk {
    uint8_t *base = nullptr;
    size_t used = 0;
  };
  bool add_chunk();
  bool protect(uint8_t *from, uint8_t *to, bool executable);

  std::vector<Chunk> chunks_;
  size_t limit_;
  size_t page_ = 4096;
  bool available_ = false;
};

}  // namespace ibara::recomp
