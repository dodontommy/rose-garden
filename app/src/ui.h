// The menus (docs/spec/app.md, "Menus"): the first-start guide, the game-select level, each game's title menu, the
// pause menu over the frozen game, the settings pages and About. One design for all of them: the game's own art
// (art.h) composed with the program's restrained drawing and type, the poster's palette with the grey-teal band
// carrying titles and the selected item, eased motion. Keyboard, pad and mouse all work everywhere.
#pragma once
#include <SDL3/SDL.h>

#include <array>
#include <cmath>
#include <deque>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "art.h"
#include "audio.h"
#include "board_view.h"
#include "challenge_view.h"
#include "displays.h"
#include "draw.h"
#include "games.h"
#include "museum_view.h"
#include "practice_view.h"
#include "records_view.h"
#include "replay_marks.h"
#include "settings.h"
#include "strings.h"
#include "text.h"

namespace rg {

struct GadgetPlan;  // gadgets.h
struct RankView;    // rank_view.h

// kStates: the save-state slots (saving or loading, as two tabs); kReplays: the recorded credits; kReplayEnd: over
// the last frame of a replay played to its end. kGameData: a game's ROM set and saves, over the game select;
// kUpdate: a newer release, offered over the menu it was found in. kRecords: the game's achievements and best scores
// (records_page.cpp). kScreenChoice: the screens connected drawn as they stand, one chosen (the guide's screen step
// with two or more screens; Settings > Display > Screen). kMuseum: the game's own pictures and music, two rooms
// (ui_museum.cpp). kRankStory: what moved the rank in a credit (ui_rank.cpp), over the frozen game after a game over,
// or over the replays, the end of a replay or the Records page.
// kChallengeMake: a challenge made from the start the Practice page shows, over it (ui_challenge.cpp);
// kChallengeEnd: over the frozen game, a challenge done or failed.
// kBoard: the runs players shared for the game at hand (ui_board.cpp), from the title menu; kBoardRun: one of them
// opened, over it; kShare: a replay shared, over the replays page.
enum class Page { kWelcome, kRomCheck, kScreenChoice, kOrientation, kControlsIntro, kGameSelect, kTitle, kPause, kSettings, kAbout,
                  kRestarting, kControls, kStates, kReplays, kReplayEnd, kGameData, kUpdate, kRecords, kMuseum,
                  kRankStory, kPractice, kChallengeMake, kChallengeEnd, kBoard, kBoardRun, kShare };

// kAdd: on the Controls page, bind a further input to a cell, keeping the one it has.
enum class Nav { kUp, kDown, kLeft, kRight, kConfirm, kBack, kPrevTab, kNextTab, kAlt, kAdd };

// What the menus ask the program to do. The save-state and replay actions name their slot or replay in
// Ui::action_index, the game data panel's its game (an index into games()).
enum class Action { kPlay, kResume, kRestartCredit, kQuitToMenu, kQuit, kOperatorMenu, kOpenDataFolder,
                    kFirstRunDone, kSwapPads, kSaveState, kLoadState, kDeleteState, kListReplays, kWatchReplay,
                    kDeleteReplay, kRestartReplay, kStopReplay,
                    // The game data panel: opened; the set checked again; a set picked as a zip or a folder; the
                    // game's folder opened; the set forgotten; MAME's scores picked as a file or a folder, then
                    // confirmed; the scores written out.
                    kOpenGameData, kCheckRomSet, kChooseRomSet, kChooseRomFolder, kOpenGameFolder, kForgetRomSet,
                    kImportScores, kImportScoresFolder, kImportConfirm, kExportScores,
                    // A card chosen whose game has a set remembered but is not the one running: the panel opens on
                    // a check of that set, and the game starts from it (its title menu) when it checks out.
                    kSwitchGame,
                    // Updates: asked for now; the newer release's page opened; its version skipped.
                    kCheckUpdatesNow, kOpenRelease, kSkipVersion,
                    // The question after the game moved to the screen chosen: kept, or back to the one before.
                    kKeepScreen, kRevertScreen,
                    // The museum: opened (made on its first visit); a sound played (action_index), stopped; loop or
                    // once.
                    kMuseumOpen, kMuseumPlay, kMuseumStop, kMuseumLoop,
                    // The rank's story: of a replay of the list (action_index), of the player's best credit kept
                    // (the Records page), of the replay ended; one of its moments watched in the replay (action_index,
                    // in the credit Ui::rank_credit); the page closed.
                    kRankOfReplay, kRankOfBest, kRankOfReplayEnded, kRankMoment, kRankClose,
                    // Practice (practice_view.h): the page opened or left; a start from a stage or boss as
                    // practice_choice() says; a replay's moments asked for (action_index: its place in the page's
                    // list) and a moment taken over (practice_choice().moment); a start being made let go; Start
                    // again; back to the page from play; the replay watched taken over where it is.
                    kPracticeOpen, kPracticeLeave, kPracticeStart, kPracticeMoments, kPracticeTakeOver,
                    kPracticeCancel, kPracticeAgain, kPracticeChange, kPracticeTakeOverHere,
                    // Challenges (challenge_view.h): a file picked; one of the list started or its proof checked
                    // (action_index, its place in the list; -1: the proof of the try just ended); the one made saved
                    // (challenge_draft()); at the end, tried again or back to it on the Practice page.
                    kChallengeOpenFile, kChallengeStart, kChallengeCheckProof, kChallengeSave, kChallengeAgain,
                    kChallengeBack,
                    // The ghost: a ghost file picked (Settings > Game); a replay saved as a ghost (its index).
                    kChooseGhost, kSaveGhost,
                    // Clips (app_clips.cpp): the folder of screenshots and clips opened; a replay's next mark (its
                    // start, its end, then the stretch saved); both marks forgotten.
                    kOpenMedia, kClipMark, kClipClearMarks,
                    // The replay board (ui_board.cpp, app_board.cpp): the Shared runs page opened or left; a list
                    // asked for (Ui::board_list()), its next page, asked again; a run opened by its code
                    // (Ui::board_open_code()), let go; watched, raced, saved to the player's replays. A replay shared
                    // (action_index, with Ui::share_name()), taken off the board, its code copied; the dialog closed;
                    // the clipboard asked for, for a code (Ui::type_paste answers).
                    kBoardOpen, kBoardLeave, kBoardList, kBoardMore, kBoardRefresh, kBoardOpenRun, kBoardRunClose,
                    kBoardWatch, kBoardRace, kBoardSaveRun, kShareStart, kShareRemove, kShareCopy, kShareClose,
                    kBoardPaste };

// The game data panel's facts about one game, from the program.
struct GameDataView {
  int game = -1;                  // its index in games()
  bool has_set = false;           // a ROM set is remembered for it
  bool in_use = false;            // the game running now came from it
  std::string set_path, size;     // where the set is and how big, as shown
  std::string scores;             // its saved EEPROM, as shown ("Kept since 19 Dec 2026"), or empty
  std::string busy;               // what is under way (a check, a picker open), or empty
  bool checked = false, check_ok = false;  // a check (or a set picked) finished, and its outcome
  std::string verdict;            // its headline, or empty for the check's own
  std::string check_inner;        // the zip inside the set checked that was read as the set, or ""
  std::string set_inner;          // the same for the set remembered (as the game in use read it), or ""
  std::vector<std::pair<std::string, std::string>> files;  // after it: each file and what is wrong ("" matches)
  std::string message;            // the last outcome (scores imported, a file refused), or empty
  bool message_bad = false;
};

// A newer release found (UiState::update): its version, this program's, and the release's file for this system
// (empty when it has none).
struct UpdateView {
  std::string version, current, file;
};

// A save-state slot as the menus show it.
struct SlotView {
  bool used = false;
  std::string saved;          // when, as shown
  std::string saved_date, saved_clock;  // the same in two parts: "19 Dec 2026", "14:32"
  std::string stage;
  long long score = -1;
  bool casual = false;
  std::string problem;        // the file cannot be read
  SDL_Texture *picture = nullptr;  // upright 240 x 320, or null
};

// A recorded credit as the menus show it.
struct ReplayView {
  std::string recorded;  // when, as shown
  std::string recorded_date, recorded_clock;  // the same in two parts
  std::string length;    // "4:07"
  std::string stage;
  long long score = -1;
  uint64_t frames = 0;
  bool casual = false;
  std::string problem;   // the file cannot be read
  // On the replay board: its code (shared from here), the name it went as and the day; whether its key to take it
  // off is kept. A run saved from the board: the name of the player who shared it. Why it would not be ranked if
  // shared ("" as far as can be known before the board's check).
  std::string shared_code, shared_name, shared_day;
  bool shared_removable = false;
  std::string from_board;
  std::string unranked;
};

enum class Device { kKeyboard, kPad, kMouse };

// The bar along the foot of the screen while a replay plays (ui_replay_bar.cpp): how long the credit is, where it
// stands, how far a jump can already go, and its marks. There for a few seconds after a key is touched.
struct ReplayBarView {
  float alpha = 0;             // 0: away (nothing drawn), 1: shown
  uint64_t frames = 0;         // the replay's length
  uint64_t at = 0;             // the frame shown
  uint64_t reached = 0;        // a jump can go up to here now
  std::vector<ReplayMark> marks;
  bool has_target = false;     // a place asked for and not yet shown: held, waiting to be reached, or being gone to
  uint64_t target = 0;
  bool waiting = false;        // not reached yet: it goes there once it is
  std::string label;           // the mark gone to ("Stage 3 boss"), or why a jump failed
  bool label_bad = false;
  float label_alpha = 0;
  bool hover = false;          // the mouse over the track, at hover_x (the canvas's pixels)
  float hover_x = 0;
  bool tip = false;            // the first row names the time and mark under the pointer (else the label)
  bool dragging = false;
  Device device = Device::kKeyboard;  // whose keys the hints show
};
// A mark's name as the bar and the replays page say it: "Stage 3", "Stage 3 boss", "Stage 3: life lost".
std::string replay_mark_name(const ReplayMark &m);

// What runs the board's CPU (About says): the recompiler, or the interpreter because settings.toml asks for it
// (cpu_engine = "interpreter") or because the system gives no executable memory. None: no board yet.
enum class CpuEngineUse { kNone, kRecompiler, kInterpreterChosen, kInterpreterNoMemory };

// What the program tells the menus each frame.
struct UiState {
  const GameDesc *game = nullptr;
  std::string set_path;          // as given
  std::string set_inner;         // the zip inside it that was read as the set, or ""
  bool set_given = false;        // on the command line, as the launcher's Easy Setup does: the guide says nothing of it
  bool machine_running = false;  // a machine exists (the set is good)
  CpuEngineUse cpu_engine = CpuEngineUse::kNone;  // what runs its CPU
  int run_ahead_most = 2;  // the most frames run-ahead holds at full speed on this computer (App::run_ahead_most)
  uint64_t machine_frame = 0;
  SDL_Texture *game_tex = nullptr;  // the live picture, upright 240 x 320
  bool game_drawn = false;          // the game has drawn something
  SDL_FRect game_rect{};            // where the game is drawn when it is on screen (before it is turned)
  SDL_FRect footprint{};            // and where it lands, turned
  // The Display page's preview (wants_screen_preview()): the screen as the game would show it, halved, and at full
  // size (screen_w x screen_h, the canvas's size), else null.
  SDL_Texture *screen_preview = nullptr, *screen_full = nullptr;
  int screen_w = 0, screen_h = 0;
  // The Display page's Enemy bullets row: its picture of the look chosen (BulletStill::kW x kH, upright), from the
  // game's own picture, or the program's sample before the game has shown its bullets.
  SDL_Texture *bullet_still = nullptr;
  bool bullet_still_sample = false;
  // Where its bullets are on the screen (canvas pixels) when it was taken from the picture standing now: the Display
  // page's close-up looks there while the row is selected.
  bool bullet_focus = false;
  float bullet_focus_x = 0, bullet_focus_y = 0;
  // The screens connected, numbered left to right (displays.h), for the Display page's Screen row; and while the
  // game asks to keep the screen it moved to, the seconds left before it goes back (else -1).
  std::vector<ScreenInfo> screens;
  float screen_ask_left = -1;
  // The screen the window is on now (one of `screens`), 0 when not known; the Gadget screen row leaves it out.
  SDL_DisplayID screen_on = 0;
  // While the gadgets are on a screen of their own (gadget_screen.h), its number (from 1; else 0), its size, and the
  // Gadgets page's picture of it (halved), else null.
  int gadget_screen = 0, gadget_w = 0, gadget_h = 0;
  SDL_Texture *gadget_preview = nullptr;
  float art_progress = -1;          // 0..1 while the art is being made, else -1
  float restart_progress = 0;       // 0..1 while a credit restarts
  std::string pad_name;             // the first pad, or empty
  std::array<std::string, 2> pads;  // each player's pad by name, or empty
  std::array<SDL_GamepadType, 2> pad_types{SDL_GAMEPAD_TYPE_UNKNOWN, SDL_GAMEPAD_TYPE_UNKNOWN};
  int pads_waiting = 0;             // pads connected beyond the two players'
  std::string stage;                // under the pause menu: the stage's name as the game shows it, or empty
  long long score = -1, top = -1;   // and the 1P score and the top score, or -1
  std::string data_dir;
  // Save states and replays.
  std::vector<SlotView> slots;      // kStateSlots of them, from the game's states folder
  bool saving = false;              // a state is being written
  std::vector<ReplayView> replays;  // newest first
  SDL_Texture *replay_picture = nullptr;  // the selected replay's last picture, or null
  bool casual = false;              // this credit is casual (a state loaded, slow motion, frame advance)
  bool replay = false;              // a replay is playing (the pause menu is the replay's)
  bool replay_exact = false;        // the replay played to its end matched the recording
  std::string replay_when;          // the replay playing, recorded when (as shown)
  float replay_progress = 0;        // 0..1 through it
  // A clip's marks in the replay playing (app_clips.cpp): the board frames of its start and its end, -1 where not set.
  int64_t clip_mark_in = -1, clip_mark_out = -1;
  // Play speed, for the marks over the game: slow motion, frame advance (stepping), fast-forward held; the keys
  // that do them, as shown.
  bool slow = false, stepping = false, fast = false;
  std::string step_key, fast_key;
  // The game data panel, for the card selected; the newer release offered; updates.
  GameDataView data;
  UpdateView update;
  bool updates_by_launcher = false;  // started by the launcher, which updates the program: no checks of its own
  bool update_checking = false;      // a check asked for now is under way
  // Each game's picture on the game select when it is not the one running (games() order; null: none kept), from
  // card_art.h.
  std::vector<SDL_Texture *> card_art;
  // Each game's set given at start that is not right (games() order), by its file's name, or empty.
  std::vector<std::string> refused_sets;
  RecordsView records;  // on the Records page
  const MuseumView *museum = nullptr;  // the museum's, kept by the program (null: none)
  // The rank's story (ui_rank.cpp): each credit of the story shown (null: none yet), or that it is being told (and how
  // far), or why it could not be; when its replay was recorded (empty: the credit just played); whether its moments
  // can be watched. In play: the quiet note at a game over that opens it, and its key as shown.
  std::shared_ptr<const std::vector<RankView>> rank_views;
  bool rank_reading = false;
  float rank_progress = 0;
  std::string rank_problem, rank_when;
  bool rank_watchable = false;
  bool rank_live = false;  // the credit just played, at its game over (not a replay's)
  bool rank_note = false;
  std::string rank_key;
  bool seeking = false;  // a replay runs on to a moment of it (the restart page says so)
  PracticeView practice;  // on the Practice page, the pause menu in practice, and the marks over practice
  // The replays page: the marks of the replay `replay_marks_for` (an index into `replays`), from its moments file or
  // the replay's seek; `replay_marks_known` false while it has not played to its end once (none are known then).
  std::vector<ReplayMark> replay_marks;
  bool replay_marks_known = false;
  int replay_marks_for = -1;
  ChallengeView challenge;  // the Challenges tab, the plate in a challenge, its end
  // The ghost: Settings > Game's row as shown ("Off", "My best run", the file's name); the line over play at the last
  // stage or boss (its title, ahead or behind, and the seconds since it was said: -1 for none); a replay's ghost being
  // made for the replays page.
  std::string ghost_value;
  std::string ghost_title, ghost_detail;
  int ghost_tone = 0;  // 1 ahead, -1 behind, 0 level or not known
  float ghost_age = -1;
  bool ghost_making = false;
  // The replay board: the Shared runs page, a run opened, a share (board_view.h). A replay playing came from it.
  BoardView board;
  bool replay_from_board = false;
};

// The title menu's rows, in 1080ths of the screen's height (type-descenders, in the self-test, draws at them): nine
// of them above the keys on a wide screen. Its band stands kTitleBandInset inside its row (other lists' 6): the chrome
// letters' whole depth, capitals to tails, on the band with 4 to spare above and below.
constexpr float kTitleRow = 72, kTitleBandInset = 2;

// On a screen smaller than 1920 x 1080 (a handheld's 1280 x 800), the least height of the menus' capitals, in pixels:
// the shipped face is set no smaller, and the game's own letters give way to it where their whole-number scale would
// set them smaller (Ui::draw).
constexpr float kLeastCap = 12;

class Ui {
 public:
  Ui(SDL_Renderer *r, Text &text, ArtTextures &art, Audio &audio, Settings &settings);
  Ui(const Ui &) = delete;
  Ui &operator=(const Ui &) = delete;
  ~Ui();

