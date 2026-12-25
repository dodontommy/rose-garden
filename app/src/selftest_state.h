// What the self-test keeps while it drives one start of the program (app_selftest.cpp).
#pragma once
#include <SDL3/SDL.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "app.h"
#include "cpu_time.h"
#include "selftest_groups.h"

namespace rg {

struct GadgetProbe;      // the gadget steps' own records (gadgets_selftest.cpp)
struct PlayGadgetProbe;  // the play gadgets' (gadgets_play_selftest.cpp)

// scenarios/long-play.toml's presses: whether button `b` is held `since_coin` frames after its coin
// (gadgets_selftest.cpp).
bool long_play_held(ibara::Button b, uint64_t since_coin);
// The achievements' credit's presses, the same way (ach_selftest.cpp).
bool ach_play_held(ibara::Button b, uint64_t since_coin);

struct App::SelfTest {
  SelftestLog *log = nullptr;
  std::filesystem::path out;

  // The script: one stage at a time; a stage returns true when it is done.
  std::vector<std::function<bool()>> script;
  size_t stage = 0;
  uint64_t started_ns = 0;
  // The start's own clock: the CPU the program's main thread (the loop, the board, the script) has used since the
  // start began. A machine busy with other work makes a start longer on the wall clock, not on this one; a script that
  // spins on one stage runs it as fast as before (selftest_tick).
  double started_cpu = 0;
  uint64_t spent_ns() const { return static_cast<uint64_t>((thread_cpu_seconds() - started_cpu) * 1e9); }
  // The last time the start moved (its script a stage on, or the board a frame on), and what it had moved to then: a
  // start blocked, using no CPU, is stopped when it stands still too long (selftest_tick).
  uint64_t moved_ns = 0;
  size_t moved_stage = 0;
  uint64_t moved_frame = 0;
  bool timed_out = false;
  enum class Stop { kSpent, kStill, kWall } stop = Stop::kSpent;  // why a timed-out start was stopped
  uint64_t stage_frames = 0;  // loops spent in this stage
  uint64_t stage_ns = 0;      // when this stage began, on the wall clock
  // For a stage that waits on work done on another thread (a file read or written, art cut, a check): given up on only
  // after `seconds` on the wall clock in this stage, a limit against never. Not loops: a busy computer slows the
  // thread, not the loop, and a count of loops it would pass in a moment.
  bool stage_waited(double seconds) const {
    return static_cast<double>(SDL_GetTicksNS() - stage_ns) > seconds * 1e9;
  }
  bool waiting_for_art = true;
  bool hold_machine() const { return waiting_for_art; }
  // Events from the system that have the gadgets' screen drawn again: its own window's (shown, exposed, uncovered) and
  // the screens' (App::screens_changed). gadget-screen tells a redraw they explain from one nothing explains.
  uint64_t gadget_outside = 0;
  // Board frames a loop runs fast-forwarded where a start draws nothing it looks at (0: kFastForward, as the player's).
  int fast_frames = 0;
  // A start wants a picture of the frame just run: the loop runs no more frames (cleared each loop, drop_tick).
  bool stop_loop = false;
  // The canvas is the size of the made-up screen the window is on in full screen, not test_canvas_ (the guide's
  // screen page, selftest_first_run_screen.cpp).
  bool canvas_follows_screen = false;
  // The input-delay start's measures: run-ahead as set, whatever this computer's speed (App::run_ahead_most).
  bool run_ahead_any = false;
  // The light-frame start's measures (selftest_light_frame.cpp): the loop as a player's (paced by the system's clock,
  // resting when it has nothing to do), and the window's own events (hidden, shown again) taken as a player's window's.
  bool as_player = false;
  bool window_events = false;
  // While on: each event the loop reads, by type, and why each picture was drawn (App::wants_draw's reasons, by
  // number), so a menu that does not rest says what kept it awake.
  bool note_wakes = false;
  std::map<uint32_t, uint64_t> events_seen;
  std::map<int, uint64_t> draws_why;

  SDL_JoystickID pad_id = 0;  // the virtual pad that presses fire and walks the menus
  SDL_Joystick *pad = nullptr;

  bool blank_at_start = false;
  bool boot_shot = false;
  // Sound: before the coin, and in the 300 frames after it.
  uint64_t loud_before_coin = 0, samples_after_coin = 0, loud_after_coin = 0;
  int peak_after_coin = 0;
  bool push_failed = false;

  std::optional<Eeprom> eeprom_at_start;  // what the machine started from
  std::optional<Eeprom> saved_at_exit;
  std::string save_error, settings_error;

