#include "exec_memory.h"

#include <atomic>

#include "sljitLir.h"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <libkern/OSCacheControl.h>
#include <pthread.h>
#endif
#endif

namespace ibara::recomp {
namespace {

#if defined(__APPLE__) && defined(__aarch64__)
// One RWX mapping, W^X switched per thread: pthread_jit_write_protect_np sets it for every MAP_JIT page the thread
// touches, every board's. So the thread is left at executable whenever control leaves this class (the constructor and
// generate() end there, reset() changes nothing), and only generate() switches it to writable, while it writes.
constexpr bool kMapJit = true;
#else
constexpr bool kMapJit = false;
#endif

// A block of SH-3 code is at most a few kilobytes of machine code; a new chunk starts when less than this is left.
constexpr size_t kMinFree = size_t{256} << 10;

uint8_t *map_chunk(size_t size) {
#if defined(_WIN32)
  return static_cast<uint8_t *>(VirtualAlloc(nullptr, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
  int prot = PROT_READ | PROT_WRITE;
  int flags = MAP_PRIVATE | MAP_ANON;
#if defined(__APPLE__) && defined(__aarch64__)
  prot |= PROT_EXEC;
  flags |= MAP_JIT;
#endif
  void *p = mmap(nullptr, size, prot, flags, -1, 0);
  return p == MAP_FAILED ? nullptr : static_cast<uint8_t *>(p);
#endif
}

void unmap_chunk(uint8_t *base, size_t size) {
#if defined(_WIN32)
  (void)size;
  VirtualFree(base, 0, MEM_RELEASE);
#else
  munmap(base, size);
#endif
}

void flush_icache(uint8_t *from, size_t size) {
#if defined(_WIN32)
  FlushInstructionCache(GetCurrentProcess(), from, size);
#elif defined(__APPLE__)
  sys_icache_invalidate(from, size);
#else
  __builtin___clear_cache(reinterpret_cast<char *>(from), reinterpret_cast<char *>(from + size));
#endif
}

std::atomic<bool> g_refused{false};

}  // namespace

void ExecMemory::set_refused(bool on) { g_refused = on; }
bool ExecMemory::refused() { return g_refused; }

ExecMemory::ExecMemory(size_t limit) : limit_(limit) {
  if (g_refused) return;
#if defined(_WIN32)
  SYSTEM_INFO info;
  GetSystemInfo(&info);
  page_ = info.dwPageSize;
#else
  page_ = static_cast<size_t>(sysconf(_SC_PAGESIZE));
#endif
  if (!add_chunk()) return;
  // The system must let a page switch to writable and to executable. Executable last: under MAP_JIT the switch is
  // the thread's (pthread_jit_write_protect_np), not this mapping's, and every other board this thread runs needs its
  // code executable when this constructor returns; left at writable, the next block of another board run on this
  // thread is not executable and raises SIGBUS (findings.md, "Two boards on one thread"). generate() makes writable
  // what it writes, so ending at executable costs nothing on Windows and Linux either.
  uint8_t *p = chunks_[0].base;
  available_ = protect(p, p + page_, false) && protect(p, p + page_, true);
}

ExecMemory::~ExecMemory() {
  for (const Chunk &c : chunks_) unmap_chunk(c.base, kChunkSize);
}

bool ExecMemory::add_chunk() {
  if ((chunks_.size() + 1) * kChunkSize > limit_) return false;
  uint8_t *base = map_chunk(kChunkSize);
  if (!base) return false;
  chunks_.push_back(Chunk{base, 0});
  return true;
}

bool ExecMemory::protect(uint8_t *from, uint8_t *to, bool executable) {
  const auto mask = static_cast<uintptr_t>(page_ - 1);
  const uintptr_t start = reinterpret_cast<uintptr_t>(from) & ~mask;
  const uintptr_t end = (reinterpret_cast<uintptr_t>(to) + mask) & ~mask;
  if (start >= end) return true;
  if (kMapJit) {
#if defined(__APPLE__) && defined(__aarch64__)
    pthread_jit_write_protect_np(executable ? 1 : 0);
#endif
    return true;
  }
#if defined(_WIN32)
  DWORD old = 0;
  return VirtualProtect(reinterpret_cast<void *>(start), end - start, executable ? PAGE_EXECUTE_READ : PAGE_READWRITE,
                        &old) != 0;
#else
  return mprotect(reinterpret_cast<void *>(start), end - start,
                  executable ? (PROT_READ | PROT_EXEC) : (PROT_READ | PROT_WRITE)) == 0;
#endif
}

void *ExecMemory::generate(sljit_compiler *compiler) {
  if (!available_ || chunks_.empty()) return nullptr;
  if (kChunkSize - chunks_.back().used < kMinFree && !add_chunk()) return nullptr;
  Chunk &c = chunks_.back();
  uint8_t *start = c.base + ((c.used + 15) & ~size_t{15});
  uint8_t *end = c.base + kChunkSize;
  if (!protect(start, end, false)) return nullptr;
  sljit_generate_code_buffer buffer{start, static_cast<sljit_uw>(end - start), 0};
  void *code = sljit_generate_code(compiler, SLJIT_GENERATE_CODE_BUFFER, &buffer);
  const size_t size = code ? static_cast<size_t>(sljit_get_generated_code_size(compiler)) : 0;
  if (size) flush_icache(start, size);
  // The block's pages, and the code before it on the first of them, are executable again.
  const auto mask = static_cast<uintptr_t>(page_ - 1);
  uint8_t *first_page = reinterpret_cast<uint8_t *>(reinterpret_cast<uintptr_t>(start) & ~mask);
  if (!protect(first_page, size ? start + size : start, true)) return nullptr;
  if (!code) return nullptr;
  c.used = static_cast<size_t>(start - c.base) + size;
  return code;
}

void ExecMemory::reset() {
  while (chunks_.size() > 1) {
    unmap_chunk(chunks_.back().base, kChunkSize);
    chunks_.pop_back();
  }
  if (chunks_.empty()) return;
  chunks_[0].used = 0;
  // Under MAP_JIT nothing is changed: the switch is the thread's, and making it writable here would leave the code of
  // every other board this thread runs not executable (findings.md, "Two boards on one thread"); generate() makes
  // writable what it writes. Windows and Linux protect this mapping's own pages.
  if (!kMapJit) protect(chunks_[0].base, chunks_[0].base + kChunkSize, false);
}

size_t ExecMemory::used() const {
  size_t n = 0;
  for (const Chunk &c : chunks_) n += c.used;
  return n;
}

}  // namespace ibara::recomp
