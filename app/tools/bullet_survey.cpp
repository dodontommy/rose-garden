// bullet-survey --rom-dir DIR --game SET --inputs FILE --frames N --out DIR [--from FRAME] [--shoot F1,F2,...]
//
// A research tool (docs/notes/findings.md, "Enemy bullets"): plays the game from power-on with the presses of FILE
// (ibara-headless's format, `<frame> <button> <0|1>` a line) on the board the program runs (cache timing, the recompiler
// where the system allows), and from frame FROM on holds every enemy bullet the game's memory holds against every draw
// taken for one, as the self-test's `bullets` group does (app/src/bullets_tally.h). Every game's layout as
// found, those the program leaves out too (bullet_layout_found). Writes OUT/report.txt (the tally, the lists with a draw wrongly taken and the first
// such draws, the bullets missed, the draws' modes, the kinds) and pictures, upright and twice the size:
// OUT/<frame>-missed.png (missed bullets boxed red, the marks white, draws from a place seen less than 3 times so far
// yellow), OUT/<frame>-most.png and -plain.png, and for each frame of --shoot OUT/<frame>-asked.png and -plain.png. The
// clock is IBARA_CLOCK's, as for the headless runner.
#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "bullets.h"
#include "bullets_tally.h"
#include "game.h"
#include "machine.h"
#include "machine_engine.h"
#include "png.h"
#include "power_on_clock.h"
#include "roms.h"

namespace {

int fail(const std::string &m) {
  std::fprintf(stderr, "bullet-survey: %s\n", m.c_str());
  return 2;
}

}  // namespace

int main(int argc, char **argv) {
  std::map<std::string, std::string> opt;
  for (int i = 1; i + 1 < argc; i += 2) opt[argv[i]] = argv[i + 1];
  for (const char *k : {"--rom-dir", "--game", "--inputs", "--frames", "--out"})
    if (!opt.count(k)) return fail(std::string("missing ") + k);
  const ibara::Game *game = ibara::find_game(opt["--game"]);
  if (!game) return fail("unknown game " + opt["--game"]);
  const rg::BulletLayout *layout = rg::bullet_layout_found(game->id);
  if (!layout) return fail("no bullet layout for " + opt["--game"]);
  const uint64_t frames = std::stoull(opt["--frames"]);
  const uint64_t from = opt.count("--from") ? std::stoull(opt["--from"]) : 1;
  const std::filesystem::path out = opt["--out"];
  std::filesystem::create_directories(out);

  struct Event {
    uint64_t frame;
    ibara::Button button;
    bool down;
  };
  std::vector<Event> events;
  {
    std::ifstream in(opt["--inputs"]);
    if (!in) return fail("cannot read the inputs");
    std::string line;
    while (std::getline(in, line)) {
      std::istringstream f(line);
      uint64_t fr = 0;
      std::string b;
      int v = 0;
      if (!(f >> fr >> b >> v)) continue;
      const auto button = ibara::button_from_name(b);
      if (!button) return fail("bad button " + b);
      events.push_back({fr, *button, v != 0});
    }
  }
  ibara::RtcTime clock;
  if (std::string e = ibara::power_on_time(clock); !e.empty()) return fail(e);
  ibara::Machine m(ibara::Roms::load(opt["--rom-dir"], *game), clock);
  m.set_cpu_timing(ibara::Machine::CpuTiming::cache);
  const bool recomp = ibara::recomp::use_recompiler(m);

  rg::BulletFinder finder(*layout);
  rg::BulletTally tally;
  tally.pictures_each = 4;
  if (opt.count("--shoot")) {
    std::istringstream s(opt["--shoot"]);
    std::string f;
    while (std::getline(s, f, ',')) tally.asked.push_back(std::stoull(f));
  }
  tally.picture = [&](uint64_t frame, const std::string &what, const std::vector<uint32_t> &pic) {
    const std::vector<uint32_t> up = rg::upright(pic, 2);
    ibara::write_png(out / (std::to_string(frame) + "-" + what + ".png"), up, 480, 640);
  };
  std::ofstream report(out / "report.txt");
  size_t next = 0;
  double finder_s = 0;
  const auto t0 = std::chrono::steady_clock::now();
  while (m.frame() < frames) {
    const uint64_t f = m.frame() + 1;
    for (; next < events.size() && events[next].frame <= f; ++next) m.set_button(events[next].button, events[next].down);
    const bool watching = f >= from;
    if (watching) {
      finder.begin_frame();
      m.set_draw_log(&finder.log());
    } else {
      m.set_draw_log(nullptr);
    }
    m.run_frame();
    if (watching) {
      const auto a = std::chrono::steady_clock::now();
      finder.end_frame(m);
      finder_s += std::chrono::duration<double>(std::chrono::steady_clock::now() - a).count();
      tally.add(m, finder);
    }
  }
  const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  char head[256];
  std::snprintf(head, sizeof head, "%s, frames %llu to %llu, %s, %.0f s (%.1f us a frame in the finder)\n",
                std::string(game->id).c_str(), static_cast<unsigned long long>(from),
                static_cast<unsigned long long>(frames), recomp ? "recompiler" : "interpreter", took,
                tally.frames ? finder_s * 1e6 / static_cast<double>(tally.frames) : 0.0);
  tally.finish();
  report << head << tally.summary() << "\n";
  report << "pairs off the longest run: " << tally.off_run << ", of them wrongly taken " << tally.off_run_wrong << "\n";
  std::printf("off run %llu, of them wrong %llu\n", static_cast<unsigned long long>(tally.off_run),
              static_cast<unsigned long long>(tally.off_run_wrong));
  report << "lists with a draw wrongly taken:";
  for (const uint64_t f : tally.wrong_frames) report << " " << f;
  report << "\n";
  for (const std::string &l : tally.wrong_notes) report << "  " << l << "\n";
  report << "missed:\n";
  for (const std::string &l : tally.missed_notes) report << "  " << l << "\n";
  report << "pages (x,y less the row xpairs):\n";
  for (const std::string &l : tally.pages) report << "  " << l << "\n";
  std::vector<std::pair<uint32_t, uint64_t>> kinds(tally.kinds.begin(), tally.kinds.end());
  std::sort(kinds.begin(), kinds.end());
  report << "kinds (kind: bullet-lists):\n";
  for (const auto &[k, n] : kinds) {
    char line[64];
    std::snprintf(line, sizeof line, "  %x: %llu\n", k, static_cast<unsigned long long>(n));
    report << line;
  }
  std::printf("%s%s\n", head, tally.summary().c_str());
  return 0;
}
