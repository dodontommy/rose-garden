// ibara-recomp-check --rom-dir DIR --inputs FILE --frames N [--game SET] [--cpu-timing interpreter|cache]
//                    [--check-from N] [--first N] [--every N] [--time-every N] [--no-lockstep] [--no-blocks]
//                    [--speed] [--profile]
//
// The recompiler's proof (README.md). Plays a scenario (the inputs file of ibara-headless) on the interpreter; for
// every block reached it runs the interpreter and the translated block from the same state, the second on the bus
// accesses the first recorded, and compares every register, the cycle count and each access in order. The first
// difference is named (block, instruction, register) and the program stops with exit 1. Beside it a Machine, the
// headless runner's own, plays the same inputs, and the CPU and RAM of the two must be alike at the end of every frame:
// the proof's copy of the machine's loops is the machine's.
//
// --first N --every N: check every run of a block for its first N runs, then one in N (default: every run).
// --time-every N: time one checked run in N again on its recording, the interpreter's loop against the machine code
//   (the block-only speed; default 0, none). A timed run leaves blocks translated from RAM as neither run ends with,
//   so after each the checker moves the engine's epoch on (every RAM block compared again): the proof leaves it off,
//   to test the engine's long trust in an unchanged epoch as play does.
// --check-from N: blocks and their proof from frame N on; the frames before run the interpreter's loops alone (still
//   compared with the Machine), so a long scenario can be proven in pieces side by side.
// --no-lockstep: no Machine beside it.
// --no-blocks: no blocks, every instruction through the proof's copy of the interpreter's loops (the lockstep then
//   proves that copy alone).
// --speed: no proof; plays the scenario on the recompiler (its CPU on the board's bus, no ProbeBus between) and then on
//   a Machine and gives both speeds.
// --profile: with --speed, samples where the time goes in each of the two plays (profiler.h) and prints it.
// --written-over: no scenario (no --inputs); runs the check's own programs that write over translated code
//   (written_over.h) under the proof, `--frames` frames each (default 3).
// --forms: no scenario; runs the check's own program that runs every instruction form the translator makes machine
//   code for, with varied operands (every_form.h), under the proof, `--frames` frames (default 8).
// With --written-over or --forms, --rom-dir may be left out: the board then holds blank ROMs (zeros), which neither
//   program reads (they run from work RAM). So both run where there is no ROM set: GitHub's machines, at every push.
// Prints what it found as `key: value` lines, then the same as one JSON line (`json: {...}`). Exit 0 with no
// difference, 1 with one, 2 for a bad command line or ROM set.
#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include "block_check.h"
#include "every_form.h"
#include "profiler.h"
#include "game.h"
#include "machine.h"
#include "play_machine.h"
#include "power_on_clock.h"
#include "roms.h"
#include "written_over.h"

// The Machine's CPU, to compare the two at the end of each frame. Machine keeps it private and has no reason to show
// it; this reads it the one way C++ allows from outside (an explicit instantiation may name a private member).
namespace {
template <typename Tag, typename Tag::type Member>
struct Reach {
  friend typename Tag::type reach(Tag) { return Member; }
};
struct MachineCpu {
  using type = std::unique_ptr<ibara::Sh3> ibara::Machine::*;
  friend type reach(MachineCpu);
};
template struct Reach<MachineCpu, &ibara::Machine::cpu_>;
}  // namespace

namespace {

using ibara::recomp::BlockChecker;
using ibara::recomp::CpuSnap;
using ibara::recomp::Engine;
using ibara::recomp::PlayMachine;

struct InputEvent {
  uint64_t frame;
  ibara::Button button;
  bool down;
};

int fail(int code, const std::string &message) {
  std::fprintf(stderr, "ibara-recomp-check: %s\n", message.c_str());
  return code;
}

std::optional<uint64_t> number(const std::string &s) {
  uint64_t v = 0;
  auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
  if (ec != std::errc() || end != s.data() + s.size()) return std::nullopt;
  return v;
}

std::string read_inputs(const std::filesystem::path &path, std::vector<InputEvent> &out) {
  std::ifstream in(path);
  if (!in) return "cannot open the inputs file " + path.string();
  std::string line;
  for (int n = 1; std::getline(in, line); ++n) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.find_first_not_of(" \t") == std::string::npos) continue;
    std::istringstream fields(line);
    std::string frame, button, value;
    fields >> frame >> button >> value;
    const auto f = number(frame);
    const auto b = ibara::button_from_name(button);
    if (!f || !b || (value != "0" && value != "1"))
      return "inputs line " + std::to_string(n) + " is not `<frame> <button> <0|1>`";
    out.push_back({*f, *b, value == "1"});
  }
  return {};
}