  // Loads the licence texts shown on About from `legal_dir` (THIRD_PARTY.md and LICENSE).
  void load_legal(const std::filesystem::path &legal_dir);
  bool legal_ok() const { return !legal_.empty(); }
  const std::string &legal_text() const { return legal_; }

  // The page stack. open() replaces it; push() goes deeper; back() pops (or does the page's own back).
  void open(Page p);
  void push(Page p);
  void back();
  // The menu of the game running, from its card: its title menu, or on a first start its guide (which ends there).
  void enter_game();
  Page page() const { return stack_.empty() ? Page::kTitle : stack_.back(); }
  size_t depth() const { return stack_.size(); }
  bool covers_game() const;  // the pause stack (the machine is frozen)

  void nav(Nav n, Device d);
  void mouse_move(float x, float y);
  void mouse_down(float x, float y, int button);
  void wheel(float dy);
  Device last_device() const { return device_; }
  // Whose keys the hints show, as if it had been used last (the self-test; the message screens' presses).
  void set_device(Device d) {
    device_ = d;
    if (d != Device::kMouse) keys_device_ = d;
  }
  // The hints speak of the pad's buttons: it was the last pressed of the pad and the keyboard (the mouse, a touch of the
  // screen, leaves them as they were).
  bool pad_in_use() const { return keys_device_ == Device::kPad; }
  // A pad is connected (at start, or plugged in): until a key is pressed, the hints are the pad's (a handheld's own
  // controls are a pad, there before anything is pressed).
  void pad_connected() {
    if (!key_pressed_) set_device(Device::kPad);
  }
  // A key pressed where `nav` does not see it (typed into a field, or in play and a replay): the hints are the
  // keyboard's from now on.
  void keyboard_used() {
    set_device(Device::kKeyboard);
    key_pressed_ = true;
  }
  // The first start found a handheld's screen and set the program for it (App::suit_small_screen): the guide's welcome
  // says what was set.
  void set_small_screen(bool on) { small_screen_ = on; }
  bool small_screen() const { return small_screen_; }
  // The centre of the last drawn mouse target of `kind` (2 a decrease chevron, 3 an increase chevron) for row
  // `index`: false when there is none. For the self-test's clicks.
  bool target(int kind, int index, float &x, float &y) const;
  // The same target's rectangle (kind 10: a screen on the page of screens).
  bool target_rect(int kind, int index, SDL_FRect &r) const;

