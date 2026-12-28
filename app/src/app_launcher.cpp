// The launcher's side of the program: the game data panel (where a game's ROM set is, its check, a new location,
// forgetting it, MAME's scores in and out), the update check's answer, and the idle loop's rules.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <mutex>
#include <utility>

#include "app.h"
#include "run_log.h"
#include "selftest_state.h"
#include "utf8.h"

namespace rg {
namespace {

void warn(const std::string &s) { runlog::warn(s); }

// A file's last change in local time, as the menus show a time.
std::string shown_mtime(const std::filesystem::path &p) {
  std::error_code ec;
  const auto ft = std::filesystem::last_write_time(p, ec);
  if (ec) return {};
#if __cpp_lib_chrono >= 201907L
  const auto sys = std::chrono::clock_cast<std::chrono::system_clock>(ft);
#else
  const auto sys = std::chrono::file_clock::to_sys(ft);  // GCC's and Clang's libraries: no clock_cast yet
#endif
  const SDL_Time t = std::chrono::duration_cast<std::chrono::nanoseconds>(sys.time_since_epoch()).count();
  SDL_DateTime d{};
  if (!SDL_TimeToDateTime(t, &d, true)) return {};
  char iso[40];
  std::snprintf(iso, sizeof iso, "%04d-%02d-%02dT%02d:%02d:%02d", d.year, d.month, d.day, d.hour, d.minute, d.second);
  return shown_time(iso);
}

// Now, for a backup's name: 20261219-143200.
std::string stamp_now() {
  SDL_Time now = 0;
  SDL_DateTime t{};
  SDL_GetCurrentTime(&now);
  SDL_TimeToDateTime(now, &t, true);
  char s[32];
  std::snprintf(s, sizeof s, "%04d%02d%02d-%02d%02d%02d", t.year, t.month, t.day, t.hour, t.minute, t.second);
  return s;
}

}  // namespace

struct App::Pick {
  std::mutex m;
  bool done = false;
  std::optional<std::filesystem::path> path;  // null: let be
};

void App::pick(PickFor what, int game) {
  if (pick_) return;  // one picker at a time
  pick_ = std::make_shared<Pick>();
  pick_for_ = what;
  pick_game_ = game;
  if (st_) {
    // The self-test opens no window: the answer is the one it planted (none: as if the player let the picker be).
    std::lock_guard<std::mutex> lock(pick_->m);
    pick_->done = !st_->hold_pick;
    pick_->path = st_->planted_pick;
    st_->planted_pick.reset();
    ++st_->picks;
    st_->last_pick_for = static_cast<int>(what);
    return;
  }
  // The answer comes on whatever thread SDL calls back on; the loop collects it (collect_pick).
  auto *hold = new std::shared_ptr<Pick>(pick_);
  const SDL_DialogFileCallback done = [](void *user, const char *const *files, int) {
    std::shared_ptr<Pick> p = *static_cast<std::shared_ptr<Pick> *>(user);
    delete static_cast<std::shared_ptr<Pick> *>(user);
    std::lock_guard<std::mutex> lock(p->m);
    p->done = true;
    if (files && files[0]) p->path = path_from_utf8(files[0]);
  };
  // The filters' names in the menus' language; kept until the next picker (one is open at a time, and SDL reads
  // them while its dialog is up).
  static std::string zip_name, all_name, nvram_name, challenge_name, ghost_name, ghost_where;
  zip_name = tr(S::kPickFilterZip);
  all_name = tr(S::kPickFilterAll);
  nvram_name = tr(S::kPickFilterNvram);
  challenge_name = tr(S::kPracticeTabChallenges);
  ghost_name = tr(S::kGhostPickFilter);
  static SDL_DialogFileFilter kZip[2], kAny[1], kChallengeFiles[2], kGhost[2];
  kZip[0] = {zip_name.c_str(), "zip"};
  kZip[1] = {all_name.c_str(), "*"};
  kAny[0] = {nvram_name.c_str(), "*"};
  kChallengeFiles[0] = {challenge_name.c_str(), kChallengeExt + 1};  // without its dot
  kChallengeFiles[1] = {all_name.c_str(), "*"};
  kGhost[0] = {ghost_name.c_str(), "ghost"};
  kGhost[1] = {all_name.c_str(), "*"};
  // A ghost written out: in the player's documents, named after its replay.
  ghost_where.clear();
  if (what == PickFor::kGhostSave) {
    std::filesystem::path name = ghost_save_from_.filename();
    if (const char *docs = SDL_GetUserFolder(SDL_FOLDER_DOCUMENTS))
      ghost_where = path_to_utf8(path_from_utf8(docs) / name);
    else
      ghost_where = path_to_utf8(name);
  }
  std::string where;  // the set's folder, when there is one
  if (game >= 0 && settings_.rom_set.count(games()[static_cast<size_t>(game)].id))
    where = path_to_utf8(path_from_utf8(settings_.rom_set[games()[static_cast<size_t>(game)].id]).parent_path());
  switch (what) {
    case PickFor::kRomZip:
      SDL_ShowOpenFileDialog(done, hold, window_, kZip, 2, where.empty() ? nullptr : where.c_str(), false);
      break;
    case PickFor::kRomFolder:
      SDL_ShowOpenFolderDialog(done, hold, window_, where.empty() ? nullptr : where.c_str(), false);
      break;
    case PickFor::kScoresFile: SDL_ShowOpenFileDialog(done, hold, window_, kAny, 1, nullptr, false); break;
    case PickFor::kScoresFolder: SDL_ShowOpenFolderDialog(done, hold, window_, nullptr, false); break;
    case PickFor::kExport: SDL_ShowSaveFileDialog(done, hold, window_, kAny, 1, "eeprom"); break;
    case PickFor::kChallenge: SDL_ShowOpenFileDialog(done, hold, window_, kChallengeFiles, 2, nullptr, false); break;
    case PickFor::kGhostFile: SDL_ShowOpenFileDialog(done, hold, window_, kGhost, 2, nullptr, false); break;
    case PickFor::kGhostSave: SDL_ShowSaveFileDialog(done, hold, window_, kGhost, 2, ghost_where.c_str()); break;
  }
}

bool App::collect_pick() {
  if (!pick_) return false;
  std::optional<std::filesystem::path> path;
  {
    std::lock_guard<std::mutex> lock(pick_->m);
    if (!pick_->done) return false;
    path = pick_->path;
  }
  pick_.reset();
  if (!path) return true;  // let be
  const int game = pick_game_;
  switch (pick_for_) {
    case PickFor::kRomZip:
    case PickFor::kRomFolder:
      if (game < 0)
        open_rom_set(*path);  // from the screen before the menus, as a dropped set
      else
        check_rom_set(game, *path, true);
      break;
    case PickFor::kScoresFile:
    case PickFor::kScoresFolder: read_mame_scores(game, *path); break;
    case PickFor::kExport: export_scores(game, *path); break;
    case PickFor::kChallenge: challenge_open_file(*path); break;
    case PickFor::kGhostFile: take_ghost_file(*path); break;
    case PickFor::kGhostSave: write_saved_ghost(*path); break;
  }
  return true;
}

void App::refresh_game_data(int game) {
  const auto all = games();
  if (game < 0 || game >= static_cast<int>(all.size())) return;
  const GameDesc &g = all[static_cast<size_t>(game)];
  if (gd_.game != game) gd_ = GameData{};
  gd_.game = game;
  gd_.size.clear();
  gd_.scores.clear();
  std::error_code ec;
  if (const auto it = settings_.rom_set.find(g.id); it != settings_.rom_set.end()) {
    const std::filesystem::path p = path_from_utf8(it->second);
    uint64_t bytes = 0;
    if (std::filesystem::is_regular_file(p, ec)) {
      bytes = std::filesystem::file_size(p, ec);
    } else if (std::filesystem::is_directory(p, ec)) {
      // Its files at any depth (a clone's in a folder of their own, or a zip a level down), a few thousand at most.
      int seen = 0;
      for (auto it = std::filesystem::recursive_directory_iterator(
               p, std::filesystem::directory_options::skip_permission_denied, ec);
           !ec && it != std::filesystem::end(it) && ++seen < 5000; it.increment(ec))
        if (it->is_regular_file(ec)) bytes += it->file_size(ec);
    } else {
      gd_.message = format(tr(S::kGdNoSetFile), {it->second});
      gd_.message_bad = true;
    }
    if (bytes) {
      char mb[32];
      std::snprintf(mb, sizeof mb, "%.0f", static_cast<double>(bytes) / (1024.0 * 1024.0));
      gd_.size = format(tr(S::kGdMegabytes), {mb});
    }
  }
  const std::filesystem::path nv = eeprom_path(opt_.data, g.id);
  if (std::filesystem::is_regular_file(nv, ec)) gd_.scores = format(tr(S::kGdScoresKept), {shown_mtime(nv)});
}

GameDataView App::game_data_view() const {
  GameDataView v;
  const auto all = games();
  int game = ui_->page() == Page::kGameData ? gd_.game : ui_->selection(Page::kGameSelect);
  if (game < 0 || game >= static_cast<int>(all.size())) return v;
  const GameDesc &g = all[static_cast<size_t>(game)];
  v.game = game;
  if (const auto it = settings_.rom_set.find(g.id); it != settings_.rom_set.end()) {
    v.has_set = true;
    v.set_path = it->second;
    if (const auto in = set_inner_.find(g.id); in != set_inner_.end()) v.set_inner = in->second;
  }
  v.in_use = game_ == &g && machine_ != nullptr;
  if (gd_.game == game) {
    v.size = gd_.size;
    v.scores = gd_.scores;
    v.checked = gd_.checked;
    v.check_ok = gd_.check_ok;
    v.verdict = gd_.verdict;
    v.check_inner = gd_.checked ? gd_.inner : std::string();
    v.files = gd_.files;
    v.message = gd_.message;
    v.message_bad = gd_.message_bad;
  }
  if (pick_) v.busy = tr(S::kGdPicking);
  if (check_job_.valid()) v.busy = tr(S::kGdChecking);
  return v;
}

void App::check_rom_set(int game, const std::filesystem::path &path, bool new_set) {
  if (check_job_.valid()) return;
  gd_.game = game;
  gd_.checked = false;
  gd_.files.clear();
  gd_.verdict.clear();
  gd_.message.clear();
  gd_.inner.clear();
  check_new_ = new_set;
  check_path_ = path;
  // Read on a worker (a zip of the whole set takes a second or two); the panel says it is under way.
  // Checked as this game's set: another game's is named as such, and each of this game's files says how it fares.
  const GameDesc *want = &games()[static_cast<size_t>(game)];
  check_job_ = std::async(std::launch::async, [path, want] { return read_rom_set(path, want); });
}

void App::show_check(const GameDesc &g, const std::vector<RomProblem> &problems) {
  gd_.checked = true;
  gd_.check_ok = problems.empty();
  gd_.files.clear();
  // A set that could not be read at all says nothing of its files.
  const bool read = std::none_of(problems.begin(), problems.end(), [](const RomProblem &p) {
    return p.kind == RomProblem::Kind::kNotFound || p.kind == RomProblem::Kind::kNotZip ||
           p.kind == RomProblem::Kind::kLaterGame || p.kind == RomProblem::Kind::kSeveralZips ||
           p.kind == RomProblem::Kind::kInnerUnreadable;
  });
  std::vector<bool> used(problems.size(), false);
  if (read) {
    for (const RomFileSpec &f : g.files) {
      std::string what;
      for (size_t i = 0; i < problems.size(); ++i)
        if (problems[i].file == f.name && !used[i]) {
          what += (what.empty() ? "" : "; ") + describe(problems[i]);
          used[i] = true;
        }
      gd_.files.emplace_back(f.name, what);
    }
  }
  // A set of another game's is said in the headline, not as a file.
  const RomProblem *other = other_game_problem(problems);
  for (size_t i = 0; i < problems.size(); ++i)
    if (!used[i] && &problems[i] != other) gd_.files.emplace_back(problems[i].file, describe(problems[i]));
}

void App::show_refused_set(int game) {
  const GameDesc &g = games()[static_cast<size_t>(game)];
  const auto it = refused_sets_.find(g.id);
  if (it == refused_sets_.end()) return;
  show_check(g, it->second.problems);
  gd_.inner = it->second.inner;
  // Named by its place: the panel may show another set above, the one that works.
  const std::string shown = shown_path(it->second.path);
  const RomProblem *other = other_game_problem(it->second.problems);
  gd_.verdict = other ? shown + " " + describe(*other) : format(tr(S::kGdSetGivenBad), {shown});
}

bool App::collect_check() {
  if (!check_job_.valid() || check_job_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
  RomSetResult r = check_job_.get();
  const int switching = std::exchange(switching_, -1);  // the check was for a card chosen (app_games.cpp)
  const auto all = games();
  if (gd_.game < 0 || gd_.game >= static_cast<int>(all.size())) return true;
  const GameDesc &g = all[static_cast<size_t>(gd_.game)];
  const std::vector<RomProblem> problems = r.problems;
  const std::string inner = r.inner;
  const bool ok = problems.empty() && r.game == &g;
  if (!r.problems.empty())
    warn("the ROM set " + shown_path(check_path_) + " is not right:\n" + describe(r.problems));
  // A set picked for the panel is taken only while the panel is still open over the menus: a player who has gone
  // on (to play, say) keeps what runs; the set can be picked again.
  const bool still_here = mode_ == Mode::kMenu && ui_->page() == Page::kGameData;
  if (check_new_ && ok && !still_here) {
    warn("the ROM set " + shown_path(check_path_) + " was checked after the game data panel was left: not taken");
    gd_ = GameData{};
    if (st_) {
      st_->check_done = true;
      st_->check_ok = false;
    }
    return true;
  }
  if (check_new_ && ok) {
    // A good set at a new place: the game runs from it from now on (from the same files, as their CRC-32s say).
    start_game(std::move(r), shown_path(check_path_), false);
    refresh_game_data(gd_.game);
    gd_.message = tr(S::kGdSetChanged);
    gd_.message_bad = false;
  }
  show_check(g, problems);
  // The zip inside, named once: by the location for the set remembered (or a new one now in use), under the verdict
  // for a new one refused.
  if (!check_new_) set_inner_[g.id] = inner;
  gd_.inner = check_new_ && !ok ? inner : std::string();
  const RomProblem *other = other_game_problem(problems);
  gd_.verdict = other ? describe_other_game(*other) : check_new_ && !ok ? tr(S::kGdSetRejected) : "";
  if (st_) {
    st_->check_done = true;
    st_->check_ok = ok;
  }
  if (switching >= 0) finish_switch(switching, ok && still_here);
  return true;
}

void App::forget_rom_set(int game) {
  const GameDesc &g = games()[static_cast<size_t>(game)];
  settings_.rom_set.erase(g.id);
  refused_sets_.erase(g.id);
  set_marks_.erase(g.id);
  set_inner_.erase(g.id);
  save_settings_now();
  if (game_ == &g) stop_game();  // its credit kept, its scores saved; the rest stays in the data folder
  gd_ = GameData{};
  if (std::none_of(settings_.rom_set.begin(), settings_.rom_set.end(), [](const auto &s) { return !s.second.empty(); }))
    return show_no_set();  // none left: as on a first start, not cards without any art behind them
  refresh_game_data(game);
  gd_.message = tr(S::kGdForgotten);
  gd_.message_bad = false;
}

void App::read_mame_scores(int game, const std::filesystem::path &picked) {
  const GameDesc &g = games()[static_cast<size_t>(game)];
  gd_.message.clear();
  gd_.checked = false;
  auto refuse = [&](const std::string &why) {
    gd_.message = why;
    gd_.message_bad = true;
    import_.reset();
  };
  std::error_code ec;
  // MAME keeps the board's EEPROM as nvram/<set>/eeprom: the file itself, its folder or the nvram folder will do.
  std::filesystem::path file = picked;
  if (std::filesystem::is_directory(picked, ec)) {
    file.clear();
    for (const std::filesystem::path &c : {picked / "eeprom", picked / g.mame_set / "eeprom",
                                           picked / "nvram" / g.mame_set / "eeprom"})
      if (std::filesystem::is_regular_file(c, ec)) {
        file = c;
        break;
      }
    if (file.empty()) return refuse(format(tr(S::kGdImportNoFile), {shown_path(picked), g.mame_set}));
  }
  constexpr size_t kBytes = 2 * ibara::Machine::kEepromWords;
  const uintmax_t size = std::filesystem::file_size(file, ec);
  if (ec) return refuse(format(tr(S::kGdImportUnreadable), {shown_path(file)}));
  // The form both keep: the chip's 256 words, each little-endian, nothing before or after (data_dir.h).
  if (size != kBytes)
    return refuse(format(tr(S::kGdImportWrongSize),
                         {path_to_utf8(file.filename()), grouped(size), std::to_string(kBytes)}));
  std::ifstream in(file, std::ios::binary);
  std::vector<char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  if (bytes.size() != kBytes) return refuse(format(tr(S::kGdImportUnreadable), {shown_path(file)}));
  Eeprom e{};
  for (size_t i = 0; i < e.size(); ++i)
    e[i] = static_cast<uint16_t>(static_cast<unsigned char>(bytes[2 * i]) |
                                 (static_cast<unsigned char>(bytes[2 * i + 1]) << 8));
  import_ = e;
  import_from_ = file;
  // Scores kept now: the saved file, or a board that has written some since power-on.
  const std::filesystem::path nv = eeprom_path(opt_.data, g.id);
  bool kept = std::filesystem::is_regular_file(nv, ec);
  if (!kept && game_ == &g && machine_) {
    const Eeprom now = machine_->eeprom();
    kept = std::any_of(now.begin(), now.end(), [](uint16_t w) { return w != 0xffff; });
  }
  import_backup_ = nv.parent_path() / ("eeprom.nv." + stamp_now() + ".bak");
  if (kept) {
    ui_->ask_import(format(tr(S::kGdImportAskBody), {shown_path(file), path_to_utf8(import_backup_.filename())}));
    return;
  }
  import_scores(game);
}

void App::import_scores(int game) {
  if (!import_) return;
  const GameDesc &g = games()[static_cast<size_t>(game)];
  const std::filesystem::path nv = eeprom_path(opt_.data, g.id);
  const bool running = game_ == &g && machine_ && !player_;
  if (running) {
    // The scores of this power-on go to disk first, so the copy kept is the latest.
    finish_credit();
    save_eeprom_now();
  }
  std::error_code ec;
  bool backed_up = false;
  if (std::filesystem::is_regular_file(nv, ec)) {
    std::filesystem::copy_file(nv, import_backup_, std::filesystem::copy_options::overwrite_existing, ec);
    if (ec) {
      gd_.message = format(tr(S::kGdExportFailed), {path_to_utf8(import_backup_) + ": " + ec.message()});
      gd_.message_bad = true;
      import_.reset();
      return;
    }
    backed_up = true;
  }
  if (std::string err = save_eeprom(nv, *import_); !err.empty()) {
    gd_.message = format(tr(S::kGdExportFailed), {err});
    gd_.message_bad = true;
    import_.reset();
    return;
  }
  import_.reset();
  if (running) {
    // The board is powered on again from the imported EEPROM (its own would be written over it otherwise).
    ibara::Roms roms = machine_->roms();
    machine_.reset();
    start_machine(std::move(roms));
  }
  refresh_game_data(game);
  gd_.message = backed_up ? format(tr(S::kGdImported), {path_to_utf8(import_backup_.filename())})
                          : std::string(tr(S::kGdImportedNew));
  gd_.message_bad = false;
}

void App::export_scores(int game, const std::filesystem::path &to) {
  const GameDesc &g = games()[static_cast<size_t>(game)];
  gd_.message.clear();
  gd_.checked = false;
  if (game_ == &g && machine_) save_eeprom_now();  // what the board holds now
  std::string warning;
  const std::optional<Eeprom> e = load_eeprom(eeprom_path(opt_.data, g.id), warning);
  if (!e) {
    gd_.message = warning.empty() ? tr(S::kGdNoScores) : format(tr(S::kGdExportFailed), {warning});
    gd_.message_bad = true;
    return;
  }
  std::error_code ec;
  const std::filesystem::path target = std::filesystem::is_directory(to, ec) ? to / "eeprom" : to;
  if (std::string err = save_eeprom(target, *e); !err.empty()) {
    gd_.message = format(tr(S::kGdExportFailed), {err});
    gd_.message_bad = true;
    return;
  }
  gd_.message = format(tr(S::kGdExported), {shown_path(target)});
  gd_.message_bad = false;
}

void App::open_game_folder(int game) {
  const GameDesc &g = games()[static_cast<size_t>(game)];
  if (std::string e = make_game_dirs(opt_.data, g.id); !e.empty()) warn(e);
  if (selftest_mode()) return;  // no window of the file manager's under the self-test
  std::string url = "file:///" + path_to_utf8(game_dir(opt_.data, g.id));
  std::replace(url.begin(), url.end(), '\\', '/');
  if (!SDL_OpenURL(url.c_str())) warn(std::string("cannot open the game's folder: ") + SDL_GetError());
}

void App::game_data_action(Action a) {
  const int game = ui_->action_index;
  const auto all = games();
  if (game < 0 || game >= static_cast<int>(all.size()) || !all[static_cast<size_t>(game)].playable) return;
  const GameDesc &g = all[static_cast<size_t>(game)];
  if (a != Action::kOpenGameData && a != Action::kImportConfirm) {
    gd_.message.clear();
    gd_.message_bad = false;
  }
  switch (a) {
    case Action::kOpenGameData:
      gd_ = GameData{};
      refresh_game_data(game);
      show_refused_set(game);
      break;
    case Action::kCheckRomSet:
      if (const auto it = settings_.rom_set.find(g.id); it != settings_.rom_set.end())
        check_rom_set(game, path_from_utf8(it->second), false);
      break;
    case Action::kChooseRomSet: pick(PickFor::kRomZip, game); break;
    case Action::kChooseRomFolder: pick(PickFor::kRomFolder, game); break;
    case Action::kOpenGameFolder: open_game_folder(game); break;
    case Action::kForgetRomSet: forget_rom_set(game); break;
    case Action::kImportScores: pick(PickFor::kScoresFile, game); break;
    case Action::kImportScoresFolder: pick(PickFor::kScoresFolder, game); break;
    case Action::kImportConfirm: import_scores(game); break;
    case Action::kExportScores: pick(PickFor::kExport, game); break;
    default: break;
  }
}

// ---------------------------------------------------------------------------------------------------------------
// Updates

void App::update_answer(const std::optional<std::string> &json, bool manual) {
  update_manual_ = false;
  const std::optional<Release> r = json ? parse_release(*json) : std::nullopt;
  if (!r) {
    if (manual) ui_->toast(tr(S::kUpdateFailed));  // at start, offline is said nothing of
    return;
  }
  if (compare_versions(r->version, program_version()) <= 0) {
    if (manual) ui_->toast(format(tr(S::kUpdateNone), {program_version()}));
    return;
  }
  // A version the player skipped is not offered again by the check at start (asked for now, it is).
  if (!manual && r->version == settings_.skipped_version) return;
  offer_ = r;
}

bool App::collect_update() {
  std::optional<std::optional<std::string>> a = update_.take();
  if (!a) return false;
  update_answer(*a, update_manual_);
  return true;
}

void App::offer_update_if_calm() {
  // Offered in a calm place: a menu of the program's own, not over play, a pause or a wait for a key.
  if (!offer_ || mode_ != Mode::kMenu || ui_->capturing()) return;
  const Page p = ui_->page();
  if (p != Page::kTitle && p != Page::kGameSelect && p != Page::kSettings) return;
  offered_ = offer_;
  offer_.reset();
  ui_->offer_update();
  poke();
}

// ---------------------------------------------------------------------------------------------------------------
// The idle loop

void App::poke(const char *why) {
  redraw_until_ns_ = SDL_GetTicksNS() + 1'300'000'000ull;
  poke_why_ = why;
}

bool App::idle_waits() const { return !selftest_mode() || (st_ && st_->idle_test); }

uint64_t App::boot_hold_frame() const {
  // A second past the frame the board takes a coin by (games.h): Play finds it ready.
  return game_ ? static_cast<uint64_t>(game_->coin_ready_frame) + 60 : 0;
}

bool App::wants_draw(int ran) {
  // Why a picture is drawn, noted for the self-test (SelfTest::draws_why) when it asks.
  const auto draw_for = [this](int why) {
    if (st_ && st_->note_wakes) ++st_->draws_why[why];
    return true;
  };
  // Out of sight: nothing (but a screenshot asked for, which reads the picture).
  if (hidden_ && !shot_wanted_) return false;
  // Play paced: a picture for each loop that ran the board (or for a screenshot, or a note over it); else nothing is
  // handed to the renderer, and the pacer waits.
  if (paced_ && !pacer_.old_style && mode_ == Mode::kGame && !ran && !shot_wanted_ &&
      (note_.empty() || SDL_GetTicksNS() - note_ns_ >= static_cast<uint64_t>((note_for_ + 0.1) * 1e9)))
    return false;
  if (!idle_waits() || legacy_loop_) return draw_for(0);
  // What the picture is drawn for: in words for the idle self-test (wake_counts_), by number for light-frame's.
  const char *why = nullptr;
  int code = 0;
  const uint64_t now = SDL_GetTicksNS();
  if (mode_ == Mode::kGame || restart_.on || shot_wanted_)
    why = "play", code = 1;
  else if (now < redraw_until_ns_)
    why = poke_why_, code = 2;  // something changed lately (poke)
  else if (!note_.empty() && now - note_ns_ < static_cast<uint64_t>((note_for_ + 0.1) * 1e9))
    why = "a note", code = 3;  // fading over the menu
  else if (mode_ == Mode::kMessage)
    why = nullptr;  // nothing on it moves
  else if (ran && ui_->shows_game())
    why = "the live game", code = 4;  // a page with it on
  else if (ui_->animating(ui_now()))
    why = "motion", code = 5;
  if (!why) return false;
  if (st_ && st_->idle_test) ++wake_counts_[why];
  return draw_for(code);
}

void App::wait_idle() {
  // Input wakes the loop at once. Otherwise: the board's next frame while it boots behind the menus, a held pad
  // direction's next repeat, or a look at the work going on elsewhere (the art, a check, the update, a picker).
  int ms = 250;
  if (machine_ && mode_ == Mode::kMenu && !ui_->covers_game() && machine_->frame() < boot_hold_frame()) ms = 4;
  if (held_dir_ >= 0) ms = 10;
  if (museum_player_ || museum_job_on_ || museum_waits_ || museum_load_.valid() || museum_early_.valid()) ms = 10;  // the museum's sound fed, its job looked at
  // The system's events wake the wait at once; the pads, which nothing wakes, are looked at every 8 ms meanwhile (SDL
  // would every millisecond: app.cpp), so a press on one is answered within half a refresh.
  constexpr uint64_t kPadLook = 8'000'000;
  const uint64_t until = SDL_GetTicksNS() + static_cast<uint64_t>(ms) * 1'000'000;
  for (uint64_t now = SDL_GetTicksNS(); now < until; now = SDL_GetTicksNS()) {
    const uint64_t step = std::min(until - now, kPadLook);
    if (SDL_WaitEventTimeout(nullptr, static_cast<Sint32>((step + 999'999) / 1'000'000))) return;
    SDL_UpdateJoysticks();
    // Any event the pads brought. Not SDL's poll sentinel, which its wait leaves in the queue each time it pumps: counted,
    // every look would end the rest.
    constexpr Uint32 kSentinel = SDL_EVENT_POLL_SENTINEL;
    if (SDL_HasEvents(SDL_EVENT_FIRST, kSentinel - 1) || SDL_HasEvents(kSentinel + 1, SDL_EVENT_LAST)) return;
  }
}

}  // namespace rg
