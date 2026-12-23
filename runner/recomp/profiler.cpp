#include "profiler.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <thread>
#include <unordered_map>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
// windows.h first
#include <dbghelp.h>
#include <timeapi.h>
#endif

namespace ibara::recomp {

#if defined(_WIN32)

struct Profiler::Impl {
  HANDLE target = nullptr;
  std::thread thread;
  std::atomic<bool> running{false};
  // (leaf address, called from machine code) -> weight; and the function machine code called -> weight. A sample
  // weighs the CPU cycles the thread ran since the one before (QueryThreadCycleTime), so time the thread spent waiting
  // for a core, on a busy machine, counts nowhere.
  std::unordered_map<uint64_t, uint64_t> leaf, leaf_from_jit, called;
  uint64_t samples = 0, jit = 0, weight = 0, last_cycles = 0;
  double cpu_seconds = 0;  // the thread's user and kernel time while profiled
  ULONGLONG started_time = 0;

  static ULONGLONG thread_time(HANDLE t) {
    FILETIME c, e, k, u;
    if (!GetThreadTimes(t, &c, &e, &k, &u)) return 0;
    auto v = [](const FILETIME &f) { return (ULONGLONG{f.dwHighDateTime} << 32) | f.dwLowDateTime; };
    return v(k) + v(u);
  }

  // Machine code made at run time: executable memory that is not part of a loaded image.
  static bool generated(uint64_t ip) {
    MEMORY_BASIC_INFORMATION m;
    if (!VirtualQuery(reinterpret_cast<void *>(ip), &m, sizeof m)) return false;
    return m.Type == MEM_PRIVATE && (m.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE));
  }

  void sample() {
    if (SuspendThread(target) == static_cast<DWORD>(-1)) return;
    ULONG64 cycles = 0;
    QueryThreadCycleTime(target, &cycles);
    const uint64_t w = cycles - last_cycles;
    last_cycles = cycles;
    if (w == 0) {
      ResumeThread(target);
      return;
    }
    CONTEXT ctx{};
    ctx.ContextFlags = CONTEXT_FULL;
    if (!GetThreadContext(target, &ctx)) {
      ResumeThread(target);
      return;
    }
    const uint64_t ip0 = ctx.Rip;
    bool in_jit = generated(ip0);
    uint64_t below = 0;  // the function machine code called, when a frame above the leaf is machine code
    if (!in_jit) {
      uint64_t last = ip0;
      for (int depth = 0; depth < 48; ++depth) {
        DWORD64 base = 0;
        PRUNTIME_FUNCTION fe = RtlLookupFunctionEntry(ctx.Rip, &base, nullptr);
        if (!fe) {
          ctx.Rip = *reinterpret_cast<DWORD64 *>(ctx.Rsp);
          ctx.Rsp += 8;
        } else {
          void *handler = nullptr;
          DWORD64 frame = 0;
          RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, ctx.Rip, fe, &ctx, &handler, &frame, nullptr);
        }
        if (ctx.Rip == 0) break;
        if (generated(ctx.Rip)) {
          below = last;
          break;
        }
        last = ctx.Rip;
      }
    }
    ResumeThread(target);
    ++samples;
    weight += w;
    if (in_jit) {
      jit += w;
    } else if (below) {
      leaf_from_jit[ip0] += w;
      called[below] += w;
    } else {
      leaf[ip0] += w;
    }
  }
};

Profiler::Profiler() : impl_(std::make_unique<Impl>()) {}

Profiler::~Profiler() { stop(); }

void Profiler::start() {
  Impl &p = *impl_;
  if (p.running) return;
  DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &p.target,
                  THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, 0);
  p.running = true;
  ULONG64 cycles = 0;
  QueryThreadCycleTime(p.target, &cycles);
  p.last_cycles = cycles;
  p.started_time = Impl::thread_time(p.target);
  timeBeginPeriod(1);
  p.thread = std::thread([&p] {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    while (p.running) {
      Sleep(1);
      p.sample();
    }
  });
}

void Profiler::stop() {
  Impl &p = *impl_;
  if (!p.running) return;
  p.running = false;
  p.thread.join();
  p.cpu_seconds += static_cast<double>(Impl::thread_time(p.target) - p.started_time) * 1e-7;
  timeEndPeriod(1);
  CloseHandle(p.target);
  p.target = nullptr;
}