  // Draws the page over the whole canvas at menu time `now` (seconds).
  void draw(const UiState &st, int width, int height, float now);
  // In play, over the screen beside the game: a replay playing and its progress, slow motion, frame advance,
  // fast-forward, and the casual mark, small.
  void draw_play_marks(const UiState &st, int width, int height, float now);
  // While a replay plays: its bar along the foot of the screen (ReplayBarView; nothing while `alpha` is 0).
  void draw_replay_bar(const ReplayBarView &v, int width, int height, float now);
  // Where the bar lies on a `width` x `height` screen, and where its track lay when last drawn (it takes the mouse
  // there and a little above and below).
  static SDL_FRect replay_bar_rect(int width, int height);
  SDL_FRect replay_bar_track() const { return bar_track_; }

  // The program reads these after each frame.
  std::deque<Action> actions;
  int action_index = -1;  // the slot or the replay the last save-state or replay action is for
  uint64_t action_frame = 0;  // kWatchReplay: the frame of the mark chosen to start at (0: its start)
  // The replays page: the mark the selected replay starts at (0: its start, else 1 + an index into its marks).
  int start_choice() const { return start_choice_; }
  bool settings_changed = false;
  // The save-state page's tab: saving (true) or loading.
  bool states_saving() const { return states_save_; }
  void set_states_saving(bool save);
  // A short note shown at the foot for a moment (a locked entry chosen).
  void toast(const std::string &s);
  const std::string &toast_text() const { return toast_; }  // the last toast's words (the self-test reads them)
  // Started by the launcher for `session` and `other`'s title menu reached: a note on the title menu, for its first
  // kSessionNoteFor seconds there, that only `session` counts in this session and `other` has a tile of its own.
  static constexpr float kSessionNoteFor = 10.0f;
  void session_note(const GameDesc *session, const GameDesc *other);
  // How much of the note the last draw showed (0 none, 1 whole), and where (for the self-test).
  float session_note_shown() const { return note_alpha_; }
  SDL_FRect session_note_rect() const { return note_rect_; }