// The name of an instruction the translator hands to the interpreter (translator.cpp, `body`; in the cache timing
// also every one MAME runs as a C function, drc_ops.cpp `cfunc`).
std::string handed_name(uint16_t op) {
  const uint32_t lo8 = op & 0xff, lo4 = op & 15;
  char other[16];
  std::snprintf(other, sizeof other, "op %04X", op);
  switch (op >> 12) {
    case 0:
      if ((lo8 & 0x8f) == 0x82) return "STC Rm_BANK,Rn";
      if (lo8 == 0x83) return "PREF";
      if (lo8 == 0xc3) return "MOVCA.L";
      if ((lo8 & 0x7f) == 0x38) return "LDTLB";
      if ((lo8 & 0x7f) == 0x48) return "CLRS";
      if ((lo8 & 0x7f) == 0x58) return "SETS";
      if ((lo8 & 0x7f) == 0x5a || (lo8 & 0x7f) == 0x6a) return "STS FPUL/FPSCR";
      if (lo4 == 0xf) return "MAC.L";
      return other;
    case 3:
      if (lo4 == 4) return "DIV1";
      if (lo4 == 0xb) return "SUBV";
      if (lo4 == 0xf) return "ADDV";
      return other;
    case 4:
      if (lo4 == 0xc) return "SHAD";
      if (lo4 == 0xd) return "SHLD";
      if (lo4 == 0xf) return "MAC.W";
      if ((lo8 & 0x8f) == 0x8e) return "LDC Rm,Rn_BANK";
      if ((lo8 & 0x8f) == 0x83) return "STC.L Rm_BANK,@-Rn";
      if ((lo8 & 0x8f) == 0x87) return "LDC.L @Rm+,Rn_BANK";
      if (lo8 == 0x32 || lo8 == 0x33 || lo8 == 0x43 || lo8 == 0xf2) return "STC.L SGR/SSR/SPC/DBR,@-Rn";
      if (lo8 == 0x37 || lo8 == 0x47 || lo8 == 0xf6) return "LDC.L @Rm+,SSR/SPC/DBR";
      if (lo8 == 0x52 || lo8 == 0x56 || lo8 == 0x62 || lo8 == 0x66) return "FPUL/FPSCR to or from memory";
      if (lo8 == 0x6a || lo8 == 0x5a) return "LDS FPSCR/FPUL";
      if (lo8 == 0xfa) return "LDC Rm,DBR";
      return other;
    case 15: return "floating point";
    default: return other;
  }
}

double seconds_since(std::chrono::steady_clock::time_point t) {
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count();
}

std::string json_escape(const std::string &s) {
  std::string o;
  for (char c : s) {
    if (c == '"' || c == '\\') o += '\\';
    if (c == '\n') {
      o += "\\n";
      continue;
    }
    o += c;
  }
  return o;
}

