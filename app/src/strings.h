// The program's words in English and Japanese (docs/spec/app.md, "Menus"). One table, one language at a time.
#pragma once

namespace rg {

enum class Lang { kEn, kJa };

void set_language(Lang l);
Lang language();

enum class S {
  // Common keys and words
  kSelect, kBack, kNext, kSkip, kChange, kTabs, kQuit, kOn, kOff, kLater, kLaterNote, kLocked, kConfirm, kScroll,
  kLanguageKey,
  // Title menu
  kPlay, kPlayNote, kPractice, kPracticeNote, kReplays, kReplaysNote, kSettings, kSettingsNote, kControls,
  kControlsNote, kRecords, kRecordsNote, kQuitNote, kGamesKey, kBootingNote, kReadyNote, kArtMaking,
  // Pause menu
  kPaused, kResume, kResumeNote, kSaveState, kSaveStateNote, kLoadState, kLoadStateNote, kRestartCredit,
  kRestartCreditNote, kQuitToMenu, kQuitToMenuNote, kRestarting, kRestartingNote, kFrozen,
  // Settings tabs
  kTabDisplay, kTabSound, kTabControls, kTabGame, kTabSystem,
  // Display
  kOrientation, kOrientationNote, kRot0, kRot90, kRot180, kRot270, kFullscreen, kFullscreenNote, kScaling,
  kScalingNote, kSmoothing, kSmoothingNote, kScanlines, kScanlinesNote, kBrightness, kBrightnessNote, kVsync,
  kVsyncNote, kSidePanels, kSidePanelsNote, kScaleFit, kScaleInteger, kScaleStretch, kFilterOff, kFilterScanlines,
  kFilterCrt, kFilterStrength, kFilterStrengthNote, kWindowMode, kWindowModeNote, kWindowed, kBorderless,
  kExclusive, kPanelsOff, kPanelsPlain, kPanelsArt, kScreenshotKey, kScreenshotKeyNote, kPressKey, kKeyTaken,
  kKeyNone, kPreviewScreen, kPreviewDetail, kShotSaved, kShotFailed, kActScreenshot,
  // Sound
  kMasterVolume, kMasterVolumeNote, kLatency, kLatencyNote, kUiSounds, kUiSoundsNote, kMs,
  // Controls
  kRebind, kRebindNote, kRapidFire, kRapidFireNote, kFreePlay, kFreePlayNote, kBindingsTitle, kCtlPlayer1,
  kCtlPlayer2, kCtlSystem, kActUp, kActDown, kActLeft, kActRight, kActRapidShot, kActRapidBomb, kActRapidC,
  kActRapidD, kActPause, kActFastForward, kNoteMove, kNoteShot, kNoteBomb, kNoteC, kNoteD, kNoteStart, kNoteCoin,
  kNoteService, kNoteTest, kNotePause, kNoteFastForward, kSwapPads, kSwapPadsNote, kSwapPadsNone, kResetPage,
  kResetPageNote, kResetAll, kResetAllNote, kControlsReset, kBind, kClear, kAddInput, kFaster, kSlower, kColumn, kPerSecond,
  kRate, kConflictTitle, kConflictNote, kKeyReserved, kPadsTitle, kPadNotConnected, kPadWaiting, kAnyPad, kPadJoined,
  kPadExtra, kPadLost, kPadLostPaused, kCancelCapture, kPlayerN, kPadsSwapped, kWaiting,
  kCaptureFor,
  // Game
  kOperatorMenu, kOperatorMenuNote, kOperatorUnavailable, kResetScores, kResetScoresNote,
  // System
  kLanguage, kLanguageNote, kDataFolder, kDataFolderNote, kGuideAgain, kGuideAgainNote, kAbout, kAboutNote,
  // About
  kAboutTitle, kAboutLead, kAboutBuild, kAboutNoData, kAboutLicences, kAboutMissing,
  // Game select
  kChooseGame, kCardReady, kCardLater, kCardNoSet, kCardNote, kCardLaterNote,
  // First run
  kStepWelcome, kStepRomSet, kStepScreen, kStepControls, kWelcomeTitle, kWelcomeLead, kWelcomeBody, kWelcomeNoArt,
  kRomCheckTitle, kRomCheckLead, kRomCheckOk, kRomCheckRevision, kScreenTitle, kScreenLead, kScreenRot0,
  kScreenRot90, kScreenRot180, kScreenRot270, kPreview, kControlsTitle, kControlsLead, kPadConnected, kNoPad,
  kKeyboard, kGamepad, kFinish, kActShot, kActBomb, kActC, kActD, kActStart, kActCoin, kActMenu, kActMove,
  kActService, kActTest, kActFullscreen,
  // Messages before the game
  kNoSetTitle, kNoSetLead, kNoSetHow, kWaitingForSet, kBadSetTitle, kBadSetLead, kDropToRetry, kReadingTitle,
  kReadingLead,
  // Play speed
  kActSlowMotion, kActFrameAdvance, kNoteSlowMotion, kNoteFrameAdvance, kBadgeCasual, kBadgeSlow, kBadgeStep,
  kBadgeStepHint, kBadgeReplay, kBadgeFast, kBadgeFastHint,
  // Save states
  kSlotN, kSlotEmpty, kSlotEmptyLoad, kSlotSaveHere, kSlotOverwrite, kSlotSaved, kSlotLoaded, kSlotReadFailed,
  kSlotWriteFailed, kSlotDeleteConfirm, kSlotDeleted, kSavedOn, kStatesCasual, kDelete, kSaveKey, kLoadKey,
  kNoSlots, kSaving, kStatesTitle,
  // Replays
  kReplaysEmptyTitle, kReplaysEmptyBody, kReplayLength, kReplayRecorded, kReplayCasualNote, kReplayPlainNote,
  kWatch, kReplayReadFailed, kReplayDeleted, kReplayEndTitle, kReplayExact, kReplayDiffers, kWatchAgain,
  kWatchAgainNote, kBackToReplays, kBackToReplaysNote, kStopReplay, kStopReplayNote, kRestartReplay,
  kRestartReplayNote, kReplayCount, kReplayStage, kReplayScore, kReplayFrames,
  kCount
};

const char *tr(S id);

}  // namespace rg