  // The menu's clock before the input of a loop is handled (draw() sets it too), so what the input starts is timed
  // from now even when nothing has been drawn for a while.
  void set_time(float now) { now_ = now; }
  // Something on screen still moves at `now` (a page easing in, a note fading, a wait for a key, the art arriving):
  // the program draws again. When nothing does, it draws nothing and waits for input.
  bool animating(float now) const;
  // The page shows the live game (the Display page's preview, the first start's screen page).
  bool shows_game() const { return wants_screen_preview() || page() == Page::kOrientation; }

  // The game data panel asks before replacing the scores with MAME's: `body` says what is replaced and kept.
  void ask_import(const std::string &body);
  // Whether the panel is asking (0 no, 1 forget the set, 2 replace the scores).
  int asking() const { return ask_; }
  // A newer release found: the dialog over the menu now.
  void offer_update() { push(Page::kUpdate); }
  // The game moved to the screen chosen: a small panel over the page asks to keep it (Keep or Go back; Back and a
  // right click go back), counting down UiState::screen_ask_left. The program closes it.
  void ask_screen();
  void end_screen_ask() { screen_ask_ = false; }
  bool asking_screen() const { return screen_ask_; }
  int screen_ask_selection() const { return screen_ask_sel_; }  // 0 Keep, 1 Go back
  SDL_FRect screen_ask_rect() const { return screen_ask_rect_; }  // where the panel was drawn last
  // The Display page has its Screen row: more than one screen, or one remembered.
  bool screen_row() const;
  // The page of screens (Page::kScreenChoice): how many it drew last, and whether it is Settings' (else the guide's).
  int screens_drawn() const { return screens_drawn_; }
  bool screen_choice_in_settings() const;
  // The guide's screen page said last that the screen it is on stands upright and needs no turning.
  bool upright_note_drawn() const { return upright_note_; }
  // The Gadgets page has its Gadget screen row (last): more than one screen, or one remembered for them.
  bool gadget_screen_row() const;

  // The selection on a page (title, pause, settings rows, game cards, orientation), for the self-test and for
  // remembering where the player was.
  int selection(Page p) const;
  int entries(Page p) const { return count(p); }  // how many it has
  void set_selection(Page p, int i);
  int tab() const { return tab_; }
  void set_tab(int t);
  // The value shown for a settings row with this label on the current tab (for the self-test).
  std::string row_value(S label) const;
  // How many of the settings rows on the Gadgets tab are not dimmed as doing nothing (for the self-test).
  int rows_in_use() const;

  // The Display page shows the screen as the game would: the program makes the picture for it before each draw.
  // The Gadgets page shows it too, with the gadgets drawn over it.
  bool wants_screen_preview() const { return page() == Page::kSettings && (tab_ == 0 || tab_ == 5); }

  // Binding: after a binding's cell (or the Display page's screenshot row) is chosen the menu waits for a key or a
  // pad input (the program sends it here, by SDL's name, rather than as navigation). The Display page's row refuses
  // an input another action has; the Controls page takes it and shows the two as sharing it. Inputs kept for the
  // menus are refused with a note.
  bool capturing() const { return capture_; }
  // Whether the wait is the Display page's (strict): a pad's B then cancels rather than binds.
  bool capture_strict() const { return capture_strict_; }
  // The prompt drawn last while waiting stood clear of the row's name.
  bool capture_fits() const { return capture_fits_; }
  void capture_input(const std::string &name, bool pad);
  void cancel_capture();

  // The Controls page: its tab (0 player 1, 1 player 2, 2 system), and the binding and column (0 rate, 1 keys,
  // 2 pad) selected, for the self-test; -1 when the selected row is not a binding.
  int controls_tab() const { return ctl_tab_; }
  void set_controls_tab(int t);
  int controls_binding() const;
  int controls_column() const;

  // The museum (ui_museum.cpp): its room (0 the pictures, 1 the music) and the sound selected in the music's list. And
  // what its last draw showed, for the self-test: the picture (an index), its frame, its whole-number scale and where it
  // stood; how much of the interface over the pictures was shown (0 none, 1 all) and where the strip of the others was.
  int museum_room() const { return museum_room_; }
  void set_museum_room(int room);
  int museum_sound() const { return museum_sound_; }
  // The Collection: the museum's two rooms and the Records page as three tabs of one page, of the game whose menu it was
  // opened from or of another whose ROM set is remembered.
  const GameDesc *shelf_game() const { return shelf_ ? shelf_ : st_ ? st_->game : nullptr; }
  int collection_tab() const { return page() == Page::kRecords ? 2 : museum_room_; }
  void set_collection_tab(int t);
  // Settings: the rows used seldom, behind the page's last row.
  bool more() const { return more_; }
  void set_more(bool on);
  // The Replays page's list of what can be done with a replay besides watching it.
  bool replay_menu() const { return replay_menu_; }
  void set_museum_sound(int i) { museum_sound_ = i; }  // the self-test: a row selected, nothing played
  struct MuseumShown {
    int picture = -1, frame = -1, zoom = 0, zoom_max = 1;
    SDL_FRect rect{}, strip{};
    float chrome = 1;
  };
  const MuseumShown &museum_shown() const { return museum_shown_; }
  // Where the last draw put a target of the mouse's (its kind and index, as the page's draw gave them), for the
  // self-test's clicks: false when it was not drawn.
  bool hit_rect(int kind, int index, SDL_FRect &out) const;

