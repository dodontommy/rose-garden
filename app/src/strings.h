// The program's words (docs/spec/app.md, "Menus"). They live in language files beside the program, lang/<code>.toml
// (plain UTF-8, `key = "text"`, one key a string); a key a language lacks is shown in English. Adding a language is
// adding a file: System > Language lists every file found, and Auto follows the system's own language.
#pragma once
#include <filesystem>
#include <initializer_list>
#include <string>
#include <vector>

namespace rg {

// Every string the program shows, by name. A name's key in the files is the name in snake case (PlayNote:
// play_note).
#define RG_STRINGS(X) \
  X(Select) X(Back) X(Next) X(Skip) X(Change) X(Tabs) X(Quit) X(On) X(Off) X(Later) X(LaterNote) X(Locked) \
  X(Confirm) X(Scroll) X(LanguageKey) X(Play) X(PlayNote) X(Practice) X(PracticeNote) X(Replays) X(ReplaysNote) \
  X(Settings) X(SettingsNote) X(Controls) X(ControlsNote) X(Records) X(RecordsNote) X(QuitNote) X(GamesKey) X(GamesNote) \
  X(BootingNote) X(ReadyNote) X(ArtMaking) X(Paused) X(Resume) X(ResumeNote) X(SaveState) X(SaveStateNote) \
  X(LoadState) X(LoadStateNote) X(RestartCredit) X(RestartCreditNote) X(QuitToMenu) X(QuitToMenuNote) X(Restarting) \
  X(RestartingNote) X(Frozen) X(TabDisplay) X(TabSound) X(TabControls) X(TabGame) X(TabSystem) X(Orientation) \
  X(OrientationNote) X(Rot0) X(Rot90) X(Rot180) X(Rot270) X(Fullscreen) X(FullscreenNote) X(Scaling) X(ScalingNote) \
  X(Smoothing) X(SmoothingNote) X(Scanlines) X(ScanlinesNote) X(Brightness) X(BrightnessNote) X(Vsync) X(VsyncNote) \
  X(SidePanels) X(SidePanelsNote) X(ScaleFit) X(ScaleInteger) X(ScaleStretch) X(FilterOff) X(FilterScanlines) \
  X(FilterCrt) X(FilterStrength) X(FilterStrengthNote) X(WindowMode) X(WindowModeNote) X(Windowed) X(Borderless) \
  X(Exclusive) X(PanelsOff) X(PanelsPlain) X(PanelsArt) X(ScreenshotKey) X(ScreenshotKeyNote) X(PressKey) \
  X(KeyTaken) X(KeyNone) X(PreviewScreen) X(PreviewDetail) X(ShotSaved) X(ShotFailed) X(ActScreenshot) \
  X(MasterVolume) X(MasterVolumeNote) X(GameVolume) X(GameVolumeNote) X(Latency) X(LatencyNote) X(UiSounds) X(UiSoundsNote) X(Ms) X(Rebind) \
  X(RebindNote) X(RapidFire) X(RapidFireNote) X(FreePlay) X(FreePlayNote) X(BindingsTitle) X(CtlPlayer1) \
  X(CtlPlayer2) X(CtlSystem) X(ActUp) X(ActDown) X(ActLeft) X(ActRight) X(ActRapidShot) X(ActRapidBomb) \
  X(ActRapidC) X(ActRapidD) X(ActPause) X(ActFastForward) X(NoteMove) X(NoteShot) X(NoteBomb) X(NoteC) X(NoteD) \
  X(NoteStart) X(NoteCoin) X(NoteService) X(NoteTest) X(NotePause) X(NoteFastForward) X(SwapPads) X(SwapPadsNote) \
  X(SwapPadsNone) X(ResetPage) X(ResetPageNote) X(ResetAll) X(ResetAllNote) X(ControlsReset) X(Bind) X(Clear) \
  X(AddInput) X(Faster) X(Slower) X(Column) X(PerSecond) X(Rate) X(ConflictTitle) X(ConflictNote) X(KeyReserved) \
  X(PadsTitle) X(PadNotConnected) X(PadWaiting) X(AnyPad) X(PadJoined) X(PadExtra) X(PadLost) X(PadLostPaused) \
  X(CancelCapture) X(PlayerN) X(PadsSwapped) X(Waiting) X(CaptureFor) X(OperatorMenu) X(OperatorMenuNote) \
  X(OperatorUnavailable) X(ResetScores) X(ResetScoresNote) X(Language) X(LanguageNote) X(DataFolder) \
  X(DataFolderNote) X(GuideAgain) X(GuideAgainNote) X(About) X(AboutNote) X(AboutTitle) X(AboutLead) X(AboutBuild) \
  X(AboutNoData) X(AboutLicences) X(AboutMissing) X(ChooseGame) X(CardReady) X(CardLater) X(CardNoSet) X(CardNote) \
  X(CardLaterNote) X(StepWelcome) X(StepRomSet) X(StepScreen) X(StepControls) X(WelcomeTitle) X(WelcomeLead) \
  X(WelcomeBody) X(WelcomeNoArt) X(RomCheckTitle) X(RomCheckLead) X(RomCheckOk) X(RomCheckRevision) X(ScreenTitle) \
  X(ScreenLead) X(ScreenRot0) X(ScreenRot90) X(ScreenRot180) X(ScreenRot270) X(Preview) X(ControlsTitle) \
  X(ControlsLead) X(PadConnected) X(NoPad) X(Keyboard) X(Gamepad) X(Finish) X(ActShot) X(ActBomb) X(ActC) X(ActD) \
  X(ActStart) X(ActCoin) X(ActMenu) X(ActMove) X(ActService) X(ActTest) X(ActFullscreen) X(NoSetTitle) X(NoSetLead) \
  X(NoSetHow) X(WaitingForSet) X(BadSetTitle) X(BadSetLead) X(DropToRetry) X(ReadingTitle) X(ReadingLead) \
  X(ActSlowMotion) X(ActFrameAdvance) X(NoteSlowMotion) X(NoteFrameAdvance) X(BadgeCasual) X(BadgeSlow) \
  X(BadgeStep) X(BadgeStepHint) X(BadgeReplay) X(BadgeFast) X(BadgeFastHint) X(SlotN) X(SlotEmpty) X(SlotEmptyLoad) \
  X(SlotSaveHere) X(SlotOverwrite) X(SlotSaved) X(SlotLoaded) X(SlotReadFailed) X(SlotWriteFailed) \
  X(SlotDeleteConfirm) X(SlotDeleted) X(SavedOn) X(StatesCasual) X(Delete) X(SaveKey) X(LoadKey) X(NoSlots) \
  X(Saving) X(StatesTitle) X(ReplaysEmptyTitle) X(ReplaysEmptyBody) X(ReplayLength) X(ReplayRecorded) \
  X(ReplayCasualNote) X(ReplayPlainNote) X(Watch) X(ReplayReadFailed) X(ReplayDeleted) X(ReplayEndTitle) \
  X(ReplayExact) X(ReplayDiffers) X(WatchAgain) X(WatchAgainNote) X(BackToReplays) X(BackToReplaysNote) \
  X(StopReplay) X(StopReplayNote) X(RestartReplay) X(RestartReplayNote) X(ReplayCount) X(ReplayStage) \
  X(ReplayScore) X(ReplayFrames) \
  X(CardSetKept) X(CardSetKeptNote) X(CardSetBad) X(GdSetGivenBad) \
  X(LanguageAuto) X(PadDpad) X(PadLStick) X(Player2Line) X(HudStage) X(HudScore) X(HudTop) X(Months) X(DateFormat) \
  X(PadDpadUp) X(PadDpadDown) X(PadDpadLeft) X(PadDpadRight) X(PadLsLeft) X(PadLsRight) X(PadLsUp) X(PadLsDown) \
  X(PadRsLeft) X(PadRsRight) X(PadRsUp) X(PadRsDown) X(PadShare) X(PadTouchpad) \
  X(RomNotFound) X(RomNotZip) X(RomMissing) X(RomMissingOther) X(RomWrongSize) X(RomOtherGame) X(RomBadCrc) \
  X(RomZipDamaged) X(RomUnpackFailed) X(RomOpenFailed) X(RomReadFailed) X(RomLaterGame) X(RomSetOtherGame) \
  X(RomSeveralZips) X(RomInnerUnreadable) X(CheckInner) X(CheckSeveralZips) X(CheckInnerUnreadable) X(BadSetSeveralLead) \
  X(RomSeveralZipsFolder) X(BadSetSeveralFolderLead) \
  X(GdSetOtherGame) \
  X(StateNotState) X(StateOtherVersion) X(StateDamaged) X(StateCutShort) X(StateEmpty) X(ReplayUnreadable) \
  X(GameDataKey) X(GdTitle) X(GdLocation) X(GdSize) X(GdNoSet) X(GdNoSetLead) X(GdCheck) \
  X(GdCheckNote) X(GdChecking) X(GdCheckOk) X(GdCheckBad) X(GdFileOk) X(GdNotChecked) X(GdChange) X(GdChangeNote) \
  X(GdChoose) X(GdOpenFolder) X(GdOpenFolderNote) X(GdImport) X(GdImportNote) X(GdExport) X(GdExportNote) \
  X(GdForget) X(GdForgetNote) X(GdForgetAsk) X(GdForgetAskBody) X(GdForgetYes) X(Cancel) X(GdForgotten) \
  X(GdImportAsk) X(GdImportAskBody) X(GdImportYes) X(GdImported) X(GdImportWrongSize) X(GdImportNoFile) \
  X(GdImportUnreadable) X(GdExported) X(GdExportFailed) X(GdNoScores) X(GdSetChanged) X(GdSetRejected) X(GdZipKey) \
  X(GdFolderKey) X(GdPicking) X(GdInUse) X(GdLaterGame) X(GdMegabytes) X(GdScores) X(GdScoresNone) X(GdScoresKept) \
  X(GdImportedNew) X(GdNoSetFile) \
  X(CheckUpdates) X(CheckUpdatesNote) X(CheckNow) X(CheckNowNote) X(UpdatesByLauncher) X(UpdateChecking) \
  X(UpdateNone) X(UpdateFailed) X(UpdateTitle) X(UpdateBody) X(UpdateFile) X(UpdateOpen) X(UpdateOpenNote) X(UpdateLater) \
  X(UpdateLaterNote) X(UpdateSkip) X(UpdateSkipNote) X(UpdateSkipped) X(AboutVersion) \
  X(AboutCpuRecompiler) X(AboutCpuInterpreter) X(AboutCpuNoMemory) \
  X(IoCannotWrite) X(IoCannotReplace) X(IoCannotMakeFolder) X(IoCannotRead) X(EepromUnreadable) \
  X(ReplayInputIncomplete) X(ReplayInputAtZero) X(ReplayLineNotPair) X(ReplayLineBadValue) \
  X(ReplayHeadIncomplete) X(ReplayInputPastEnd) X(StateNoPicture) X(StateNotCompressed) X(PickFilterZip) \
  X(PickFilterAll) X(PickFilterNvram) \
  X(TabGadgets) X(GadgetLayout) X(GadgetLayoutNote) X(GadgetCompact) X(GadgetFull) X(GadgetSpeed) \
  X(GadgetSpeedNote) X(GadgetSpeedSide) X(GadgetInputs) X(GadgetInputsNote) X(GadgetInputsSide) X(GadgetSideNote) \
  X(SideLeft) X(SideRight) X(GadgetsShown) X(GadgetsCompactOnly) X(GadgetsOffLayout) X(GadgetsOffRotated) \
  X(GadgetsOffNoRoom) X(GadgetsOffNone) X(CpuTiming) X(CpuTimingNote) X(CpuTimingNext) \
  X(GadgetRank) X(GadgetRankNote) X(GadgetMedal) X(GadgetMedalNote) X(GadgetItems) X(GadgetItemsNote) \
  X(GadgetBombs) X(GadgetBombsNote) X(GadgetsCrowded) X(GadgetPower) X(GadgetPowerNote) \
  X(GadgetShield) X(GadgetShieldNote) X(GadgetLives) X(GadgetLivesNote) \
  X(GadgetBoss) X(GadgetBossNote) X(GadgetPace) X(GadgetPaceNote) \
  X(RecordsEarnedCount) X(RecordsPoints) X(RecordsBest) X(RecordsNoList) X(RecordsNotEarned) X(RecordsEarnedOn) \
  X(RecordsOffline) X(RecordsBonus) X(RecordsAchievements) X(RecordsNoScore) \
  X(SessionOnlyFor) X(SessionOtherTile) X(SessionNone) \
  X(CheckHead) X(CheckGame) X(CheckMameSet) X(CheckSocket) X(CheckFile) X(CheckBytes) X(MarkOk) X(MarkMissing) \
  X(MarkBad) X(MarkReading) X(MarkNoSet) X(MarkUnread) X(CheckNotFound) X(CheckNotZip) X(CheckMissingOther) \
  X(CheckWrongSize) X(CheckOtherGame) X(CheckBadCrc) X(CheckZipDamaged) X(CheckUnpackFailed) X(CheckOpenFailed) \
  X(CheckReadFailed) X(CheckLaterGame) X(CheckSetOtherGame) X(CheckMore) \
  X(HoldStart) X(HoldStartNote) \
  X(WindowModeNoteMac) X(UpdateFileMac) \
  X(ScreenPick) X(ScreenPickNote) X(ScreenAuto) X(ScreenLabel) X(ScreenMissing) X(ScreenUnnamed) \
  X(ScreenKeepTitle) X(ScreenKeepBody) X(ScreenKeep) X(ScreenRevert) X(ScreenGone) X(ScreenGonePaused) X(ScreenBack) \
  X(SideAbove) X(SideBelow) X(GadgetSpeedPlace) X(GadgetInputsPlace) X(GadgetPlaceNote) X(GadgetLayoutNoteTall) \
  X(GadgetsOffNoRoomTall) X(GadgetsCrowdedTall) X(SidePanelsNoteTall)

enum class S {
#define RG_ENUM(name) k##name,
  RG_STRINGS(RG_ENUM)
#undef RG_ENUM
  kCount
};

// A language found: its file's name (the code: "en", "ja") and how it calls itself (its language_name).
struct LanguageInfo {
  std::string code, name;
  size_t keys = 0;  // strings it has
};

// Reads every <code>.toml in `dirs` (a later folder's file replaces an earlier one's of the same code). English must
// be among them. Returns what went wrong, for the log ("" when nothing did); a line that cannot be read is skipped.
std::string load_languages(const std::vector<std::filesystem::path> &dirs);
// English first, then the rest by code.
const std::vector<LanguageInfo> &languages();

// "auto" (the system's language, if there is a file for it, else English) or a code. A code with no file: English.
void set_language(const std::string &choice);
// The language in use, resolved: "en", "ja", ...
const std::string &language();
bool japanese();
// The code Auto stands for now.
std::string system_language();
// Auto stands for `code` whatever the system says (the self-test, which must repeat on any computer); "" undoes it.
void fix_system_language(const std::string &code);
// The language after the one in use, round the list (for the Tab key of the screens before the menus).
std::string next_language();
// How a language calls itself, or its code.
std::string language_name(const std::string &code);

// The string in the language in use, else in English, else its key (so a missing file shows the key, not nothing).
const char *tr(S id);
// `id`, or on a Mac `mac`: the string with a Mac's words where they differ (its keys, "this Mac" for "this PC").
constexpr S on_this_system(S id, [[maybe_unused]] S mac) {
#ifdef __APPLE__
  return mac;
#else
  return id;
#endif
}
// The same in English, for the log.
const char *tr_en(S id);
// The key of a string in the files: "play_note".
const std::string &key_of(S id);
// The text a language's own file gives a key, or null when it lacks it (for the self-test).
const char *tr_from(const std::string &code, S id);

// `pattern` with each {1}, {2}... replaced by the argument of that number (and %s by the next one in order).
std::string format(const char *pattern, std::initializer_list<std::string> args);

}  // namespace rg
