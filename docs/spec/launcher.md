# RecompLauncher: what the port has to do

From the RecompLauncher SDK guide and Recomp Standards (elripalda/RecompLauncher-SDK, read 2026-12-18). Nothing here
is built yet; tasks cite this file.

## The program

- **One program, started the same way every time.** `<name>.exe` is the game. No builder, no second executable.
  The translation is done at our build time, so there is no `prepare` step on the player's PC.
- **`--game <path>`**: the player's ROM set, as the `.zip` MAME uses (`ibara.zip`, later `ibarao.zip` and merged
  sets) or a folder of the same files. Without it, the game's own picker asks once and remembers.
- **It checks the copy and says what is wrong in one line**: each file's size and CRC-32 against MAME's values for
  the set (`ROM_START( ibara )` in cv1k.cpp). "u2 is missing", "ibara_u4 is from Ibara Kuro Black Label". The
  launcher's own `dumps` check cannot be used: it hashes the whole file, and a zip of the same ROMs differs by packer.
- **One data folder.** `--data <path>`, else the environment variable `RECOMPLAUNCHER_DATA`, else the folder of the
  exe if it can be written, else the per-user folder. Everything the game writes goes there: `settings.toml`,
  `saves/` (the EEPROM with high scores and operator settings, and the clock offset), `logs/` (the last few runs),
  `cache/`. Nothing is written beside the ROM set.
- **Settings in a commented TOML file**, also changeable in-game. No registry.
- **No network**, no self-update, nothing downloaded at first start.
- **Controllers through SDL3**, remappable, with defaults for Xbox, PlayStation and Switch pads; keyboard too.
- **No admin rights, no installer.** Unzip and play.

## The release

- GitHub release per version tag (`v0.1.0`), one zip per system: `<name>-0.1.0-windows-x64.zip`; later
  `-linux-x86_64.tar.gz` + `.AppImage` (Steam Deck) and `-macos-arm64.zip`. Source archive named with `source`.
- `recomplauncher.json` at the top of the zip, beside the exe: `inputs` (one input `game`, a zip file), `start`
  (`--game {input:game} --data {data}`), `saves` (`{data}/saves`), `config` + `settings` for the settings file.
- No game data in the zip. Third-party notices for the MAME-derived files (BSD-3-Clause) and SDL3 (zlib).
- README: "How to play" at the top (which ROM set, where it goes), then the badge.

## Listing

- Submit at recomplauncher.com/submit; a developer account (GitHub sign-in at recompstore.com/hub) claims the page.
- Later: Recomp Achievements (clears, 1CC, score leaderboards).

## Decided 2026-12-18

- Name: **Rose Garden**. Repository `dodontommy/rose-garden` (public since 2026-12-18, listed as coming soon before the first release), program
  `RoseGarden.exe`, window title "Rose Garden". "Rosegarden" is also a Linux music program: always two words or
  `rose-garden` in ids.
- Licence: BSD-3-Clause, the same as the MAME files it adapts.
- `recomplauncher.json` at the repository's top is the draft; the release zip carries it beside the exe.

## Easy Setup (checked 2026-12-19)

The launcher's Easy Setup is: the player drops in their copy, the launcher sets the game up and Play works. It needs
`recomplauncher.json` at the top of the release zip beside the program, an input with `"id": "game"` and `start`.
Our manifest has both; no `prepare` step, because the program reads the ROM set at run time. For it to be truly one
step, the program must: accept the zip as MAME names it (and the unpacked folder) with no renaming; start from a
fresh data folder with no questions; never self-update; write only under `{data}`; and show its own clear message
for a wrong set, since the launcher cannot check inside a zip. The release workflow must put the manifest in the zip.

## A pack of three games (checked 2026-12-19)

The owner wants Ibara, Ibara Kuro Black Label and Pink Sweets listed as three games sharing one install, as Project
Zohar's three Xenosaga games are. RecompLauncher calls this a pack (docs/DEVELOPERS.md, "`games`: several games";
docs/recomplauncher.schema.json):