  // The Practice page (ui_practice.cpp): what the player chose there, which the program reads for a start and keeps
  // for each game (`practice_changed` set when it changes); the page's tab (0 from a stage, 1 from your own run), its
  // row on the first tab and, on the second, whether the moments are open and which replay and moment are selected.
  const PracticeChoice &practice_choice() const { return practice_; }
  void set_practice_choice(const PracticeChoice &c);
  bool practice_changed = false;
  int practice_tab() const { return practice_.tab; }
  int practice_row() const { return practice_row_; }
  int practice_row_count() const;
  bool practice_moments_open() const { return practice_level_ == 1; }
  int practice_replay() const { return practice_replay_; }
  int practice_moment() const { return practice_moment_; }
  // Where the page stands on From your own run: the list of replays (level 0) or one's moments (1), the replay and
  // the moment selected (the program's: the replay and moment taken over last, as the page opens and as found).
  void set_practice_place(int level, int replay, int moment) {
    practice_level_ = level == 1 ? 1 : 0;
    practice_replay_ = std::max(0, replay);
    practice_moment_ = std::max(0, moment);
  }
  // The page's dialog, said once before the first practice start ever (Settings::practice_told), is up.
  bool practice_telling() const { return practice_ask_; }
  void show_practice_told(bool on) {  // the self-test's copy-fits: the dialog drawn without a start asked for
    practice_ask_ = on;
    practice_ask_sel_ = 0;
    practice_ask_t0_ = now_ - 1;
  }
  // The values a start from a stage would be made with now, as the page shows them (the usual ones until changed).
  PracticeSetup practice_setup() const;

  // Challenges (ui_challenge.cpp). The Practice page's third tab lists them (its selection: a challenge, or Open a
  // challenge file after them); the page that makes one holds the one being made (its start practice_setup()'s, its
  // game the one running), whose name and line are typed: typing() is 0, or 1 the name and 2 the line, and the program
  // starts and stops the system's text input as it changes, handing over what is typed.
  int challenge_selected() const { return challenge_sel_; }
  void set_challenge_selected(int i) { challenge_sel_ = std::max(0, i); }
  const Challenge &challenge_draft() const { return draft_; }
  void set_challenge_draft(const Challenge &c) { draft_ = c; }
  int challenge_make_row() const { return make_row_; }
  int challenge_make_rows() const;
  int typing() const { return typing_; }
  void type_text(const std::string &utf8);
  void type_key(SDL_Scancode sc);  // Backspace, Enter, Esc while typing
  // The page that makes a challenge, opened over the Practice page on the start it shows.
  void open_challenge_make();

  // The replay board (ui_board.cpp). The Shared runs page's tab (0 top scores, 1 newest, 2 enter a code) and its row;
  // the list a kBoardList asks for; the code typed, and the one a kBoardOpenRun opens; the run panel's entry. The
  // replays page's Share: the dialog's step, the name typed (Settings::share_name to begin with). typing() is 3 while
  // the name is typed and 4 while the code is; then the arrows, Page Up and Page Down stay the page's.
  int board_tab() const { return board_tab_; }
  // The tabs of the Replays page: 0 the player's own, 1 to 3 the shared runs' (set_board_tab, one less).
  void set_runs_tab(int t);
  void set_board_tab(int t);
  int board_list() const { return board_tab_ == 1 ? 1 : 0; }
  int board_row() const { return board_row_; }
  void set_board_row(int r) { board_row_ = std::max(0, r); }
  const std::string &board_typed_code() const { return board_code_; }
  void set_board_typed_code(const std::string &c) {
    board_code_ = c;
    code_caret_ = static_cast<int>(c.size());
  }
  const std::string &board_open_code() const { return board_open_; }
  int board_run_entry() const { return run_sel_; }
  enum class ShareStep { kTell, kName, kSending, kDone, kFailed, kShared, kAskRemove, kRemoving };
  ShareStep share_step() const { return share_step_; }
  const std::string &share_name() const { return share_name_; }
  void set_share_name(const std::string &n) {
    share_name_ = n;
    name_caret_ = static_cast<int>(n.size());
  }
  int share_entry() const { return share_sel_; }
  // The program's answer to kBoardPaste: the clipboard's text, put into the code (and the run opened when it is one).
  void type_paste(const std::string &text);
  // While a name or code is typed, the keyboard's arrows, Page Up and Page Down still move about the page.
  bool typing_keeps_arrows() const { return typing_ == 3 || typing_ == 4; }
  // A share's outcome came: the dialog for the replay `index` goes to the step it calls for.
  void share_answered(ShareStep step);

 private:
  struct Item;
  struct Hit {
    SDL_FRect r;
    int kind;  // 0 item, 1 tab, 2 decrease, 3 increase, 4 key cap
    int index;
  };
  std::vector<Item> items(Page p) const;
  std::vector<Item> items(Page p, bool more) const;  // `more`: the Settings page's rows behind its last one
  void activate(const Item &it);
  void adjust(const Item &it, int dir);
  int count(Page p) const;
  // The title entry a start opens on when `i` was the last: `i`, or Play for the entries that leave the menu.
  int remembered_title(int i) const;
  void move(int delta);
  void play(UiSound s, float pitch = 1.0f);

