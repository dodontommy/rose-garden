// The rank story's self-test (rank_story.h), the group `rank-story`: no start of the program, the machine alone as the
// program runs it (the recompiler where the system allows it, the cache timing players play with). For each game whose
// set is at hand (Ibara's is the self-test's; the others' zips are looked for in ROSEGARDEN_SELFTEST_ROMS), the three
// side by side, a scripted credit from power-on: the achievements' credit's presses from a coin at frame 1500, and a
// coin and Start every 180 frames from 200 frames after it (the continues), until stage 2 has run for 300 frames
// (stage 1 ends some 11,000 frames after the coin; at most 17,000). For Pink Sweets, five times the shot and button 2
// pressed together where the presses leave the shot up (frames 52-55 of a minute's 60), which changes the ship's
// speed. In it every cause of the game's (RankStory::causes) happens at least once. Its replay is recorded as the
// program records one, and written with its story beside it as the program writes them.
//
// The achievements' presses are the same on every system (ach_selftest.cpp draws in one fixed order; once two draws
// shared an argument list, and a Mac played another credit than Windows).
//
//   rank-story-sums-<game>: at every stage's end and at the credit's, the causes' sum is the rank's change to the last
//     unit, the rank at each end as read from work RAM after that frame (the story's own reading aside); the moments and
//     the samples' creep add up to the same; no cause makes a moment in more than 30 frames running (what
//     creeps is in the samples); every change was made by a watched store, by a caller the game's table names
//     (nothing unknown).
//   rank-story-causes-<game>: each of the game's causes moved the rank in the credit.
//   rank-story-replay-<game>: the replay file read back and played on a board of its own tells the same story, and the
//     story file beside it reads back the same.
#include <algorithm>
#include <array>
#include <chrono>
#include <future>
#include <memory>
#include <string>
#include <vector>

#include "app.h"
#include "machine_engine.h"
#include "rank_story.h"
#include "replay.h"
#include "romset.h"
#include "selftest_groups.h"
#include "selftest_state.h"
#include "utf8.h"