- One `recomplauncher.json` at the top of the release zip with a `games` array (at least 2 items). Each item:
  `id` (`^[a-z0-9]{1,16}$`; the full id is `<recomp id>--<id>`), `name`, and optionally `args`, `inputs`, `saves`,
  `title_id`, `console`, `edition_of`.
- `args` are added after `start.args` when that game is played; without them Play opens the program's own menu.
- `inputs` are the ids of the setup inputs that game needs; an input no game lists is shared by all. So each game
  has its own ROM zip input, and a player supplies only the games they own.
- Installing, updating and removing are one thing for the whole release; each game has its own page
  ("one of the 3 games in ..."), and the release's page lists them under "Includes". There is no separate bundle
  entry to make.
- Project Zohar itself ships no manifest: its list is kept in the catalog by the site, which the docs call a
  stopgap. A manifest in the release wins.

For Rose Garden: games `ibara`, `ibarablk`, `pinkswts`; inputs `rom-ibara`, `rom-ibarablk`, `rom-pinkswts` (zip or
folder each); each game's args start the program straight into that game with its ROM set
(`--play <id> --rom <id>={input:rom-<id>}`), saves `{data}/<id>/saves`. The program's command line gains
`--play ID` and repeatable `--rom ID=PATH`; `--game PATH` stays as Ibara's for compatibility. Not verified: how
the site shows the pack (pages are script-rendered), and the submit form's fields.

Decided by the owner (2026-12-19): a game's tile in the catalog opens Rose Garden at that game's own title menu
(per-game `args`), not at game select; "Games" on the title menu still reaches the others, and the program started
with no game named opens game select.

## Coming Soon (checked 2026-12-19)

The submit form refuses a repository with no releases ("No releases on that repo yet..."). Coming Soon is a flag in
the site's catalog (`"soon": true` in recomplauncher.com/pc-catalog.json; 29 entries, 23 of them with no release at
all), with no documented self-service route: it appears to be set by the maintainer. Ways to ask: the project's
Discord (its CONTRIBUTING calls it the fastest), the site's contact email, or an "idea" issue on
elripalda/RecompLauncher. The form's own check accepts any non-draft release, pre-release included; whether a
submission with no build files is accepted, and where it is listed, is not verified.

## Achievements and leaderboards (checked 2026-12-19)

Recomp Achievements (github.com/elripalda/RecompAchievements, v1.2.0, alpha; docs/SPEC.md, docs/adding-it.md,
sdk/include/rl_achievements.h; its own licence, "free for any game", bundling rcheevos and cJSON under MIT):

- A C99 static library (`rl_achievements`) talking to the launcher over a local pipe named by `RL_SESSION`. Started
  outside the launcher every call does nothing. Offline results are kept by the launcher and sent later.
- The achievement and leaderboard list is one JSON document per recomp, hosted by the launcher (written in the
  developer hub or the list builder), not shipped in the zip. It goes live once the team has checked it. Sets must
  be original.
- We use the `events` source: `rl_ach_init("", NULL, NULL)`, then the program fires named events and calls
  `rl_ach_lboard(id, value)` (32-bit signed). There is no console id for an arcade board.
- Achievement fields: `id`, `title`, `description`, `points` (5, 10, 25 or 50), `type` (progression, win, missable
  or none), `event`, `icon` (a built-in name with a colour, or an upload). Leaderboard fields: `id`, `title`,
  `format` (score, time, frames...), `lower_is_better`.
- `rl_ach_casual(...)` and `rl_ach_save_loaded()` make the whole session casual with no way back. Our casual flag
  is per credit, so the program never calls them: in a casual credit it fires no events and sends no scores.
- Not documented: whether each game of a pack has its own list and what id to pass to `rl_ach_set_info`
  (`<recomp id>--<game id>` is the pack's form elsewhere). To ask the maintainer.