  // Drawing (each page in a file of its own, ui_title.cpp, ui_settings.cpp...; what they share in ui_draw.cpp).
  void draw_backdrop(float dim);
  void draw_backdrop_headed(float dim);  // the same, for a page whose heading has words at its right too
  void draw_title(const UiState &st);
  void draw_title_tall(const UiState &st);  // its upright layout
  void draw_session_note(const UiState &st);  // over the title menu (session_note)
  void draw_pause(const UiState &st);
  void draw_pause_tall(const UiState &st);
  // A replay's clip marks as the pause menu says them ("Clip from 1:23", "Clip 1:23 – 1:45"), or empty.
  std::string clip_marks_text(const UiState &st) const;
  void draw_settings(const UiState &st);
  void draw_about(const UiState &st);
  void draw_game_select(const UiState &st);
  bool guide_shows_set() const;  // the guide has its ROM set page
  void draw_first_run(const UiState &st);
  void draw_restarting(const UiState &st);
  // The page itself (draw() and the pages drawn under a dialog).
  void draw_page(const UiState &st);
  // The page under the one on top, still and dimmed, with no keys and no targets of its own.
  void draw_under(const UiState &st, float dim);
  // The game data panel and the dialogs (ui_game_data.cpp).
  void draw_game_data(const UiState &st);
  void draw_update(const UiState &st);
  // A dialog in the middle of the screen: a title on the band, words, and the entries of page `p` below them.
  // Returns its rectangle.
  SDL_FRect draw_dialog(const std::string &title, const std::vector<std::string> &body, Page p, float width);
  // The selected card's "Game data" button, and the key that opens it.
  void draw_card_button(const SDL_FRect &card, int index, float alpha);
  // The panel's entries (with no question asked).
  std::vector<Item> gd_rows() const;
  // Entries of page `p` in a box, `w` wide from x, the band under the selected one; `targets`: they take the mouse.
  void draw_box_rows(const std::vector<Item> &list, Page p, float x, float y, float w, float row_h, float a,
                     bool targets);
  // Save states and replays (ui_states.cpp, ui_replays.cpp).
  void states_nav(Nav n);
  void replays_nav(Nav n);
  void draw_states(const UiState &st);
  void draw_replays(const UiState &st);
  void draw_replay_end(const UiState &st);
  // The rank's story (ui_rank.cpp): the credit shown, its three moments (the selection), the chart, the causes.
 public:
  int rank_credit() const { return rank_credit_; }
  void set_rank_credit(int c) {  // a page of the rank's story shown afresh: its band where its selection is, unmoving
    rank_credit_ = c;
    sel_anim_.erase(Page::kRankStory);
    rank_armed_ = -1;
  }
  // Where the last draw put the chart's plot (for the self-test).
  SDL_FRect rank_plot() const { return rank_plot_; }
  // The page as it stands once its entrance is over (the self-test's pictures, which do not wait for it).
  void settle() { page_t0_ = now_ - 5.0f; }
 private:
  void rank_nav(Nav n);
  void draw_rank(const UiState &st);
  void draw_rank_chart(const RankView &v, const SDL_FRect &panel, float a);
  float draw_rank_causes(const RankView &v, float x, float y, float w, float h, float a);
  void draw_rank_moments(const RankView &v, float x, float y, float w, float row_h, float a);
  void draw_rank_panel(const std::string &title, const std::vector<std::string> &body, float progress);
  const RankView *rank_view() const;
  int rank_moments() const;  // the moments of the credit shown
  int rank_credit_ = -1;
  SDL_FRect rank_plot_{};
  // A live credit's moment chosen once (the time, or -1), and which: a second press within five seconds watches it.
  float rank_armed_ = -1;
  int rank_armed_sel_ = 0;
  bool rank_armed() const {
    return rank_armed_ >= 0 && now_ - rank_armed_ < 5.0f && rank_armed_sel_ == selection(Page::kRankStory);
  }
  // The Records page (records_page.cpp).
  void records_nav(Nav n);
  void draw_records(const UiState &st);
  float records_scroll_ = 0;  // the first achievement row shown, eased
  // The museum (ui_museum.cpp).
  void museum_nav(Nav n);
  void museum_mouse(int kind, int index, float x, const SDL_FRect &r);
  void draw_museum(const UiState &st);
  void draw_museum_pictures(const MuseumView &v);
  void draw_museum_music(const MuseumView &v);
  // The interface over the pictures: shown again by any input, then out of the way after a moment.
  void museum_wake() { museum_wake_t_ = now_; }
  float museum_chrome() const;
  // The sound list's rows: each sound, with a heading before the first of each kind (-1 - kind).
  std::vector<int> museum_rows(const MuseumView &v) const;
  void museum_select_sound(int i);
  int museum_room_ = 0, museum_sound_ = 0;
  int museum_zoom_ = 0;  // the scale chosen (0: as large as the room allows)
  int museum_turn_dir_ = 1;  // the way the pictures were turned last (the new one comes in from that side)
  // The tabs of the two rooms, compact, at the left from x with their middle at cy: they leave the room beside them to
  // the picture. Returns the x after them.
  float museum_tabs(float x, float cy, float alpha);
  std::vector<const GameDesc *> shelf_games() const;  // the games the Collection can show now
  void shelf_next();                                  // the next of them
  void draw_shelf(float alpha);                       // their names at the header's right, with the key
  const GameDesc *shelf_ = nullptr;                   // null: the game at hand
  bool more_ = false;
  bool replay_menu_ = false;
  int replay_menu_sel_ = 0;
  float replay_menu_t0_ = 0;
  void replay_menu_nav(Nav n);
  void replay_menu_do(int id);
  void draw_replay_menu();
  // Where a line about a list stands: at the right of the tabs, or under them where they leave no room; returns the
  // list's top.
  float beside_tabs(float width, float &x, float &cy) const;
  bool museum_hidden_ = false;  // the interface put away by its key
  bool museum_over_ = false;    // the picture shown is larger than its stage (the interface goes sooner)
  int museum_laid_w_ = 0;       // the width the strip and the list were last laid out at
  float museum_wake_t_ = 0, museum_scroll_ = 0, museum_strip_ = 0, museum_turned_t_ = -10;
  MuseumShown museum_shown_;
  // A picture of the game (upright 240 x 320) in a deep mat with a thin rule, `w` wide, its top-left at x, y.
  void draw_picture(SDL_Texture *tex, float x, float y, float w, float alpha, bool smooth);
  void draw_frozen_game(const UiState &st, float dim);
  // `label_w`: the room for an entry's words (the scale is fitted to it). `inset`: the band's inside its row, in pixels
  // (below 0: 6 of 1080).
  void draw_list(const std::vector<Item> &list, Page p, float x, float y, float row_h, float band_w, int k,
                 float px, bool emblem, float label_w, float inset = -1);
  void draw_rows(const std::vector<Item> &list, float x, float y, float w, float row_h);
  // The Enemy bullets row's picture (UiState::bullet_still), between `x0` and `x1`, its middle at `cy`; and where it
  // went last (for the self-test), empty when it was not drawn.
  void draw_bullet_still(float x0, float x1, float cy, float row_h, bool on, float alpha);
  void bullet_focus(const UiState &st, float &x, float &y) const;  // the close-up's middle, for that row
  SDL_FRect bullet_still_rect_{};

 public:
  SDL_FRect bullet_still_rect() const { return bullet_still_rect_; }