namespace rg {
namespace {

constexpr uint64_t kCoinAt = 1500;
constexpr uint64_t kContinuesFrom = kCoinAt + 200;
constexpr uint64_t kGiveUp = kCoinAt + 17000;
constexpr uint64_t kAfterStage2 = 300;
// The most frames running in which one cause may make a moment: half a second. Steps come and go (an item, a medal,
// an enemy near: at most 10 frames running seen); what the game does every frame (time, shots, Pink Sweets' options
// kept, up to thousands of frames, and rose readied, up to 60) is a creep.
constexpr uint32_t kMomentRunMax = 30;

// Pink Sweets: the shot and button 2 pressed in one frame (the game takes both within five frames as a change of the
// ship's speed, 0x0C07A850), in the shot's gaps of the presses (frames 50-59 of each 60 from 400 after the coin).
bool pink_speed_press(uint64_t since_coin) {
  if (since_coin < 1000) return false;
  const uint64_t t = since_coin - 1000;
  return t / 1200 < 5 && t % 1200 >= 52 && t % 1200 < 56;
}

struct GameStory {
  const GameDesc *game = nullptr;
  std::filesystem::path set, dir;
  std::string problem, engine;
  RankStory live, again, loaded;
  std::vector<uint32_t> rank;  // work RAM's rank after each frame (index = frame)
  uint64_t frames = 0;
  double seconds = 0, seconds_again = 0;
  std::string replay_problem;
};

uint32_t read_rank(const ibara::Machine &m, uint32_t address) {
  const std::vector<uint8_t> &ram = m.work_ram();
  const size_t at = address - ibara::Machine::kWorkRamBase;
  return static_cast<uint32_t>(ram[at]) << 24 | static_cast<uint32_t>(ram[at + 1]) << 16 |
         static_cast<uint32_t>(ram[at + 2]) << 8 | ram[at + 3];
}

double since(std::chrono::steady_clock::time_point t) {
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count();
}

// The rank's address, as the story's rules have it (the gadgets' table holds Ibara's and Pink Sweets' only).
uint32_t rank_address(const std::string &id) {
  return id == "ibara" ? 0x0C27DFF8 : id == "ibarablk" ? 0x0C297A3C : 0x0C453AB0;
}

void tell(GameStory &g) {
  RomSetResult r = read_rom_set(g.set, g.game);
  if (!r.problems.empty()) {
    g.problem = "its set could not be read: " + describe(r.problems);
    return;
  }
  const ibara::Game *machine_game = ibara::find_game(g.game->mame_set);
  if (!machine_game) {
    g.problem = "the machine does not know it";
    return;
  }
  ibara::Roms roms;
  try {
    roms = ibara::Roms::from_files(std::move(r.files.data[0]), std::move(r.files.data[1]), std::move(r.files.data[2]),
                                   r.files.data[3], *machine_game);
  } catch (const ibara::RomError &e) {
    g.problem = e.what();
    return;
  }
  const ibara::RtcTime clock = {2026, 12, 18, 6, 12, 0, 0};
  const std::string id = g.game->id;
  const uint32_t rank_at = rank_address(id);
  Replay rec;
  {
    auto m = std::make_unique<ibara::Machine>(roms, clock);
    m->set_cpu_timing(ibara::Machine::CpuTiming::cache);
    ibara::recomp::use_recompiler(*m);
    g.engine = m->cpu_engine_name();
    rec.begin(id, clock, m->eeprom());
    rec.cpu_timing = m->cpu_timing();
    g.live.attach(*m, id);
    g.rank.push_back(read_rank(*m, rank_at));
    const auto t = std::chrono::steady_clock::now();
    uint64_t stage2_at = 0;
    while (m->frame() < kGiveUp && !(stage2_at && m->frame() >= stage2_at + kAfterStage2)) {
      const uint64_t f = m->frame() + 1;
      using B = ibara::Button;
      for (const B b : {B::coin1, B::start1, B::p1_b1, B::p1_b2, B::p1_up, B::p1_down, B::p1_left, B::p1_right}) {
        bool down = f >= kCoinAt && ach_play_held(b, f - kCoinAt);
        if (id == "pinkswts" && f >= kCoinAt && (b == B::p1_b1 || b == B::p1_b2))
          down = down || pink_speed_press(f - kCoinAt);
        if (f >= kContinuesFrom && b == B::coin1) down = down || (f % 180 >= 51 && f % 180 < 55);
        if (f >= kContinuesFrom && b == B::start1) down = down || (f % 180 >= 57 && f % 180 < 59);
        m->set_button(b, down);
      }
      rec.note(*m);
      m->run_frame();
      g.live.after_frame(*m);
      g.rank.push_back(read_rank(*m, rank_at));
      if (!stage2_at && !g.live.credits().empty() && g.live.credits().back().stages.size() >= 2) stage2_at = m->frame();
    }
    g.seconds = since(t);
    g.frames = m->frame();
    g.live.finish();
    g.live.detach();
  }
  // The replay and the story beside it, as the program writes them; then both read back.
  std::filesystem::path written;
  const std::vector<uint32_t> picture(static_cast<size_t>(ibara::Machine::kScreenWidth) * ibara::Machine::kScreenHeight);
  rec.recorded = "2026-12-18T06:12:00";
  if (std::string e = save_replay(g.dir, rec, picture, written); !e.empty()) {
    g.replay_problem = "the replay could not be written: " + e;
    return;
  }
  if (std::string e = save_rank_story(rank_story_file(written), g.live); !e.empty()) {
    g.replay_problem = "the story could not be written: " + e;
    return;
  }
  if (std::string e = load_rank_story(rank_story_file(written), g.loaded); !e.empty()) {
    g.replay_problem = "the story file could not be read back: " + e;
    return;
  }
  Replay back;
  if (std::string e = load_replay(written, back); !e.empty()) {
    g.replay_problem = "the replay could not be read back: " + e;
    return;
  }
  const auto t = std::chrono::steady_clock::now();
  if (std::string e = rank_story_of_replay(back, roms, true, g.again); !e.empty())
    g.replay_problem = "its story could not be told from the replay: " + e;
  g.seconds_again = since(t);
}

std::string hex(uint32_t v) {
  char b[16];
  std::snprintf(b, sizeof b, "%06X", v);
  return b;
}

std::string signed_text(int64_t v) { return (v > 0 ? "+" : "") + std::to_string(v); }

}  // namespace

void rank_story_selftests(SelftestLog &log, const Options &options) {
  if (!options.game) return;
  std::error_code ec;
  const char *roms = SDL_getenv("ROSEGARDEN_SELFTEST_ROMS");
  std::vector<std::unique_ptr<GameStory>> all;
  for (const GameDesc &g : games()) {
    if (!g.playable) continue;
    const bool given = &g == &default_game();
    const std::filesystem::path set = given ? *options.game
                                      : roms && *roms ? path_from_utf8(roms) / (std::string(g.mame_set) + ".zip")
                                                      : std::filesystem::path();
    auto s = std::make_unique<GameStory>();
    s->game = &g;
    s->set = set;
    s->dir = options.data / "selftest-rank-story" / g.id;
    std::filesystem::remove_all(s->dir, ec);
    std::filesystem::create_directories(s->dir, ec);
    if (set.empty() || (!given && !std::filesystem::is_regular_file(set, ec))) s->problem = "its set is not at hand";
    all.push_back(std::move(s));
  }
  {
    std::vector<std::future<void>> running;
    for (auto &s : all)
      if (s->problem.empty()) running.push_back(std::async(std::launch::async, tell, std::ref(*s)));
    for (auto &f : running) f.get();
  }
  for (const auto &sp : all) {
    const GameStory &g = *sp;
    const std::string short_id = g.game->id == std::string("ibara") ? "ibara"
                                 : g.game->id == std::string("ibarablk") ? "blk"
                                                                          : "pink";
    SelftestLog::Step sums{"rank-story-sums-" + short_id, false, "", ""};
    SelftestLog::Step causes{"rank-story-causes-" + short_id, false, "", ""};
    SelftestLog::Step replay{"rank-story-replay-" + short_id, false, "", ""};
    if (!g.problem.empty()) {
      sums.note = causes.note = replay.note = std::string(g.game->title_en) + ": " + g.problem;
      log.steps.push_back(sums);
      log.steps.push_back(causes);
      log.steps.push_back(replay);
      continue;
    }
    const RankStory &s = g.live;
    char head[160];
    std::snprintf(head, sizeof head, "%s on the %s: %llu frames in %.1f s; ", g.game->title_en, g.engine.c_str(),
                  static_cast<unsigned long long>(g.frames), g.seconds);
    // Sums: each stage's and each credit's causes against work RAM at its ends.
    bool ok = !s.credits().empty() && s.writes() > 0;
    std::string note = head;
    auto ram_at = [&](uint32_t frame) { return frame < g.rank.size() ? g.rank[frame] : 0; };
    size_t stages = 0;
    std::string bad;
    for (const RankCredit &c : s.credits()) {
      for (const RankStage &st : c.stages) {
        ++stages;
        const auto change = static_cast<int64_t>(static_cast<int32_t>(st.rank_to - st.rank_from));
        // A credit's first stage starts from the rank its set-up stored (in the frame it began); the others from the
        // rank after the frame before them.
        const bool first = &st == &c.stages.front();
        const uint32_t from = first ? c.rank_from : ram_at(st.from - 1);
        const bool here = st.sums.net() == change && st.rank_from == from && st.rank_to == ram_at(st.to);
        note += "stage " + std::to_string(st.stage) + " (" + std::to_string(st.from) + "-" + std::to_string(st.to) +
                "): " + hex(st.rank_from) + " to " + hex(st.rank_to) + ", causes " + signed_text(st.sums.net()) + "; ";
        if (!here && bad.empty())
          bad = "stage " + std::to_string(st.stage) + ": the causes sum to " + signed_text(st.sums.net()) +
                ", the rank moved " + signed_text(change) + " (work RAM " + hex(ram_at(st.from - 1)) + " to " +
                hex(ram_at(st.to)) + ")";
        ok = ok && here;
      }
      const auto change = static_cast<int64_t>(static_cast<int32_t>(c.rank_to - c.rank_from));
      if (c.sums.net() != change && bad.empty()) bad = "the credit's causes do not sum to its change";
      ok = ok && c.sums.net() == change;
    }
    // The moments and the samples' creep, over the credits, sum to the same.
    int64_t told = 0, net = 0;
    for (const RankJump &m : s.moments()) told += m.change;
    for (const RankSample &x : s.samples()) told += x.creep_sum();
    for (const RankCredit &c : s.credits()) net += c.sums.net();
    if (told != net && bad.empty()) bad = "the moments and samples sum to " + signed_text(told) + ", not " + signed_text(net);
    ok = ok && told == net;
    // What creeps stays in the samples: no cause makes a moment frame after frame for long (the longest run of
    // consecutive frames with a moment of one cause).
    std::array<uint32_t, kRankCauses> last{}, run{};
    uint32_t longest = 0;
    RankCause longest_cause = RankCause::kUnknown;
    for (const RankJump &m : s.moments()) {
      const auto i = static_cast<size_t>(m.cause);
      run[i] = run[i] && last[i] + 1 == m.frame ? run[i] + 1 : 1;
      last[i] = m.frame;
      if (run[i] > longest) {
        longest = run[i];
        longest_cause = m.cause;
      }
    }
    if (longest > kMomentRunMax && bad.empty())
      bad = std::string(rank_cause_name(longest_cause)) + " made a moment in " + std::to_string(longest) +
            " frames running: a creep not kept in the samples";
    ok = ok && longest <= kMomentRunMax;
    if (stages < 2 && bad.empty()) bad = "the credit did not reach stage 2";
    ok = ok && stages >= 2;
    const bool nothing_unknown = s.unknown_callers() == 0 && s.unseen_frames() == 0;
    if (!nothing_unknown && bad.empty()) bad = "something unknown moved it";
    ok = ok && nothing_unknown;
    note += std::to_string(s.writes()) + " writes, " + std::to_string(s.moments().size()) + " moments (at most " +
            std::to_string(longest) + " frames running, " + rank_cause_name(longest_cause) + "), " +
            std::to_string(s.samples().size()) + " samples; unknown callers " + std::to_string(s.unknown_callers()) +
            " (" + signed_text(s.unknown_caller_change()) + "), changes no store made " +
            std::to_string(s.unseen_frames()) + " (" + signed_text(s.unseen_change()) + ")";
    if (!bad.empty()) note = bad + "; " + note;
    sums.ok = ok;
    sums.note = note;
    // Causes: each the game has, seen.
    bool every = !s.credits().empty();
    std::string seen = std::string(g.game->title_en) + ": ";
    for (const RankCause c : s.causes()) {
      int64_t harder = 0, easier = 0;
      for (const RankCredit &cr : s.credits()) {
        harder += cr.sums.harder[static_cast<size_t>(c)];
        easier += cr.sums.easier[static_cast<size_t>(c)];
      }
      seen += std::string(rank_cause_name(c)) + " -" + std::to_string(harder) + " +" + std::to_string(easier) + "; ";
      if (harder == 0 && easier == 0) {
        every = false;
        seen = std::string("never moved it: ") + rank_cause_name(c) + "; " + seen;
      }
    }
    if (!s.credits().empty()) {
      seen += "the credit's three biggest:";
      for (const RankJump &m : s.credits().front().sums.top)
        seen += " " + std::string(rank_cause_name(m.cause)) + " " + signed_text(m.change) + " at " + std::to_string(m.frame);
    }
    causes.ok = every;
    causes.note = seen;
    // Replay: the same story from the replay, and from the file.
    const std::string size_note =
        [&] {
          std::error_code e2;
          uintmax_t bytes = 0;
          for (const auto &f : std::filesystem::directory_iterator(g.dir, e2))
            if (f.path().extension() == ".rank") bytes = f.file_size(e2);
          return std::to_string(bytes);
        }();
    replay.ok = g.replay_problem.empty() && g.again == g.live && g.loaded == g.live && g.again.whole();
    char rn[200];
    std::snprintf(rn, sizeof rn, "%s: told again from the replay in %.1f s, %s; the story file (%s bytes) %s",
                  g.game->title_en, g.seconds_again, g.again == g.live ? "the same" : "NOT the same",
                  size_note.c_str(), g.loaded == g.live ? "reads back the same" : "does NOT read back the same");
    replay.note = g.replay_problem.empty() ? rn : g.replay_problem;
    log.steps.push_back(sums);
    log.steps.push_back(causes);
    log.steps.push_back(replay);
  }
}

namespace {

// The machine alone, no start: after engine-same, whose credits it resembles.
[[maybe_unused]] const bool kRankStoryGroup = selftest_group("rank-story", 365, [](SelftestRun &r) {
  rank_story_selftests(r.log, r.options);
});

}  // namespace

}  // namespace rg