  size_t art_pieces = 0;
  bool art_from_cache = false;
  std::string art_problem;
  ArtSet art_set;

  std::vector<uint8_t> title_rgb;  // the English title menu's picture, to compare the Japanese one with
  int title_w = 0, title_h = 0;
  uint64_t paused_frame = 0;
  // The last screenshot: the files written, and the board's picture it was taken of.
  std::filesystem::path shot_native, shot_shown;
  std::vector<uint32_t> shot_upright;
  // The display steps: the picture before a setting changed, to compare with after.
  std::vector<uint8_t> plain_rgb;
  // The screenshot button's rebinding, as seen at each stage.
  bool rebind_waiting = false, rebind_fits = false, rebind_refused = false, rebind_shot = false;
  int nav_selection = -1;
  bool entered_settings = false;
  // settings-controls: what the page showed and wrote, whether Tab cleared a key, the picture written.
  bool ctl_ok = false, ctl_cleared = false, ctl_shot = false;
  std::string ctl_note;
  // The rebound key and the old one as the game's input port saw them (pressed or not).
  bool new_key_presses = false, old_key_presses = true;
  // rapid-fire-rate: frames counted with the rapid button held, the shot input's presses and frames down then.
  int rapid_frames = -1, rapid_presses = 0, rapid_down = 0;
  bool rapid_last = false;
  // fast-forward: the frame it was pressed at, the loops held, the frames run, the most sound queued meanwhile.
  uint64_t ff_from = 0, ff_back = 0, ff_ran = 0;
  int ff_loops = 0, ff_sound = 0;
  // pad-hotplug: a second virtual pad plugged in and pulled out during play; the pads' players after each swap.
  SDL_JoystickID pad2_id = 0, pad1_id = 0;
  int pad2_player = -1;
  std::string pad2_note;
  bool swapped = false, swapped_back = false, swap_written = false;
  // controls-add-input: the selected row and column with the d-pad still held after binding it, and Button D's cells.
  int add_row = -1, add_col = -1;
  std::vector<std::string> add_keys, add_pad;
  // controls-rate-mouse: Rapid shot's rate after a click on each chevron, and whether the chevron was drawn.
  int rate_lowered = -1, rate_raised = -1;
  bool rate_left_found = false, rate_right_found = false;
  // pad-inputs: each probe's outcome (true: it pressed its own bit on the board's port and nothing else), and the
  // ports before it.
  std::vector<bool> probe_ok;
  std::array<uint8_t, 3> probe_before{};
  // free-play-start: the frame Start was pressed, the program's coin and Start on the board's port, the stage
  // reached.
  uint64_t free_start_frame = 0;
  int free_coin_frames = 0, free_start_frames = 0;
  uint64_t free_first_coin = 0, free_first_start = 0;
  bool free_reached = false;
  // copy-fits on a small screen (the handheld group): every page drawn, those asked for by name too; no capitals
  // smaller than `least_cap` pixels (0: not measured); no keyboard key named (a pad in use).
  bool every_page = false;
  float least_cap = 0;
  bool pad_words = false;
  // A pad connected makes the hints its own, as for a player (App::pad_event): the handheld's starts.
  bool pad_hints = false;
  // handheld-resume: made-up sleeps, added to the clocks App::resume_watch reads (the loop's, the wall's).
  uint64_t mono_skew_ns = 0;
  int64_t wall_skew_ns = 0;
  // copy-fits' practice-moments page (practice-screen groups): times its moments and picture came, and did not.
  int practice_moments_shown = 0;
  std::vector<std::string> practice_moments_missing;
  HudText free_hud;
  // Save states: the trouble met, the size of the last machine state, and state-exact's two runs (the frame saved
  // at, and the RAM and picture CRCs 300 frames on, the first time and after the load).
  std::string state_error;
  size_t state_bytes = 0;
  uint64_t state_saved_at = 0, state_loaded_at = 0;
  uint32_t state_ram[2]{}, state_pic[2]{};
  bool state_noted[2]{};
  bool state_page_shot = false;
  std::optional<Eeprom> eeprom_since;  // the EEPROM written to saves/ after the save, before the load
  HudText state_hud;  // the game's texts when the state was saved
  // slow-motion and frame-advance: frames run over a number of loops.
  uint64_t speed_from = 0, slow_ran = 0, normal_ran = 0, step_still = 0, step_ran = 0;
  bool slow_on = false, slow_off = false, casual_before_slow = true, casual_after_slow = false;
  bool step_on = false, casual_after_step = false, step_from_pause = false, slow_shot = false, step_shot = false;
  // Replays: the trouble met writing one, and where the replay watched ended.
  std::string replay_error;
  uint64_t replay_end_frame = 0;
  uint32_t replay_end_ram = 0, replay_end_picture = 0;
  uint64_t replay_frames = 0;  // the file's length
  int replay_index = -1;
  uint64_t replay_ff_from = 0, replay_ff_ran = 0;
  bool replay_fast_seen = false, replay_play_shot = false, replay_paused = false;
  // replay-screen: each jump the replay's bar made (App::bar_jump): the place asked for, the frame it was asked from
  // (where the replay stood when the first step of it was pressed), where the board went, and its work RAM's and
  // picture's CRCs there, the picture shown made from it, and the jump's time.
  struct Jump {
    uint64_t target = 0, from = 0, frame = 0;
    uint32_t ram = 0, picture = 0;
    bool shown = false;  // the picture on screen is the board's at that frame
    double seconds = 0;
    // Enemy bullets on: the place left had bullets marked, and the first picture of the new place was marked.
    bool left_marks = false, marked = false;
  };
  std::vector<Jump> jumps;