 private:
  // The Display page's right side: the screen as it will look, a part of it up close, and the selected row's note.
  // `h` > 0: an upright page's room, `w` x `h`: the screen as high as it allows, the close-up and the note beside it.
  void draw_display_preview(const UiState &st, float x, float y, float w, float h = 0);
  void draw_display_preview_tall(const UiState &st, float x, float y, float w, float h);
  // The Gadgets page's right side (gadgets_page.cpp): the screen with the gadgets as they will show, the selected
  // row's note, and whether they show (or why not). `label` and `note`: the selected row's.
  void draw_gadgets_preview(const UiState &st, float x, float y, float w, float h = 0);
  void draw_gadgets_side(const UiState &st, float x, float y, float w, S label, S note, float h = 0);
  // A Gadgets row that does nothing as things are (the gadgets are off, or the gadget it places is): dimmed.
  bool gadget_row_idle(int id) const;
  // Under the Game page's rows: the selected row's note.
  float draw_row_note(float x, float y, float w);  // returns the y under it
  // The Screen row's value: the screen chosen, its name shortened to fit `max_w` when it must (0: whole).
  std::string screen_value(float max_w) const;
  // The page of screens (ui_screen_map.cpp): the guide has it (two or more screens connected); the screen the window
  // is on (an index into UiState::screens, or -1); one chosen, the window moved there at once; the keys.
  bool guide_has_screens() const;
  int screen_here() const;
  void choose_screen(int index);
  void screen_choice_nav(Nav n);
  // The screens in `area`: drawn as they stand on the desk and, upright, a row for each under them. Each screen and
  // row is a mouse target (kind 10). Returns how many screens.
  int draw_screens(const UiState &st, const SDL_FRect &area, float alpha);
  // The desk alone, as large as `area` holds, at its top (`top`) or in its middle; `tags`: an upright screen's note
  // and where the game is, on the screens themselves. Returns the y under it.
  float draw_screen_map(const UiState &st, const SDL_FRect &area, float alpha, bool top, bool tags);
  // The rows: each screen's number, name, size and notes, the one the game is on on the band. Returns the y under them.
  float draw_screen_rows(const UiState &st, float x, float y, float w, float row_h, float alpha);
  void draw_screen_choice(const UiState &st);  // the page as Settings opens it (the guide's is in draw_first_run)
  // The guide's screen page: the number of the screen it is on when that one stands upright and the guide has the
  // page of screens, else 0.
  int upright_screen_number() const;
  int screens_drawn_ = 0;
  bool upright_note_ = false;
  // The Gadget screen row's value: "With the game", or the screen as the Screen row names it.
  std::string gadget_screen_value(float max_w) const;
  // A screen choice as a row shows it (`automatic`: the word for none), shortened to `max_w` (0: whole).
  std::string choice_value(const ScreenChoice &choice, S automatic, float max_w) const;
  // Where the gadgets go as things stand: beside the game on this screen, or as the dashboard on their own screen.
  GadgetPlan gadget_plan() const;
  // The question after a move to another screen (ask_screen), over the page.
  void draw_screen_ask(const UiState &st);
  void screen_ask_nav(Nav n);
  bool screen_ask_ = false;
  int screen_ask_sel_ = 0;
  float screen_ask_t0_ = 0;
  SDL_FRect screen_ask_rect_{};
  struct Slider {
    int value, lo, hi, step;
  };
  Slider slider(int id) const;
  void set_slider(int id, int value);
  bool toggle_on(int id) const;
  // The key hints along the foot; `left` and `gap` in 1080p pixels.
  // `max_w`: the room they have (0: the screen's); they are set smaller where they would not fit.
  void draw_keys(const std::vector<std::pair<std::string, std::string>> &keys, float left = 140, float gap = 46,
                 float max_w = 0);
  void draw_keys_tall(const std::vector<std::pair<std::string, std::string>> &keys, float left, float gap, float max_w);
  void draw_header(const std::string &title, float y);
  // The program's name over a page's title (at `y`, its base) and its gold rule, at `alpha` (draw_header, the
  // museum's own header).
  void draw_header_name(float y, float alpha);
  void draw_controls_table(float x, float y, float w, bool with_pad);
  // The Controls page (ui_controls.cpp).
  struct CtlRow;
  std::vector<CtlRow> ctl_rows() const;
  void ctl_nav(Nav n);
  void ctl_activate(const CtlRow &row, int col, bool alt);
  void ctl_rate(int bind, int dir);
  void draw_controls(const UiState &st);
  // A key or pad input drawn as a cap (a key's name in a frame, a face button in its colour, a d-pad or stick
  // drawn), its left edge at x and its middle at cy. Returns its width; draws nothing when `draw` is false.
  float input_cap(const std::string &name, bool pad, SDL_GamepadType type, float x, float cy, float a, bool lit,
                  bool clash, bool draw);
  // The tabs along a rule at `ty`, the one at `current` on the band, with the keys that change them; `kind` is the
  // tabs' hit kind.
  void draw_tabs(const std::vector<std::string> &names, int current, float ty, int kind);
  void draw_pad(float cx, float cy, float alpha);
  void draw_piece(const char *name, float cx, float top, int scale, float alpha, bool shadow, bool frame = false);
  float piece_scale(const char *name, float max_w, float max_h) const;
  // Lettering: in the game's own face `f` at the whole-number scale `k` (1080p; scaled with the screen) when that
  // face can set every character of `s`, else in the shipped face `w` at `px`. `type_mid` centres the line's whole
  // depth (the capitals' top to the foot of the tails below the line) on `cy`, `type_base` sits the capitals on the
  // baseline `base`. Both return the x after the text.
  bool game_face(const std::string &s, Face f) const;
  // The same at scale `k`, where its capitals stand as high as the least (least_cap_) at the least.
  bool game_face_at(const std::string &s, Face f, int k) const;
  // The face that sets `f` in the game shown: its large face for the gold numerals where it has none.
  Face face_for(Face f) const;
  int scale_of(int k) const;
  // That whole depth in pixels for face `f` at scale `k`, and the part of it below the baseline (0 where the face is
  // not there).
  float type_depth(Face f, int k) const;
  float type_descent(Face f, int k) const;
  // `row_h`, or deeper where a line of face `f` at scale `k` would come within 3 px of the row's edges (a small
  // window, where the scale rounds up against the row).
  float row_for(Face f, int k, float row_h) const;
  // The largest scale up to `k` at which every one of `all` is at most `max_w` wide in `f`.
  int fit_scale(const std::vector<std::string> &all, Face f, int k, float max_w) const;
  // `s` broken at spaces into lines no wider than `max_w` in the game's face at scale k (a word wider than that
  // stands alone); one line where the game's face cannot set it.
  std::vector<std::string> wrap_type(const std::string &s, Face f, int k, float max_w) const;
  float type_width(const std::string &s, Face f, int k, Weight w, float px) const;
  // How much larger the shipped face sets `px` than asked, on a small screen where the least size raises it (1: as
  // asked): what stands around such words makes room for them by it.
  float grown(float px, Weight w = Weight::kRegular) const { return std::max(1.0f, text_.shown_px(w, px) / px); }
  float type_mid(const std::string &s, float x, float cy, Face f, int k, Weight w, float px, SDL_FColor c);
  float type_base(const std::string &s, float x, float base, Face f, int k, Weight w, float px, SDL_FColor c);
  // Arrow keys, drawn: two chevrons, up and down or left and right. Returns the x after them.
  float draw_arrows(float x, float cy, bool vertical, SDL_FColor c);
  std::string cap(Nav n) const;  // the key cap for an action on the device in use
  float t() const { return now_ - page_t0_; }
  float s() const { return s_; }
  // The pages' left and right margin, in the screen's pixels: narrower on an upright screen.
  float edge() const { return std::round((tall_ ? 64.0f : 140.0f) * s_); }
  // Whether the Gadgets page speaks of above and below (the screen shown puts them there) rather than left and right.
  bool gadget_bands() const;
  S place_name(int place) const;  // a gadget's place (0 off, 1 left or above, 2 right or below)
  // On an upright screen the line after the tabs (draw_tabs) and the title list's top, for what stands near them.
  float tabs_bottom_ = 0, tabs_end_ = 0, title_list_y_ = 0;