namespace {

std::string symbol(uint64_t ip) {
  static bool ready = false;
  if (!ready) {
    SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
    SymInitialize(GetCurrentProcess(), nullptr, TRUE);
    ready = true;
  }
  alignas(SYMBOL_INFO) char buffer[sizeof(SYMBOL_INFO) + 512];
  auto *s = reinterpret_cast<SYMBOL_INFO *>(buffer);
  s->SizeOfStruct = sizeof(SYMBOL_INFO);
  s->MaxNameLen = 511;
  DWORD64 displacement = 0;
  std::string name = "?";
  IMAGEHLP_MODULE64 m{};
  m.SizeOfStruct = sizeof m;
  if (SymGetModuleInfo64(GetCurrentProcess(), ip, &m)) name = std::string("[") + m.ModuleName + "]";
  if (SymFromAddr(GetCurrentProcess(), ip, &displacement, s)) {
    // A name far from the address is only the nearest one before code without symbols.
    if (displacement < 0x4000) return std::string(s->Name, s->NameLen);
    name += " near " + std::string(s->Name, s->NameLen);
  }
  // The source file, for code the symbols do not name.
  IMAGEHLP_LINE64 line{};
  line.SizeOfStruct = sizeof line;
  DWORD column = 0;
  if (SymGetLineFromAddr64(GetCurrentProcess(), ip, &column, &line) && line.FileName) name += std::string(" ") + line.FileName;
  return name;
}

std::string part(const std::string &f) {
  auto has = [&f](const char *s) { return f.find(s) != std::string::npos; };
  if (has("Cv1kBlitter") || has("draw_sprite") || has("draw_rows") || has("fast::") || has("blit_simd") ||
      has("cv1k_blitter") || has("calculate_vram_accesses"))
    return "blitter";
  if (has("Ymz770") || has("mpeg") || has("Mpeg") || has("ymz770")) return "sound chip";
  if (has("Sh7709sCache")) return "cache model";
  if (has("ShDrcCode")) return "code model (ShDrcCode)";
  if (has("Cv1kBus") || has("Sh7709sOnChip") || has("Rtc9701") || has("NandFlash")) return "bus and devices";
  if (has("ibara::Sh3::")) return "interpreter (Sh3)";
  if (has("recomp::Engine")) return "engine";
  if (has("recomp::Stepper")) return "interpreter (stepper)";
  if (has("sljit") || has("Translator") || has("Emitter") || has("ExecMemory")) return "translating";
  if (has("PlayMachine") || has("Machine::run_frame")) return "frame loop";
  if (has("recomp::")) return "recompiler helpers";
  if (has("sljit")) return "translating";
  if (has("mem") || has("[ntdll]") || has("[KERNEL") || has("[VCRUNTIME") || has("[ucrtbase")) return "C library and system";
  return "other";
}

}  // namespace

std::string Profiler::report(const std::string &title) {
  Impl &p = *impl_;
  std::map<std::string, uint64_t> parts, functions;
  std::map<std::string, uint64_t> called_parts;
  for (const auto &[ip, n] : p.leaf) {
    const std::string f = symbol(ip);
    parts[part(f)] += n;
    functions[f] += n;
  }
  for (const auto &[ip, n] : p.leaf_from_jit) {
    const std::string f = symbol(ip);
    parts["called from blocks: " + part(f)] += n;
    functions["(from blocks) " + f] += n;
  }
  for (const auto &[ip, n] : p.called) called_parts[symbol(ip)] += n;
  parts["blocks (machine code)"] += p.jit;
  const double total = p.weight ? static_cast<double>(p.weight) : 1.0;
  char head[200];
  // The cycles too: on a machine whose clock moves with its load, they say the work better than the seconds.
  std::snprintf(head, sizeof head, "profile %s: %llu samples, %.2f s of the thread's CPU time, %.2f G cycles\n",
                title.c_str(), static_cast<unsigned long long>(p.samples), p.cpu_seconds,
                static_cast<double>(p.weight) / 1e9);
  std::string out = head;
  auto sorted = [](const std::map<std::string, uint64_t> &m) {
    std::vector<std::pair<uint64_t, std::string>> v;
    for (const auto &[k, n] : m) v.emplace_back(n, k);
    std::sort(v.rbegin(), v.rend());
    return v;
  };
  char line[700];
  for (const auto &[n, k] : sorted(parts)) {
    std::snprintf(line, sizeof line, "  part %6.2f%%  %s\n", 100.0 * static_cast<double>(n) / total, k.c_str());
    out += line;
  }
  int shown = 0;
  for (const auto &[n, k] : sorted(functions)) {
    if (++shown > 45) break;
    std::snprintf(line, sizeof line, "  func %6.2f%%  %s\n", 100.0 * static_cast<double>(n) / total, k.c_str());
    out += line;
  }
  shown = 0;
  for (const auto &[n, k] : sorted(called_parts)) {
    if (++shown > 15) break;
    std::snprintf(line, sizeof line, "  callee %6.2f%%  %s\n", 100.0 * static_cast<double>(n) / total, k.c_str());
    out += line;
  }
  p.leaf.clear();
  p.leaf_from_jit.clear();
  p.called.clear();
  p.samples = p.jit = p.weight = 0;
  p.cpu_seconds = 0;
  return out;
}

#else

struct Profiler::Impl {};
Profiler::Profiler() : impl_(std::make_unique<Impl>()) {}
Profiler::~Profiler() = default;
void Profiler::start() {}
void Profiler::stop() {}
std::string Profiler::report(const std::string &title) { return "profile " + title + ": not on this system\n"; }

#endif

}  // namespace ibara::recomp