  // The launcher's steps: the picker's answer planted for the next pick (none: let be) and the picks made; a check
  // of a set finished and its outcome; the idle loop on (as for a player) and what it drew; the language steps.
  std::optional<std::filesystem::path> planted_pick;
  int picks = 0;
  bool hold_pick = false;  // the next picker stays open
  // guide-skips-rom-page: the guide's pages as they came, and the steps along the top of its second.
  std::vector<Page> guide_pages;
  std::vector<std::string> guide_steps;
  bool guide_shot = false;
  bool check_done = false, check_ok = false;
  bool idle_test = false;
  uint64_t idle_draws0 = 0, idle_frame0 = 0, idle_loops0 = 0, idle_t0 = 0;
  uint64_t idle_draws = 0, idle_frames = 0, idle_loops = 0;
  int idle_sel0 = 0;
  std::string idle_why;  // what the idle seconds' pictures were drawn for, and the events that came (App::wake_counts_)
  // idle-redraw's tries: a window whose pictures were all drawn for something from outside the self-test (an event it
  // did not send, a thread's result) is measured again, three windows at most.
  int idle_try = 0;
  bool idle_watching = false;
  uint64_t idle_quiet0 = 0, idle_quiet = 0;  // App::quiet_loops_ as the window began; in it
  std::string idle_tries;
  uint64_t stick_quiet0 = 0, stick_quiet = 0;
  int stick_nudges = 0;  // idle-stick-still: the stick's small moves, the pictures drawn and loops meanwhile
  uint64_t stick_draws = 0, stick_loops = 0, stick_last_ns = 0;
  int stick_try = 0;        // idle-stick-still's tries, as idle-redraw's: measured again when woken from outside
  std::string stick_tries;
  double cpu0 = 0, cpu_before = 0, cpu_after = 0;
  uint64_t cpu_draws_before = 0, cpu_draws_after = 0;
  std::string cpu_note;
  uint64_t wait_t0 = 0;
  int last_pick_for = -1, first_pick_for = -1;  // the PickFor of the last pick, and of the first
  uint64_t hold_t0 = 0, hold_draws_a = 0, hold_draws_b = 0, hold_loops_a = 0;
  int hold_moves = 0, hold_moves_a = 0, hold_moves_b = 0, hold_last_sel = 0;
  bool upd_not_offered = false;
  std::string upd_skipped_disk;
  std::string set_before;                    // where the set was before a bad one was offered
  std::filesystem::path mame_dir;            // the self-test's MAME nvram folders
  std::vector<char> mame_exported, mame_nv_before;
  bool mame_export_same = false, mame_asked = false;
  uint64_t mame_frame_before = 0;
  std::shared_ptr<GadgetProbe> gadget_probe;
  std::shared_ptr<PlayGadgetProbe> play_probe;
  // The ghost: the words a ghost file was last refused with (cleared by one taken), and where the replays page last
  // saved one.
  std::string ghost_refused;
  std::filesystem::path ghost_saved_to;
  int ghost_ready_told = 0;  // times a ghost made for saving came after the player left the replays page (no picker)
  // The replay board (board_screen_selftest.cpp): the stand-in the program's Board asks instead of the network (none:
  // every request answers offline), and the clipboard the program writes and reads instead of the system's.
  http::Transport board_transport;
  std::string clipboard;

  ~SelfTest() {
    if (pad) SDL_CloseJoystick(pad);
    if (pad_id) SDL_DetachVirtualJoystick(pad_id);
    if (pad2_id) SDL_DetachVirtualJoystick(pad2_id);
  }
};

}  // namespace rg