  SDL_Renderer *r_;
  Text &text_;
  ArtTextures &art_;
  Audio &audio_;
  Settings &set_;
  std::vector<Page> stack_;
  std::map<Page, int> sel_;
  std::map<Page, float> sel_anim_;
  int tab_ = 1;
  float now_ = 0, last_now_ = 0, page_t0_ = 0, s_ = 1;
  float least_cap_ = 0;  // while drawing on a small screen, kLeastCap (else 0)
  int W_ = 1920, H_ = 1080;
  bool tall_ = false;  // the screen is taller than wide: the pages' upright layouts
  Device device_ = Device::kKeyboard;
  Device keys_device_ = Device::kKeyboard;
  bool small_screen_ = false;  // the last of the keyboard and the pad used (pad_in_use)
  bool key_pressed_ = false;                // a key has been pressed in this run
  std::vector<Hit> hits_;
  std::string toast_;
  float toast_t0_ = -10;
  const GameDesc *note_session_ = nullptr, *note_other_ = nullptr;
  float note_seen_ = 0;  // seconds the session note has been on the title menu
  float note_alpha_ = 0;
  SDL_FRect note_rect_{};
  float shake_t0_ = -10;
  std::string legal_;
  std::vector<std::pair<int, std::string>> legal_lines_;  // style (0 body, 1 heading, 2 bullet), text
  float legal_wrap_w_ = 0;
  std::string legal_lang_;
  float scroll_ = 0, scroll_anim_ = 0, scroll_max_ = 0;
  UiState last_state_{};                 // what the program said at the last draw, kept for the input that follows
  const UiState *st_ = nullptr;          // null until the first draw, then &last_state_
  SDL_Texture *blur_small_ = nullptr, *blur_mid_ = nullptr;  // the frozen game, softened
  bool capture_ = false, capture_fits_ = false, capture_strict_ = false;
  bool capture_add_ = false;  // the input waited for joins the cell's (Nav::kAdd) rather than replacing them
  float capture_t0_ = 0;
  int capture_bind_ = -1, capture_col_ = 0;  // the binding waited for, and its keys (0) or pad inputs (1)
  int ctl_tab_ = 0, ctl_col_ = 1;
  float ctl_scroll_ = 0;  // the first row shown, eased
  // Save states and replays: the tab, and an entry asked about once (save over it, delete it) that a second press
  // of the same key does.
  bool states_save_ = true;
  enum class Armed { kNone, kOverwrite, kDelete };
  Armed armed_ = Armed::kNone;
  int armed_index_ = -1;
  float armed_t0_ = 0;
  float replay_scroll_ = 0;  // the first replay row shown, eased
  // The replays page's start: the mark chosen (start_choice) and the replay it was chosen for.
  int start_choice_ = 0, start_for_ = -1;
  int start_shown_for_ = -1;  // the replay whose marks to start at were last drawn (none chosen unless they are seen)
  void start_step(int dir);  // the start chosen moves a mark on or back
  SDL_FRect bar_track_{};    // the replay bar's track, as last drawn
  // The game data panel: the question it is asking (0 none, 1 forget the set, 2 replace the scores) and the words
  // of the second; drawing a page under a dialog (no keys along the foot).
  int ask_ = 0, ask_sel_ = 0;  // and the panel's entry selected before it asked
  float ask_t0_ = 0;
  std::string ask_body_;
  bool under_ = false;
  float states_ax_ = -1, states_ay_ = 0;  // the selected slot's frame, gliding: column and row
  // The Practice page (ui_practice.cpp).
  struct PracticeRow;
  std::vector<PracticeRow> practice_rows() const;
  void practice_nav(Nav n);
  void practice_adjust(int row_id, int dir);
  // The usual values of the entry chosen, while the player has not changed them (PracticeChoice::set).
  void practice_follow_usual();
  void practice_start();  // Start chosen: said once (practice_ask_), then asked of the program
  void ask_practice_told();  // the dialog said once, over the Practice page or a replay's pause (Take over here)
  void practice_ask_nav(Nav n);
  void draw_practice(const UiState &st);
  void draw_practice_stage(const UiState &st, float top);
  void draw_practice_run(const UiState &st, float top);
  void draw_practice_told(const UiState &st);
  void draw_practice_preparing(const UiState &st);
  // The rank's gauge in `g`: `raw` as the game holds it, the marks of the offer, and the line that says what it means.
  void draw_rank_gauge(const PracticeView &v, const SDL_FRect &g, uint32_t raw, const RankOffer &offer, float a);
  // Challenges (ui_challenge.cpp): the tab, the page that makes one, the end of a try.
  struct MakeRow;
  std::vector<MakeRow> make_rows() const;
  void challenges_nav(Nav n);
  void make_nav(Nav n);
  bool make_wheel(Nav n);  // the pad's letter wheel on the name or line typed: true when it took `n`
  void make_adjust(int id, int dir);
  void draw_practice_challenges(const UiState &st, float top);
  // What a challenge asks, in `area`: its name and line, the place's picture, the start, the rules, how it stands.
  void draw_challenge_card(const UiState &st, const ChallengeEntryView &e, const SDL_FRect &area, float a);
  void draw_challenge_make(const UiState &st);
  void draw_challenge_end(const UiState &st);
  int challenge_sel_ = 0;
  float challenge_scroll_ = 0;
  Challenge draft_;
  int make_row_ = 0;
  int typing_ = 0;
  int make_caret_ = 0;  // the character the pad's wheel turns, in the name or line typed (code points)
  std::string typing_before_;
  float typing_t0_ = 0;
  bool name_auto_ = true;  // the name is the one made from the place and rules (it follows them until typed)
  PracticeChoice practice_;
  int practice_row_ = 0, practice_level_ = 0, practice_replay_ = 0, practice_moment_ = 0;
  float practice_moment_scroll_ = 0, practice_replay_scroll_ = 0;
  bool practice_ask_ = false;
  int practice_ask_sel_ = 0;
  float practice_ask_t0_ = 0;
  // The replay board (ui_board.cpp).
  void board_nav(Nav n);
  void board_run_nav(Nav n);
  void share_nav(Nav n);
  void board_mouse_move(const Hit &h);
  void board_mouse_down(const Hit &h);
  void draw_board(const UiState &st);
  void draw_board_list(const UiState &st, float top);
  void draw_board_code(const UiState &st, float top);
  void draw_board_run(const UiState &st);
  void draw_share(const UiState &st);
  // A quiet line in `r`: what a request came to (asking, failed, switched off, nothing there) and what can be done.
  void draw_board_line(const BoardAsk &a, const std::string &empty, const SDL_FRect &r, float alpha);
  // A field typed by keys or by the pad: its text in cells (`cells` > 0, the code) or plain, the caret, and the pad's
  // letter wheel at the caret.
  void draw_field(const std::string &text, int caret, int cells, const SDL_FRect &r, bool typing_here, float alpha);
  void open_share(int index);
  void board_open_typed();  // the code typed opened, when it is a code
  void share_send();        // the name typed sent, when it is a name
  std::vector<std::pair<int, S>> run_entries() const;    // the run panel's: an id and its words
  std::vector<std::pair<int, S>> share_entries() const;  // the share dialog's, for its step
  void share_activate(int id);
  void board_run_activate(int id);
  void board_type_text(const std::string &utf8);  // typing() 3 or 4: the name or the code
  void board_type_key(SDL_Scancode sc);
  float board_shake_t0_ = -10;  // a letter the field would not take
  int board_tab_ = 0, board_row_ = 0;
  float board_scroll_ = 0;
  std::string board_code_, board_open_;
  int code_caret_ = 0;
  int run_sel_ = 0;
  ShareStep share_step_ = ShareStep::kTell;
  int share_index_ = -1, share_sel_ = 0;
  std::string share_name_;
  int name_caret_ = 0;
  float share_t0_ = 0;
};

}  // namespace rg
