#include "strings.h"

#include <array>
#include <utility>

namespace rg {
namespace {

Lang g_lang = Lang::kEn;

struct Pair {
  S id;
  const char *en, *ja;
};

// Every entry, in S's order (checked when it is compiled).
constexpr Pair kTable[] = {
    {S::kSelect, "Select", "決定"},
    {S::kBack, "Back", "戻る"},
    {S::kNext, "Next", "次へ"},
    {S::kSkip, "Skip", "スキップ"},
    {S::kChange, "Change", "変更"},
    {S::kTabs, "Pages", "ページ"},
    {S::kQuit, "Quit", "終了"},
    {S::kOn, "On", "オン"},
    {S::kOff, "Off", "オフ"},
    {S::kLater, "Later", "今後"},
    {S::kLaterNote, "Comes in a later update.", "今後のアップデートで追加されます。"},
    {S::kLocked, "Not yet available", "まだ使えません"},
    {S::kConfirm, "Confirm", "確認"},
    {S::kScroll, "Scroll", "スクロール"},
    {S::kLanguageKey, "日本語", "English"},

    {S::kPlay, "Play", "プレイ"},
    {S::kPlayNote, "The arcade game, exactly as the board runs it.", "アーケード基板そのままのゲームを遊びます。"},
    {S::kPractice, "Practice", "練習"},
    {S::kPracticeNote, "Stage select, rank display and hitboxes. Comes in a later update.",
     "ステージ選択・ランク表示・当たり判定表示。今後のアップデートで追加されます。"},
    {S::kReplays, "Replays", "リプレイ"},
    {S::kReplaysNote, "Every credit, recorded and played back exactly. Comes in a later update.",
     "すべてのクレジットを記録し、正確に再生します。今後のアップデートで追加されます。"},
    {S::kSettings, "Settings", "設定"},
    {S::kSettingsNote, "Display, sound, controls, the game's own settings, and the system.",
     "画面・サウンド・操作・ゲーム設定・システム。"},
    {S::kControls, "Controls", "操作"},
    {S::kControlsNote, "The buttons on the keyboard and on your pad.", "キーボードとパッドのボタン配置。"},
    {S::kRecords, "Records", "記録"},
    {S::kRecordsNote, "Achievements and leaderboards. Comes in a later update.",
     "実績とランキング。今後のアップデートで追加されます。"},
    {S::kQuitNote, "Close Rose Garden. Scores are saved.", "Rose Garden を終了します。スコアは保存されます。"},
    {S::kGamesKey, "Games", "ゲーム一覧"},
    {S::kBootingNote, "The board is starting up", "基板を起動しています"},
    {S::kReadyNote, "The board is running", "基板は稼働中です"},
    {S::kArtMaking, "Taking the art from your ROM set", "ROM セットからアートを読み込んでいます"},

    {S::kPaused, "Paused", "ポーズ"},
    {S::kResume, "Resume", "再開"},
    {S::kResumeNote, "Back to the game, where it stopped.", "止めたところからゲームに戻ります。"},
    {S::kSaveState, "Save state", "ステートセーブ"},
    {S::kSaveStateNote, "Ten slots with a picture and the time. Comes in a later update.",
     "画像と日時つきの 10 スロット。今後のアップデートで追加されます。"},
    {S::kLoadState, "Load state", "ステートロード"},
    {S::kLoadStateNote, "Comes in a later update, with save states.",
     "ステートセーブとともに、今後のアップデートで追加されます。"},
    {S::kRestartCredit, "Restart credit", "最初からやり直す"},
    {S::kRestartCreditNote, "Restart the board and begin a new credit. Scores so far are saved.",
     "基板を再起動して新しいクレジットを始めます。ここまでのスコアは保存されます。"},
    {S::kQuitToMenu, "Quit to menu", "メニューに戻る"},
    {S::kQuitToMenuNote, "End this credit and return to the title menu. Scores are saved.",
     "このクレジットを終えてタイトルメニューに戻ります。スコアは保存されます。"},
    {S::kRestarting, "Restarting the credit", "クレジットをやり直しています"},
    {S::kRestartingNote, "The board starts up again, then a coin goes in and Start is pressed for you.",
     "基板を再起動し、コイン投入とスタートを自動で行います。"},
    {S::kFrozen, "The game is stopped", "ゲームは止まっています"},

    {S::kTabDisplay, "Display", "画面"},
    {S::kTabSound, "Sound", "サウンド"},
    {S::kTabControls, "Controls", "操作"},
    {S::kTabGame, "Game", "ゲーム"},
    {S::kTabSystem, "System", "システム"},

    {S::kOrientation, "Screen orientation", "画面の向き"},
    {S::kOrientationNote, "Turn the picture for a monitor stood on its side. Applies at once.",
     "縦置きモニター用に画面を回転します。すぐに反映されます。"},
    {S::kRot0, "Upright", "通常"},
    {S::kRot90, "Side, top to the left", "縦置き・上側が左"},
    {S::kRot180, "Upside down", "上下逆"},
    {S::kRot270, "Side, top to the right", "縦置き・上側が右"},
    {S::kFullscreen, "Full screen", "フルスクリーン"},
    {S::kFullscreenNote, "Borderless full screen, or a window. F11 or Alt+Enter also switches.",
     "ボーダーレスのフルスクリーンかウィンドウか。F11 か Alt+Enter でも切り替えられます。"},
    {S::kScaling, "Scaling", "拡大方法"},
    {S::kScalingNote, "Whole-number, fit or stretch. Comes with the display options update.",
     "整数倍・フィット・引き伸ばし。画面オプションのアップデートで追加されます。"},
    {S::kSmoothing, "Smoothing", "スムージング"},
    {S::kSmoothingNote, "Soft pixels instead of sharp ones. Comes with the display options update.",
     "くっきりしたドットの代わりに柔らかい表示。画面オプションのアップデートで追加されます。"},
    {S::kScanlines, "Scanline filter", "スキャンライン"},
    {S::kScanlinesNote, "An arcade monitor's lines, with a strength. Comes with the display options update.",
     "アーケードモニター風の走査線。画面オプションのアップデートで追加されます。"},
    {S::kBrightness, "Brightness", "明るさ"},
    {S::kBrightnessNote, "Comes with the display options update.", "画面オプションのアップデートで追加されます。"},
    {S::kVsync, "Vertical sync", "垂直同期"},
    {S::kVsyncNote, "On now. The switch comes with the display options update.",
     "現在はオン。切り替えは画面オプションのアップデートで追加されます。"},
    {S::kSidePanels, "Side panels", "サイドパネル"},
    {S::kSidePanelsNote, "Art beside the playfield on a wide screen. Comes with the display options update.",
     "ワイド画面でプレイ画面の横に飾りを表示。画面オプションのアップデートで追加されます。"},

    {S::kMasterVolume, "Master volume", "マスター音量"},
    {S::kMasterVolumeNote, "The game and the menus together.", "ゲームとメニューの音量です。"},
    {S::kLatency, "Sound latency", "サウンドの遅延"},
    {S::kLatencyNote, "Lower answers faster; raise it if the sound crackles. Applies at once.",
     "小さいほど反応が速くなります。音が途切れる場合は大きくしてください。すぐに反映されます。"},
    {S::kUiSounds, "Menu sounds", "メニューの効果音"},
    {S::kUiSoundsNote, "The small sounds the menus make, made by Rose Garden itself.",
     "Rose Garden が作るメニューの効果音です。"},
    {S::kMs, "ms", "ミリ秒"},

    {S::kRebind, "Rebind buttons", "ボタン割り当て"},
    {S::kRebindNote, "Every action, keyboard and pads, both players. Comes with the controls update.",
     "キーボードとパッド、両プレイヤーのすべての操作。操作のアップデートで追加されます。"},
    {S::kRapidFire, "Rapid fire", "連射"},
    {S::kRapidFireNote, "Extra buttons with a rate in shots per second. Comes with the controls update.",
     "毎秒の連射数を決めた連射ボタン。操作のアップデートで追加されます。"},
    {S::kFreePlay, "Free-play coin on Start", "スタートでコイン投入"},
    {S::kFreePlayNote, "Start puts a coin in first. Comes with the controls update.",
     "スタートを押すと自動でコインを投入します。操作のアップデートで追加されます。"},
    {S::kBindingsTitle, "The buttons now", "現在のボタン配置"},

    {S::kOperatorMenu, "Operator menu", "オペレーターメニュー"},
    {S::kOperatorMenuNote,
     "The game's own test mode: difficulty, lives, extends, free play. Its settings are kept in the board's EEPROM.",
     "ゲーム本体のテストモード：難易度・残機・エクステンド・フリープレイ。設定は基板の EEPROM に保存されます。"},
    {S::kOperatorUnavailable, "Needs a running game.", "ゲームの起動が必要です。"},
    {S::kResetScores, "Reset scores and settings", "スコアと設定の初期化"},
    {S::kResetScoresNote, "Comes in a later update. The operator menu can do it now.",
     "今後のアップデートで追加されます。現在はオペレーターメニューで行えます。"},

    {S::kLanguage, "Language", "言語"},
    {S::kLanguageNote, "The menus' language. Applies at once.", "メニューの言語。すぐに反映されます。"},
    {S::kDataFolder, "Data folder", "データフォルダー"},
    {S::kDataFolderNote, "Settings, scores, states, replays and screenshots. Select to open it.",
     "設定・スコア・ステート・リプレイ・スクリーンショット。決定で開きます。"},
    {S::kGuideAgain, "First-start guide", "はじめのガイド"},
    {S::kGuideAgainNote, "Walk through welcome, screen and controls again.", "ようこそ・画面・操作の案内をもう一度。"},
    {S::kAbout, "About and licences", "このソフトについて・ライセンス"},
    {S::kAboutNote, "What Rose Garden is, and the licences of what it is made with.",
     "Rose Garden について、そして使用しているもののライセンス。"},

    {S::kAboutTitle, "About Rose Garden", "Rose Garden について"},
    {S::kAboutLead,
     "A native PC version of Cave's arcade shooter Ibara (2005), made by static recompilation of the arcade board's "
     "program and checked against MAME frame by frame.",
     "ケイブのアーケードシューティング『鋳薔薇』（2005）の PC ネイティブ版。基板のプログラムを静的再コンパイルで"
     "移植し、MAME と 1 フレームずつ照合しています。"},
    {S::kAboutBuild, "Rose Garden is free software under the BSD 3-Clause licence.",
     "Rose Garden は BSD 3-Clause ライセンスのフリーソフトウェアです。"},
    {S::kAboutNoData,
     "It holds no game data: the game, its pictures and its sounds come from your own ROM set. Rose Garden is not "
     "affiliated with or endorsed by Cave.",
     "ゲームデータは含まれていません。ゲーム・画像・音はすべてお手持ちの ROM セットから読み込みます。"
     "Rose Garden はケイブとは無関係です。"},
    {S::kAboutLicences, "Licences", "ライセンス"},
    {S::kAboutMissing, "The licence files that come with Rose Garden were not found beside it (assets/legal).",
     "Rose Garden に同梱のライセンスファイルが見つかりません（assets/legal）。"},

    {S::kChooseGame, "Choose a game", "ゲームを選ぶ"},
    {S::kCardReady, "Ready", "プレイ可能"},
    {S::kCardLater, "Later release", "今後のリリース"},
    {S::kCardNoSet, "Needs its ROM set", "ROM セットが必要です"},
    {S::kCardNote, "Your ROM set is checked. Select to open the game's menu.",
     "ROM セットは確認済みです。決定でゲームのメニューを開きます。"},
    {S::kCardLaterNote, "Runs on the same board. Rose Garden will play it in a later release.",
     "同じ基板のゲームです。今後のリリースで遊べるようになります。"},

    {S::kStepWelcome, "Welcome", "ようこそ"},
    {S::kStepRomSet, "ROM set", "ROM セット"},
    {S::kStepScreen, "Screen", "画面"},
    {S::kStepControls, "Controls", "操作"},
    {S::kWelcomeTitle, "Welcome to Rose Garden", "Rose Garden へようこそ"},
    {S::kWelcomeLead, "Cave's Ibara, from your own arcade ROM set, exactly as the board plays it.",
     "お手持ちのアーケード ROM セットから、ケイブの『鋳薔薇』を基板そのままに。"},
    {S::kWelcomeBody,
     "Three short steps: your ROM set, your screen, your controls. Every choice can be changed later in Settings.",
     "ROM セット・画面・操作の 3 ステップです。どれも後から設定で変えられます。"},
    {S::kWelcomeNoArt, "The game's art is being taken from your ROM set.", "ROM セットからゲームのアートを読み込んでいます。"},
    {S::kRomCheckTitle, "Your ROM set is good", "ROM セットは正常です"},
    {S::kRomCheckLead, "Every file was found and checked by its size and CRC-32.",
     "すべてのファイルを見つけ、大きさと CRC-32 を確認しました。"},
    {S::kRomCheckOk, "matches", "一致"},
    {S::kRomCheckRevision, "MAME set %s", "MAME セット %s"},
    {S::kScreenTitle, "How is your screen set up?", "画面の置き方は？"},
    {S::kScreenLead, "Ibara is a vertical game. Turn the picture to fill a monitor stood on its side.",
     "『鋳薔薇』は縦画面のゲームです。縦置きのモニターなら画面を回転して全体に表示できます。"},
    {S::kScreenRot0, "A monitor as it normally stands. The picture stands upright in the middle.",
     "通常の置き方のモニター。画面は中央に縦に表示されます。"},
    {S::kScreenRot90, "A monitor turned on its side, its top to the left. The picture fills it.",
     "上側を左にして縦置きしたモニター。画面全体に表示されます。"},
    {S::kScreenRot180, "The picture upside down, for a monitor hung or set the other way up.",
     "上下逆の表示。逆さに設置したモニター用です。"},
    {S::kScreenRot270, "A monitor turned on its side, its top to the right. The picture fills it.",
     "上側を右にして縦置きしたモニター。画面全体に表示されます。"},
    {S::kPreview, "Preview", "プレビュー"},
    {S::kControlsTitle, "Your controls", "操作方法"},
    {S::kControlsLead, "Keyboard and pad work together. Esc on the keyboard, or Guide on a pad, opens the menu.",
     "キーボードとパッドを同時に使えます。キーボードの Esc かパッドのガイドボタンでメニューを開きます。"},
    {S::kPadConnected, "Pad connected: %s", "接続中のパッド：%s"},
    {S::kNoPad, "No pad connected. The keyboard does everything; a pad can be plugged in at any time.",
     "パッドは接続されていません。キーボードだけで遊べます。パッドはいつでも接続できます。"},
    {S::kKeyboard, "Keyboard", "キーボード"},
    {S::kGamepad, "Pad", "パッド"},
    {S::kFinish, "Finish", "完了"},
    {S::kActShot, "Shot", "ショット"},
    {S::kActBomb, "Bomb", "ボム"},
    {S::kActC, "Button C", "C ボタン"},
    {S::kActD, "Button D", "D ボタン"},
    {S::kActStart, "Start", "スタート"},
    {S::kActCoin, "Coin", "コイン"},
    {S::kActMenu, "Menu", "メニュー"},
    {S::kActMove, "Move", "移動"},
    {S::kActService, "Service", "サービス"},
    {S::kActTest, "Test", "テスト"},
    {S::kActFullscreen, "Full screen", "フルスクリーン"},

    {S::kNoSetTitle, "Supply your Ibara ROM set", "鋳薔薇の ROM セットを指定してください"},
    {S::kNoSetLead, "Rose Garden plays Cave's arcade game Ibara (2005) from your own copy of its ROMs.",
     "Rose Garden はお手持ちの ROM から、ケイブのアーケードゲーム『鋳薔薇』（2005）を動かします。"},
    {S::kNoSetHow,
     "Drop MAME's ibara set onto this window: ibara.zip, or a folder holding ibara_u4, u2, u23 and u24. Or start "
     "Rose Garden with --game and the set's path.",
     "MAME の ibara セットをこのウィンドウにドロップしてください：ibara.zip か、ibara_u4・u2・u23・u24 の入った"
     "フォルダー。または --game にセットのパスを付けて起動してください。"},
    {S::kWaitingForSet, "Waiting for a ROM set", "ROM セットを待っています"},
    {S::kBadSetTitle, "This ROM set cannot be played", "この ROM セットでは遊べません"},
    {S::kBadSetLead,
     "Rose Garden needs MAME's ibara set, the '06. 3. 7 revision: ibara_u4, u2, u23 and u24, each checked by its "
     "size and CRC-32.",
     "Rose Garden には MAME の ibara セット（'06. 3. 7 版）が必要です：ibara_u4・u2・u23・u24 の大きさと "
     "CRC-32 を確認します。"},
    {S::kDropToRetry, "Drop a ROM set onto this window to try again", "ROM セットをドロップするとやり直せます"},
    {S::kReadingTitle, "Reading the ROM set", "ROM セットを読み込んでいます"},
    {S::kReadingLead, "Every file is checked by its size and CRC-32.", "すべてのファイルの大きさと CRC-32 を確認します。"},
};

constexpr bool in_order() {
  for (size_t i = 0; i < std::size(kTable); ++i)
    if (kTable[i].id != static_cast<S>(i)) return false;
  return std::size(kTable) == static_cast<size_t>(S::kCount);
}
static_assert(in_order(), "every string has one entry, in S's order");

}  // namespace

void set_language(Lang l) { g_lang = l; }
Lang language() { return g_lang; }

const char *tr(S id) {
  const Pair &p = kTable[static_cast<size_t>(id)];
  return g_lang == Lang::kJa ? p.ja : p.en;
}

}  // namespace rg
