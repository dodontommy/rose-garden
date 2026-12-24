// zip-in-zip: a ROM set zip packed inside another zip (or a folder) is read as the set. The self-test's own good set
// (the one --game gives) is wrapped three ways: stored in a zip, deflated in a zip one level down in a folder, and in
// a folder of its own one level down. Each, dropped on the no-set screen, is accepted as its game and remembered as
// the outer path, nothing written beside it; a second start with only what settings.toml remembers loads it again.
// A zip holding two zips, and one whose inner set has a damaged u24, are refused: the ROM check names the zips found,
// or the inner zip and the file, and both are pictured (zip-in-zip-several*.png, zip-in-zip-damaged*.png).
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>

#include "app.h"
#include "crc32.h"
#include "miniz.h"
#include "selftest_groups.h"
#include "selftest_state.h"
#include "selftest_util.h"
#include "utf8.h"

namespace rg {
namespace {

using namespace selftest;

constexpr const char *kStep = "zip-in-zip";

// One file to put in a zip: its name in the zip, its bytes, and whether they are deflated there.
struct ZipItem {
  std::string name;
  const std::vector<uint8_t> *data = nullptr;
  bool deflate = false;
};

void put16(std::vector<uint8_t> &out, uint32_t v) {
  out.push_back(static_cast<uint8_t>(v));
  out.push_back(static_cast<uint8_t>(v >> 8));
}
void put32(std::vector<uint8_t> &out, uint32_t v) {
  put16(out, v & 0xffff);
  put16(out, v >> 16);
}

// A zip of `items`, as a plain zip tool writes one (no zip64: the self-test's are far under 4 GB). Empty on trouble.
std::vector<uint8_t> make_zip(const std::vector<ZipItem> &items) {
  std::vector<uint8_t> out, dir;
  uint16_t n = 0;
  for (const ZipItem &it : items) {
    const std::vector<uint8_t> &d = *it.data;
    const uint32_t crc = ibara::crc32(0, d.data(), d.size());
    const uint8_t *body = d.data();
    size_t body_size = d.size();
    void *packed = nullptr;
    if (it.deflate) {
      packed = tdefl_compress_mem_to_heap(d.data(), d.size(), &body_size,
                                          static_cast<int>(tdefl_create_comp_flags_from_zip_params(1, -15, 0)));
      if (!packed) return {};
      body = static_cast<const uint8_t *>(packed);
    }
    const uint32_t offset = static_cast<uint32_t>(out.size());
    const uint16_t method = it.deflate ? 8 : 0;
    auto head = [&](std::vector<uint8_t> &o, bool central) {
      put32(o, central ? 0x02014b50 : 0x04034b50);
      if (central) put16(o, 20);  // made by
      put16(o, 20);               // needed
      put16(o, 0);                // flags
      put16(o, method);
      put16(o, 0);       // time
      put16(o, 0x5b95);  // date: 2025-12-21
      put32(o, crc);
      put32(o, static_cast<uint32_t>(body_size));
      put32(o, static_cast<uint32_t>(d.size()));
      put16(o, static_cast<uint32_t>(it.name.size()));
      put16(o, 0);  // extra
      if (central) {
        put16(o, 0);  // comment
        put16(o, 0);  // disk
        put16(o, 0);  // internal attributes
        put32(o, 0);  // external
        put32(o, offset);
      }
      o.insert(o.end(), it.name.begin(), it.name.end());
    };
    head(out, false);
    out.insert(out.end(), body, body + body_size);
    head(dir, true);
    if (packed) mz_free(packed);
    ++n;
  }
  const uint32_t dir_at = static_cast<uint32_t>(out.size());
  out.insert(out.end(), dir.begin(), dir.end());
  put32(out, 0x06054b50);
  put16(out, 0);
  put16(out, 0);
  put16(out, n);
  put16(out, n);
  put32(out, static_cast<uint32_t>(dir.size()));
  put32(out, dir_at);
  put16(out, 0);
  return out;
}

bool write_file(const std::filesystem::path &p, const std::vector<uint8_t> &d) {
  std::error_code ec;
  std::filesystem::create_directories(p.parent_path(), ec);
  std::ofstream out(p, std::ios::binary);
  out.write(reinterpret_cast<const char *>(d.data()), static_cast<std::streamsize>(d.size()));
  return static_cast<bool>(out) && !d.empty();
}

std::vector<uint8_t> read_file(const std::filesystem::path &p) {
  std::ifstream in(p, std::ios::binary);
  return std::vector<uint8_t>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

// The wrapped sets, and what each start saw of them.
struct Wrapped {
  const char *what;               // for the note
  std::filesystem::path outer;    // what the player gives
  std::string inner;              // the zip inside it, as the program should name it
  bool accepted = false, remembered = false, named = false, again = false;
  std::string remembered_as;      // settings.toml's path for the game after it was accepted
  std::string seen;               // what went wrong, for the note
};
struct Refused {
  const char *what, *file;
  std::filesystem::path outer;
  bool refused = false, said = false, drawn = false, wrote = false;
  std::string seen;
};
struct Shared {
  std::vector<Wrapped> good;
  std::vector<Refused> bad;
  size_t again = 0;  // the good one the second start is for
  std::string inner_name;  // the good set's own zip name ("ibara.zip")
  bool panel = false;      // the game data panel names the zip inside the set in use
  bool guide = false;      // and the guide's ROM set page
  std::string panel_seen;
};
Shared g_zip;

}  // namespace

void zip_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first) {
  std::error_code ec;
  g_zip = Shared{};
  const std::filesystem::path sets = options.data / "selftest-zip-sets";
  std::filesystem::remove_all(sets, ec);
  std::filesystem::create_directories(sets, ec);
  std::string trouble;
  {
    // The good set's own zip as it is (a folder's files are zipped first), and its files with u24 damaged.
    const std::filesystem::path given = *options.game;
    std::vector<uint8_t> own;
    RomSetResult good = read_rom_set(given);
    if (!good.problems.empty() || !good.game) trouble = "the self-test's own set is not good";
    std::string name = path_to_utf8(given.filename());
    if (trouble.empty() && std::filesystem::is_regular_file(given, ec)) {
      own = read_file(given);
    } else if (trouble.empty()) {
      std::vector<ZipItem> files;
      for (size_t i = 0; i < 4; ++i) files.push_back({good.game->files[i].name, &good.files.data[i], false});
      own = make_zip(files);
      name = std::string(good.game->mame_set) + ".zip";
    }
    g_zip.inner_name = name;
    std::vector<uint8_t> damaged_zip;
    if (trouble.empty()) {
      std::vector<uint8_t> &u24 = good.files.data[3];
      if (u24.size() > 0x1234) u24[0x1234] ^= 0x01;
      std::vector<ZipItem> files;
      for (size_t i = 0; i < 4; ++i) files.push_back({good.game->files[i].name, &good.files.data[i], false});
      damaged_zip = make_zip(files);
    }
    good = RomSetResult{};
    const std::vector<uint8_t> note_bytes = {'A', ' ', 'r', 'e', 'a', 'd', 'm', 'e', '.', '\n'};
    const std::vector<uint8_t> extras = make_zip({{"readme.txt", &note_bytes, false}});
    const std::string in_folder = "Ibara Arcade/" + name;
    g_zip.good = {
        {"wrapped stored", sets / "Ibara-Arcade_EN.zip", name},
        {"wrapped deflated, one level in a folder", sets / "Ibara (deflated).zip", in_folder},
        {"a folder holding it one level down", sets / "Ibara folder", in_folder},
    };
    g_zip.bad = {
        {"two zips inside", "", sets / "Ibara with extras.zip"},
        {"its inner set's u24 damaged", "u24", sets / "Ibara damaged inside.zip"},
        {"a folder of six zips (as MAME's roms folder)", "", sets / "roms"},
    };
    bool made = trouble.empty();
    made = made && write_file(g_zip.good[0].outer, make_zip({{name, &own, false}}));
    made = made && write_file(g_zip.good[1].outer, make_zip({{in_folder, &own, true}}));
    made = made && write_file(g_zip.good[2].outer / "Ibara Arcade" / name, own);
    made = made && write_file(g_zip.bad[0].outer, make_zip({{name, &own, false}, {"extras/readme.zip", &extras, false}}));
    made = made && write_file(g_zip.bad[1].outer, make_zip({{name, &damaged_zip, false}}));
    // Five other zips whose names come before the set's: the set's is named all the same.
    made = made && write_file(g_zip.bad[2].outer / name, extras);
    for (const char *other : {"a1.zip", "a2.zip", "a3.zip", "a4.zip", "a5.zip"})
      made = made && write_file(g_zip.bad[2].outer / other, extras);
    if (!made && trouble.empty()) trouble = "the wrapped sets could not be written";
  }
  if (!trouble.empty()) {
    log.steps.push_back({kStep, false, "", trouble});
    std::filesystem::remove_all(sets, ec);
    return;
  }
  const Listing before = listing(sets);

  // A data folder with the guide done and the art the first start cut, and no set remembered.
  auto fresh = [&](const char *name) {
    const std::filesystem::path d = options.data / name;
    std::filesystem::remove_all(d, ec);
    std::filesystem::create_directories(game_dir(d, "ibara") / "cache", ec);
    for (const auto &f : std::filesystem::directory_iterator(game_dir(first, "ibara") / "cache", ec))
      std::filesystem::copy_file(f.path(), game_dir(d, "ibara") / "cache" / f.path().filename(), ec);
    return d;
  };
  auto run = [&](int phase, const std::filesystem::path &data) {
    Options o = options;
    o.game.reset();
    o.selftest_phase = phase;
    o.log = &log;
    o.data = data;
    App app(std::move(o));
    app.run();
  };
  {
    const std::filesystem::path data = fresh("selftest-zip");
    Settings s;
    s.first_run_done = true;
    save_settings(data, s);
    run(kZipSelftestPhase, data);
  }
  // The second start of each: nothing on the command line, the set as settings.toml remembered it.
  for (size_t i = 0; i < g_zip.good.size(); ++i) {
    Wrapped &w = g_zip.good[i];
    if (!w.remembered) continue;
    const std::filesystem::path data = fresh("selftest-zip-again");
    Settings s;
    s.first_run_done = true;
    s.rom_set["ibara"] = w.remembered_as;
    s.last_game = "ibara";
    save_settings(data, s);
    g_zip.again = i;
    run(kZipAgainSelftestPhase, data);
  }
  const Listing after = listing(sets);
  const std::vector<std::string> beside = changes(before, after);

  bool ok = beside.empty();
  std::string note;
  for (const Wrapped &w : g_zip.good) {
    const bool here = w.accepted && w.remembered && w.named && w.again;
    ok = ok && here;
    note += std::string(note.empty() ? "" : "; ") + w.what + " (" + path_to_utf8(w.outer.filename()) + "): " +
            (w.accepted ? "accepted as Ibara" : "NOT accepted") +
            (w.remembered ? ", remembered as the outer path" : ", NOT remembered as the outer path") +
            (w.named ? ", " + w.inner + " named as what was read" : ", the inner zip NOT named") +
            (w.again ? ", loaded again on a second start" : ", NOT loaded again on a second start") + w.seen;
  }
  for (const Refused &r : g_zip.bad) {
    const bool here = r.refused && r.said && r.drawn && r.wrote;
    ok = ok && here;
    note += std::string("; ") + r.what + ": " + (r.refused ? "refused" : "NOT refused") +
            (r.said ? ", the screen names the inner zip and the problem" : ", the screen does NOT name it") +
            (r.drawn ? "" : ", NOT drawn whole") + (r.wrote ? "" : ", the picture NOT written") + r.seen;
  }
  ok = ok && g_zip.panel && g_zip.guide;
  note += std::string("; the guide's ROM set page ") +
          (g_zip.guide ? "names it (zip-in-zip-guide.png)" : "does NOT name it");
  note += std::string("; the game data panel ") +
          (g_zip.panel ? "names the zip inside the set in use, " + g_zip.panel_seen + " (zip-in-zip-panel.png)"
                       : "does NOT name the zip inside the set in use (" + g_zip.panel_seen + ")");
  note += beside.empty() ? "; nothing written beside the player's files"
                         : "; WRITTEN beside the player's files: " + listed(beside);
  // The board's screens have three colours, which the gate's blank-picture test cannot take: named here instead.
  note += "; pictured: zip-in-zip-several.png, zip-in-zip-damaged.png, zip-in-zip-folder.png (and -japanese)";
  log.steps.push_back({kStep, ok, g_zip.panel ? "zip-in-zip-panel.png" : "", note});
  std::filesystem::remove_all(sets, ec);
  std::filesystem::remove_all(options.data / "selftest-zip", ec);
  std::filesystem::remove_all(options.data / "selftest-zip-again", ec);
}

void App::add_zip_steps() {
  auto &S_ = st_->script;
  auto wait = [this](uint64_t n) { return [this, n] { return st_->stage_frames >= n; }; };
  const GameDesc &ibara = default_game();

  if (opt_.selftest_phase == kZipAgainSelftestPhase) {
    S_.push_back(wait(4));
    S_.push_back([this, &ibara] {
      Wrapped &w = g_zip.good[g_zip.again];
      const auto inner = set_inner_.find(ibara.id);
      w.again = machine_ && game_ == &ibara && set_shown_ == w.remembered_as && inner != set_inner_.end() &&
                inner->second == w.inner;
      if (!w.again)
        w.seen += std::string(" (the second start: ") + (machine_ ? "a game runs" : "NO game runs") + " from " +
                  (set_shown_.empty() ? "nothing" : set_shown_) + ", read inside it: " +
                  (inner == set_inner_.end() || inner->second.empty() ? "nothing" : inner->second) + ")";
      quit_ = true;
      return true;
    });
    return;
  }

  // The ROM check's screen as it stands, pictured in English and in Japanese, and read back dot by dot.
  auto picture = [this](Refused &r, const std::string &file) {
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    render();
    const bool read = read_canvas(rgb, w, h);
    present();
    const std::string wrong = read ? board_problems(rgb, w, h, message_, false) : "no picture";
    r.drawn = wrong.empty() && message_fit_;
    if (!wrong.empty()) r.seen += " (" + wrong + ")";
    r.wrote = read && write_png(st_->out / (file + ".png"), rgb, w, h);
    const std::string keep = language();
    set_language("ja");
    message_ = message_make_();
    render();
    rgb.clear();
    const bool read_ja = read_canvas(rgb, w, h);
    present();
    const std::string wrong_ja = read_ja ? board_problems(rgb, w, h, message_, false) : "no picture";
    r.drawn = r.drawn && wrong_ja.empty() && message_fit_;
    if (!wrong_ja.empty()) r.seen += " (in Japanese: " + wrong_ja + ")";
    r.wrote = r.wrote && read_ja && write_png(st_->out / (file + "-japanese.png"), rgb, w, h);
    set_language(keep);
    message_ = message_make_();
  };

  S_.push_back(wait(4));
  // Refused first, as dropped on the no-set screen.
  S_.push_back([=, this, &ibara] {
    Refused &r = g_zip.bad[0];
    r.refused = !open_rom_set(r.outer) && mode_ == Mode::kMessage && !machine_ && message_.fault;
    // What was found, every zip named, and what to give instead.
    std::string notes;
    for (const std::string &n : message_.set_notes) notes += n + " ";
    const bool names = notes.find(g_zip.inner_name) != std::string::npos &&
                       notes.find("extras/readme.zip") != std::string::npos;
    const bool what = !message_.paragraphs.empty() &&
                      message_.paragraphs[0] == format(tr(S::kBadSetSeveralLead), {ibara.title_en, ibara.mame_set});
    const bool unread = std::all_of(message_.files.begin(), message_.files.end(),
                                    [](const Message::File &f) { return f.mark == RomMark::kUnread; });
    r.said = names && what && unread && message_.inner.empty();
    if (!r.said)
      r.seen += " (it says: " + notes + (what ? "" : "; NOT what to give instead") +
                (unread ? "" : "; files marked as if read") + ")";
    picture(r, "zip-in-zip-several");
    return true;
  });
  S_.push_back(wait(4));
  S_.push_back([=, this] {
    Refused &r = g_zip.bad[1];
    r.refused = !open_rom_set(r.outer) && mode_ == Mode::kMessage && !machine_ && message_.fault;
    const std::vector<const Message::File *> faults = message_.faults();
    const bool file = faults.size() == 1 && faults[0]->spec->name == std::string(r.file) &&
                      faults[0]->mark == RomMark::kBad && faults[0]->notes.size() == 1;
    const bool inner = message_.inner == format(tr(S::kCheckInner), {g_zip.inner_name});
    r.said = file && inner;
    if (!r.said)
      r.seen += std::string(" (") + (file ? "" : "u24 NOT marked bad alone; ") +
                (inner ? "" : "the inner zip named as \"" + message_.inner + "\"") + ")";
    picture(r, "zip-in-zip-damaged");
    return true;
  });
  // A folder of zips: the set's own zip named first, and choose it rather than the folder (not "unzip it").
  S_.push_back(wait(4));
  S_.push_back([=, this, &ibara] {
    Refused &r = g_zip.bad[2];
    r.refused = !open_rom_set(r.outer) && mode_ == Mode::kMessage && !machine_ && message_.fault;
    std::string notes;
    for (const std::string &n : message_.set_notes) notes += n + " ";
    const std::string folder_lead = format(tr(S::kBadSetSeveralFolderLead), {ibara.title_en, ibara.mame_set});
    const bool names = notes.find(g_zip.inner_name) != std::string::npos && notes.find("6") != std::string::npos;
    const bool what = !message_.paragraphs.empty() && message_.paragraphs[0] == folder_lead;
    r.said = names && what && message_.inner.empty();
    if (!r.said)
      r.seen += " (it says: " + notes + (names ? "" : "; the set's zip NOT named") +
                (what ? "" : "; NOT to choose the set's zip") + ")";
    picture(r, "zip-in-zip-folder");
    return true;
  });
  // Then each good one: accepted, remembered as given, the zip inside named, nothing written beside it.
  for (size_t i = 0; i < g_zip.good.size(); ++i) {
    S_.push_back(wait(4));
    S_.push_back([this, i, &ibara] {
      Wrapped &w = g_zip.good[i];
      const bool started = open_rom_set(w.outer);
      w.accepted = started && game_ == &ibara && machine_ && mode_ == Mode::kMenu;
      std::string warning;
      const Settings disk = load_settings(opt_.data, warning);
      const auto kept = disk.rom_set.find(ibara.id);
      w.remembered_as = kept == disk.rom_set.end() ? std::string() : kept->second;
      w.remembered = w.accepted && w.remembered_as == shown_path(w.outer) && set_shown_ == w.remembered_as;
      const auto inner = set_inner_.find(ibara.id);
      w.named = inner != set_inner_.end() && inner->second == w.inner && ui_state().set_inner == w.inner;
      if (!w.accepted && mode_ == Mode::kMessage) {
        w.seen += " (" + message_.title;
        for (const std::string &n : message_.set_notes) w.seen += "; " + n;
        for (const Message::File *f : message_.faults()) w.seen += std::string("; ") + f->spec->name;
        w.seen += ")";
      }
      if (!w.remembered) w.seen += " (remembered as \"" + w.remembered_as + "\")";
      return true;
    });
  }
  // The last one's game data panel, over the game select: where the set is, and the zip inside it that is read.
  auto press = [&](SDL_Scancode sc) {
    S_.push_back([this, sc] {
      push_key(window_, sc, true);
      push_key(window_, sc, false);
      return true;
    });
    S_.push_back(wait(6));
  };
  S_.push_back([this] {
    const bool done = art_.ok() || (art_job_.done() && !art_job_.running()) || st_->stage_waited(150);  // its thread
    if (done) st_->waiting_for_art = false;
    return done;
  });
  // What the drawn pages say: the words of `region` the ink log saw, and the page pictured.
  auto drawn_line = [this](const std::string &file, const char *region, const std::string &line, bool &wrote) {
    InkLog &log = ink_log();
    log.boxes.clear();
    log.regions.clear();
    log.on = true;
    render();
    log.on = false;
    bool drawn = false;
    for (const InkBox &b : log.boxes) drawn = drawn || ((!region || b.region == region) && b.text == line);
    log.boxes.clear();
    std::string note;
    wrote = shoot(file, note);
    return drawn;
  };
  // The guide's ROM set page, as a first start shows it for the set.
  S_.push_back([this] {
    ui_->open(Page::kRomCheck);
    return true;
  });
  S_.push_back(wait(48));
  S_.push_back([this, drawn_line] {
    const Wrapped &w = g_zip.good.back();
    bool wrote = false;
    const bool drawn = drawn_line("zip-in-zip-guide.png", nullptr, format(tr(S::kCheckInner), {w.inner}), wrote);
    g_zip.guide = ui_->page() == Page::kRomCheck && drawn && wrote;
    ui_->open(Page::kTitle);
    return true;
  });
  S_.push_back(wait(48));
  press(SDL_SCANCODE_ESCAPE);
  S_.push_back(wait(48));
  press(SDL_SCANCODE_TAB);
  S_.push_back(wait(48));
  S_.push_back([this, drawn_line] {
    const Wrapped &w = g_zip.good.back();
    bool wrote = false;
    const bool drawn =
        drawn_line("zip-in-zip-panel.png", "the game data panel", format(tr(S::kCheckInner), {w.inner}), wrote);
    const GameDataView v = game_data_view();
    g_zip.panel = ui_->page() == Page::kGameData && v.set_path == w.remembered_as && v.set_inner == w.inner &&
                  !v.size.empty() && drawn && wrote;
    g_zip.panel_seen = ui_->page() != Page::kGameData ? "NOT open"
                       : !drawn                        ? "the line NOT drawn"
                       : v.size.empty()                ? "the set's size NOT given"
                                                       : "";
    if (g_zip.panel) g_zip.panel_seen = v.size;
    quit_ = true;
    return true;
  });
}

// Its groups and its starts' steps, registered for run_selftest (selftest_groups.h).
namespace {
struct ZipSteps;
}  // namespace

template <>
void App::group_steps<ZipSteps>() {
  add_zip_steps();
}

namespace {

[[maybe_unused]] const bool kGroupSteps = selftest_steps(
    [](int p) { return p == kZipSelftestPhase || p == kZipAgainSelftestPhase; }, &App::group_steps<ZipSteps>);
[[maybe_unused]] const bool kZipGroup = selftest_group("zip", 290, [](SelftestRun &r) {
  zip_selftests(r.log, r.options, r.art);
});

}  // namespace

}  // namespace rg