int run(int argc, char **argv) {
  std::map<std::string, std::string> opt;
  bool lockstep = true, speed = false, no_blocks = false, profile = false, written_over = false, forms = false;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--no-lockstep") {
      lockstep = false;
    } else if (a == "--written-over") {
      written_over = true;
      lockstep = false;
    } else if (a == "--forms") {
      forms = true;
      lockstep = false;
    } else if (a == "--speed") {
      speed = true;
    } else if (a == "--profile") {
      profile = true;
    } else if (a == "--no-blocks") {
      no_blocks = true;
    } else if (a.rfind("--", 0) == 0 && i + 1 < argc) {
      opt[a] = argv[++i];
    } else {
      return fail(2, "unknown argument `" + a + "`");
    }
  }
  if (written_over && forms) return fail(2, "--written-over and --forms are two runs");
  const bool own = written_over || forms;  // a program of the check's own: no scenario, no ROM set needed
  if (written_over && !opt.count("--frames")) opt["--frames"] = "3";
  if (forms && !opt.count("--frames")) opt["--frames"] = "8";
  for (const char *k : {"--rom-dir", "--inputs", "--frames"})
    if (!opt.count(k) && !(own && std::string(k) != "--frames")) return fail(2, std::string("missing ") + k);
  const auto frames = number(opt["--frames"]);
  if (!frames || *frames == 0) return fail(2, "--frames takes a positive whole number");
  const ibara::Game *game = &ibara::game_ibara();
  if (opt.count("--game") && !(game = ibara::find_game(opt["--game"]))) return fail(2, "unknown --game");
  const std::string timing = opt.count("--cpu-timing") ? opt["--cpu-timing"] : "interpreter";
  if (timing != "interpreter" && timing != "cache") return fail(2, "--cpu-timing takes interpreter or cache");
  const bool cache = timing == "cache";
  const uint64_t first = opt.count("--first") ? number(opt["--first"]).value_or(1) : 1;
  const uint64_t every = opt.count("--every") ? number(opt["--every"]).value_or(1) : 1;
  const uint64_t time_every = opt.count("--time-every") ? number(opt["--time-every"]).value_or(0) : 0;
  const uint64_t check_from = opt.count("--check-from") ? number(opt["--check-from"]).value_or(1) : 1;
  if (check_from > *frames) return fail(2, "--check-from is past --frames");

  std::vector<InputEvent> events;
  if (!own)
    if (std::string e = read_inputs(opt["--inputs"], events); !e.empty()) return fail(2, e);
  ibara::RtcTime clock;
  if (std::string e = ibara::power_on_time(clock); !e.empty()) return fail(2, e);
  auto load = [&]() {
    if (!opt.count("--rom-dir")) {  // blank ROMs, of the sizes the board takes (only an own program runs on them)
      using R = ibara::Roms;
      return R::from_files(std::vector<uint8_t>(R::kProgramSize), std::vector<uint8_t>(R::kNandSize),
                           std::vector<uint8_t>(R::kSoundHalf), std::vector<uint8_t>(R::kSoundHalf), *game);
    }
    return ibara::Roms::load(std::filesystem::path(opt["--rom-dir"]), *game);
  };
  std::unique_ptr<PlayMachine> play;
  std::unique_ptr<ibara::Machine> machine;
  try {
    play = std::make_unique<PlayMachine>(load(), clock, cache, !speed);
    if (lockstep || speed) {
      machine = std::make_unique<ibara::Machine>(load(), clock);
      machine->set_cpu_timing(cache ? ibara::Machine::CpuTiming::cache : ibara::Machine::CpuTiming::interpreter);
    }
  } catch (const ibara::RomError &e) {
    return fail(2, e.what());
  }
  Engine &engine = play->engine();
  if (!engine.available()) return fail(1, "the system gives no executable memory: nothing to prove");

  std::printf("game: %s\ntiming: %s\nframes: %llu\n", std::string(game->id).c_str(), timing.c_str(),
              static_cast<unsigned long long>(*frames));
  std::string difference;
  uint64_t difference_frame = 0;
  double play_seconds = 0, machine_seconds = 0;

  BlockChecker checker(engine, play->probe());
  // The speed figure is play's: chains as long as they go (the checker, which bounds them, does not run).
  if (speed) engine.set_link_budget(Engine::kNoLinkBudget);
  checker.set_sampling(first, every);
  checker.set_timing(time_every);
  std::vector<uint64_t> handed_ops(65536, 0);
  engine.set_handed_count(&handed_ops);
  if (own) {
    // The check's own programs that write over code (written_over.h), `--frames` frames each; or the one that runs
    // every form (every_form.h).
    engine.set_block_runner(&checker);
    std::string report;
    const std::string d = written_over ? ibara::recomp::run_written_over(*play, checker, *frames, report)
                                       : ibara::recomp::run_every_form(*play, checker, *frames, report);
    const Engine::Stats &s = engine.stats();
    std::fputs(report.c_str(), stdout);
    // The machine code's host, for the CI workflow's runs on each (packaging/recomp_check.py).
#if defined(__aarch64__) || defined(_M_ARM64)
    const char *host = "arm64";
#elif defined(__x86_64__) || defined(_M_X64)
    const char *host = "x86-64";
#else
    const char *host = "other";
#endif
    std::printf("host: %s\n", host);
    {
      std::map<std::string, uint64_t> by_name;
      for (uint32_t op = 0; op < 65536; ++op)
        if (handed_ops[op]) by_name[handed_name(static_cast<uint16_t>(op))] += handed_ops[op];
      std::string list;
      for (const auto &[name, n] : by_name) list += (list.empty() ? "" : ", ") + name + " " + std::to_string(n);
      std::printf("handed, by instruction: %s\n", list.empty() ? "none" : list.c_str());
    }
    std::printf("checked: %llu block runs (%llu instructions, %llu links), %llu blocks translated, %llu flushes\n",
                static_cast<unsigned long long>(checker.checked()),
                static_cast<unsigned long long>(checker.checked_instructions()),
                static_cast<unsigned long long>(checker.checked_links()),
                static_cast<unsigned long long>(s.blocks), static_cast<unsigned long long>(s.flushes));
    std::printf("checker: %llu epoch moves, %llu ranges marked after an early stop; %llu code writes, "
                "%llu RAM checks before a run, %llu retranslated\n",
                static_cast<unsigned long long>(checker.epoch_moves()),
                static_cast<unsigned long long>(checker.unseen_marks()),
                static_cast<unsigned long long>(s.code_writes), static_cast<unsigned long long>(s.ram_checks),
                static_cast<unsigned long long>(s.retranslated));
    if (d.empty())
      std::printf("result: no difference\n");
    else
      std::printf("result: DIFFERENCE: %s\n", d.c_str());
    std::printf("json: {\"game\": \"%s\", \"timing\": \"%s\", \"written_over\": %s, \"forms\": %s, \"checked\": %llu, "
                "\"difference\": \"%s\"}\n",
                std::string(game->id).c_str(), timing.c_str(), written_over ? "true" : "false",
                forms ? "true" : "false", static_cast<unsigned long long>(checker.checked()), json_escape(d).c_str());
    return d.empty() ? 0 : 1;
  }
  // Before --check-from: no blocks (the interpreter's loops alone, still compared with the Machine every frame).
  auto begin_checking = [&] {
    if (!speed) engine.set_block_runner(&checker);
    engine.set_blocks(!no_blocks);
    engine.stats() = Engine::Stats{};
  };
  if (check_from <= 1) {
    begin_checking();
  } else {
    engine.set_blocks(false);
  }

  ibara::recomp::Profiler profiler;
  std::string profiles;
  if (profile && speed) profiler.start();
  size_t next = 0;
  auto start = std::chrono::steady_clock::now();
  for (uint64_t frame = 1; frame <= *frames; ++frame) {
    if (frame == check_from && check_from > 1) {
      begin_checking();
      start = std::chrono::steady_clock::now();
    }
    for (size_t k = next; k < events.size() && events[k].frame == frame; ++k) {
      play->set_button(events[k].button, events[k].down);
      if (machine && !speed) machine->set_button(events[k].button, events[k].down);
    }
    while (next < events.size() && events[next].frame <= frame) ++next;
    play->run_frame();
    if (!checker.first_difference().empty()) {
      difference = checker.first_difference();
      difference_frame = frame;
      break;
    }
    if (machine && !speed) {
      machine->run_frame();
      ibara::Sh3 &theirs = *((*machine).*reach(MachineCpu{}));
      CpuSnap a, b;
      a.take(theirs, nullptr);
      b.take(play->cpu(), nullptr);
      std::string d = b.differs(a);
      if (d.empty() && machine->ram_crc() != play->ram_crc()) d = "work RAM";
      if (!d.empty()) {
        difference = "the proof's machine and the headless runner's part ways at the end of the frame (\"interpreter\" "
                     "is the runner's, \"block\" the proof's): " + d;
        difference_frame = frame;
        break;
      }
    }
    if (frame % 1000 == 0) std::fprintf(stderr, "frame %llu\n", static_cast<unsigned long long>(frame));
  }
  play_seconds = seconds_since(start);
  if (profile && speed) {
    profiler.stop();
    profiles += profiler.report("recompiler");
  }
  if (speed && machine) {
    // The same inputs on the interpreter alone.
    if (profile) profiler.start();
    const auto t = std::chrono::steady_clock::now();
    next = 0;
    for (uint64_t frame = 1; frame <= *frames; ++frame) {
      for (; next < events.size() && events[next].frame == frame; ++next)
        machine->set_button(events[next].button, events[next].down);
      machine->run_frame();
    }
    machine_seconds = seconds_since(t);
    if (profile) {
      profiler.stop();
      profiles += profiler.report("interpreter");
    }
  }
  std::fputs(profiles.c_str(), stdout);

  const Engine::Stats &s = engine.stats();
  const double handed_share = s.block_instructions ? 100.0 * static_cast<double>(s.block_handed) /
                                                         static_cast<double>(s.block_instructions)
                                                   : 0.0;
  const uint64_t run_total = s.run_translated + s.run_handed + s.stepped;
  const double interp_share =
      run_total ? 100.0 * static_cast<double>(s.run_handed + s.stepped) / static_cast<double>(run_total) : 0.0;
  std::printf("blocks: %llu\n", static_cast<unsigned long long>(s.blocks));
  std::printf("block instructions: %llu\n", static_cast<unsigned long long>(s.block_instructions));
  std::printf("handed to the interpreter: %llu (%.2f%%)\n", static_cast<unsigned long long>(s.block_handed),
              handed_share);
  std::printf("translate: %.1f ms (%.1f us a block)\n", static_cast<double>(s.translate_ns) / 1e6,
              s.blocks ? static_cast<double>(s.translate_ns) / 1e3 / static_cast<double>(s.blocks) : 0.0);
  std::printf("retranslated: %llu\nflushes: %llu\n", static_cast<unsigned long long>(s.retranslated),
              static_cast<unsigned long long>(s.flushes));
  std::printf("from RAM: %llu blocks, %llu checks before a run (%llu bytes compared)\n",
              static_cast<unsigned long long>(s.ram_blocks), static_cast<unsigned long long>(s.ram_checks),
              static_cast<unsigned long long>(s.ram_check_bytes));
  std::printf("links: %llu blocks entered by a link, %llu links looked up by the engine (%llu to a register's target), "
              "%llu found in the jump cache (%llu engine runs); %llu code writes\n",
              static_cast<unsigned long long>(s.links), static_cast<unsigned long long>(s.link_lookups),
              static_cast<unsigned long long>(s.link_dynamic), static_cast<unsigned long long>(s.link_jump_cache),
              static_cast<unsigned long long>(s.runs), static_cast<unsigned long long>(s.code_writes));
  std::printf("run: %llu translated, %llu handed from blocks, %llu stepped (%.2f%% by the interpreter)\n",
              static_cast<unsigned long long>(s.run_translated), static_cast<unsigned long long>(s.run_handed),
              static_cast<unsigned long long>(s.stepped), interp_share);
  std::map<std::string, uint64_t> by_name;
  for (uint32_t op = 0; op < 65536; ++op)
    if (handed_ops[op]) by_name[handed_name(static_cast<uint16_t>(op))] += handed_ops[op];
  std::vector<std::pair<uint64_t, std::string>> names;
  for (const auto &[name, n] : by_name) names.emplace_back(n, name);
  std::sort(names.rbegin(), names.rend());
  std::string handed_list;
  for (const auto &[n, name] : names)
    handed_list += (handed_list.empty() ? "" : ", ") + name + " " + std::to_string(n);
  std::printf("handed, by instruction: %s\n", handed_list.c_str());
  if (!speed)
    std::printf("checked: %llu block runs (%llu instructions, %llu links), %llu unchecked\n",
                static_cast<unsigned long long>(checker.checked()),
                static_cast<unsigned long long>(checker.checked_instructions()),
                static_cast<unsigned long long>(checker.checked_links()),
                static_cast<unsigned long long>(checker.unchecked()));
  if (!speed)
    std::printf("checker: %llu epoch moves, %llu ranges marked after an early stop\n",
                static_cast<unsigned long long>(checker.epoch_moves()),
                static_cast<unsigned long long>(checker.unseen_marks()));
  double interp_ns = 0, block_ns = 0;
  if (checker.timed_instructions()) {
    interp_ns = static_cast<double>(checker.interpreter_ns()) / static_cast<double>(checker.timed_instructions());
    block_ns = static_cast<double>(checker.block_ns()) / static_cast<double>(checker.timed_instructions());
    std::printf("block-only: interpreter %.2f ns, machine code %.2f ns an instruction (%.2fx), %llu timed\n",
                interp_ns, block_ns, block_ns > 0 ? interp_ns / block_ns : 0.0,
                static_cast<unsigned long long>(checker.timed_instructions()));
  }
  std::printf("seconds: %.1f\n", play_seconds);
  if (speed && machine)
    std::printf("speed: recompiler %.1f frames/s, interpreter %.1f frames/s\n",
                static_cast<double>(*frames) / play_seconds, static_cast<double>(*frames) / machine_seconds);
  if (difference.empty())
    std::printf("result: no difference\n");
  else
    std::printf("result: DIFFERENCE at frame %llu: %s\n", static_cast<unsigned long long>(difference_frame),
                difference.c_str());
  std::printf(
      "json: {\"game\": \"%s\", \"timing\": \"%s\", \"frames\": %llu, \"blocks\": %llu, \"block_instructions\": %llu, "
      "\"block_handed\": %llu, \"translate_ns\": %llu, \"retranslated\": %llu, \"flushes\": %llu, \"runs\": %llu, "
      "\"run_translated\": %llu, \"run_handed\": %llu, \"stepped\": %llu, \"checked\": %llu, "
      "\"checked_instructions\": %llu, \"unchecked\": %llu, \"timed_instructions\": %llu, \"interpreter_ns\": %llu, "
      "\"block_ns\": %llu, \"seconds\": %.3f, \"machine_seconds\": %.3f, \"difference_frame\": %llu, "
      "\"check_from\": %llu, \"ram_blocks\": %llu, \"ram_checks\": %llu, \"ram_check_bytes\": %llu, "
      "\"links\": %llu, \"link_lookups\": %llu, \"jump_cache\": %llu, \"code_writes\": %llu, \"checked_links\": %llu, "
      "\"checker_epoch_moves\": %llu, \"checker_unseen_marks\": %llu, "
      "\"handed_by_instruction\": \"%s\", \"difference\": \"%s\"}\n",
      std::string(game->id).c_str(), timing.c_str(), static_cast<unsigned long long>(*frames),
      static_cast<unsigned long long>(s.blocks), static_cast<unsigned long long>(s.block_instructions),
      static_cast<unsigned long long>(s.block_handed), static_cast<unsigned long long>(s.translate_ns),
      static_cast<unsigned long long>(s.retranslated), static_cast<unsigned long long>(s.flushes),
      static_cast<unsigned long long>(s.runs), static_cast<unsigned long long>(s.run_translated),
      static_cast<unsigned long long>(s.run_handed), static_cast<unsigned long long>(s.stepped),
      static_cast<unsigned long long>(checker.checked()), static_cast<unsigned long long>(checker.checked_instructions()),
      static_cast<unsigned long long>(checker.unchecked()), static_cast<unsigned long long>(checker.timed_instructions()),
      static_cast<unsigned long long>(checker.interpreter_ns()), static_cast<unsigned long long>(checker.block_ns()),
      play_seconds, machine_seconds, static_cast<unsigned long long>(difference_frame),
      static_cast<unsigned long long>(check_from), static_cast<unsigned long long>(s.ram_blocks),
      static_cast<unsigned long long>(s.ram_checks),
      static_cast<unsigned long long>(s.ram_check_bytes), static_cast<unsigned long long>(s.links),
      static_cast<unsigned long long>(s.link_lookups), static_cast<unsigned long long>(s.link_jump_cache),
      static_cast<unsigned long long>(s.code_writes),
      static_cast<unsigned long long>(checker.checked_links()),
      static_cast<unsigned long long>(checker.epoch_moves()), static_cast<unsigned long long>(checker.unseen_marks()),
      handed_list.c_str(),
      json_escape(difference).c_str());
  return difference.empty() ? 0 : 1;
}

}  // namespace

int main(int argc, char **argv) {
  try {
    return run(argc, argv);
  } catch (const std::exception &e) {
    return fail(1, e.what());
  }
}
