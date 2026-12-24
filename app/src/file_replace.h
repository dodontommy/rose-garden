// A file written beside its place (`x.new`, `x.tmp`) put over the old one: every save of the program's own files
// (settings, the EEPROM, states, replays, rank files and stories, ghosts, caches) ends here (docs/notes/findings.md,
// "Saving over a file held for a moment").
//
// On Windows a rename over a file is refused while another program has either file open without delete sharing: a
// virus scanner or the search indexer looking at a file just written, a backup or sync tool. Such a hold lasts a moment;
// the rename is tried again through it. Elsewhere an open file never stops a rename, and the rename is tried once.
//
// Who waits: the retry happens only while a file is held, and ends as soon as the hold does. A file held for good costs
// its caller kReplaceWait once: later saves of it try once and fail at once until one goes through. A folder or a
// read-only file in the way fails at once. Callers on the loop's thread (App::run's): the settings (App::save_settings_now), the
// EEPROM (App::save_eeprom_now, App::import_scores, App::export_scores), the replay at a credit's end with its
// picture, rank story and rank marks (App::finish_credit), the achievement records (Achievements::report), the score pace's
// best (ScorePace::end) and the enemy bullets' picture (App::save_still). On threads of their own: save states,
// practice-ranks.txt, the rank page's story and marks, ghosts, replay moments, clips, the art and museum caches.
#pragma once
#include <chrono>
#include <filesystem>
#include <system_error>

namespace rg {

// How long a rename refused for a file held is tried again before its error is given (Windows only).
constexpr std::chrono::milliseconds kReplaceWait{500};

// What a replace took, for the self-test.
struct ReplaceTries {
  int tries = 0;        // renames attempted
  double seconds = 0;   // from the first to the last
};

// Renames `from` over `to` (made or replaced), as std::filesystem::rename does. On Windows, while the rename is refused
// with access denied or a sharing or lock violation (a file held), it is tried again until it goes through or
// kReplaceWait has passed; not when `to` is a folder or read-only, nor when the last replace of `to` ran out of time
// and none has gone through since. On failure `ec` holds the last error, `to` is as it was (a rename replaces whole or not at
// all), and `from` is removed (unless another program holds it for good, when it cannot be).
void replace_file(const std::filesystem::path &from, const std::filesystem::path &to, std::error_code &ec,
                  ReplaceTries *tries = nullptr);

}  // namespace rg
