# Packaging

The release zip and what checks it (docs/spec/launcher.md, "The release").

- `make_release.cmake`: builds `RoseGarden-<version>-windows-x64.zip` and its `.sha256` from a release build. The
  build runs it (target `rosegarden-zip`, into `build/release/package/`); `.github/workflows/release.yml` runs the
  same target on a version tag. Its header lists what the zip holds.
- `README.txt`: the players' README, put at the top of the zip with the version filled in.
- `schema.pin`: RecompLauncher's schema for `recomplauncher.json`, pinned to a commit of
  github.com/elripalda/RecompLauncher and its SHA-256. The schema itself is not kept here: that repository is under
  GPL-3.0, and this one holds nothing under the GPL. The build fetches the pinned file into
  `build/release/package/` (as it fetches SDL), and the self-test's `manifest-valid` step checks the zip's
  manifest against it; the release workflow checks it again with Python's `jsonschema`. The manifest's page for the
  launcher (`config`, `settings`, each ROM set's `dumps`) is held against the program as well, by `manifest-valid` and
  the self-test's group `launcher-settings` (`app/src/launcher_page.h`): a setting changed in `app/src/settings.*`
  is changed in `recomplauncher.json` too, or they fail.

- `linux/build.py`: the Linux x86_64 build, in a Docker container of Ubuntu 22.04 (`linux/Dockerfile`, its base
  image pinned by digest), so it needs no glibc newer than 2.35: `uv run python packaging/linux/build.py [--compiler
  gcc|clang]` builds into `build/linux/<compiler>/`. With `--package` it makes the Linux release in its `package/`:
  `make_release.cmake -DSYSTEM=linux` stages the one folder (the program `RoseGarden`, `recomplauncher.json`,
  `linux/README.txt` as `README.txt`, assets, lang, licences, SLJIT's and the clip encoder's, libvpx and libopus,
  among them) and `linux/package.py` packs it as
  `RoseGarden-<version>-linux-x86_64.tar.gz` (the folder at its top) and `RoseGarden-<version>-linux-x86_64.AppImage`
  (type 2: the same folder with `AppRun`, a link to the program, a `.desktop` file and an icon at its root), each with
  its `.sha256`. appimagetool and the AppImage runtime are fetched at pinned versions, their SHA-256 checked
  (`TOOLS` in `build.py`); the runtime and the licence texts of what it contains ship in the AppImage
  (`licences/AppImage-runtime.txt`, THIRD_PARTY.md). With `--selftest OUT --roms DIR` it packs the release and runs the
  program's self-test there as `ibara smoke` does, with no display, every step of `app/selftest-steps.txt`
  (`manifest-valid` and `release-zip-contents` check the tarball and the AppImage); with `--selftest OUT` alone, only
  the steps that need no ROM set. `linux/compare.py WINDOWS_DIR LINUX_DIR` sets its results beside a Windows run's.
  Findings: docs/notes/findings.md, "Linux" and "The Linux release".
- `macos/build.py`: the Mac build, run on a Mac (Xcode's command-line tools, CMake 3.25 or newer, Python 3; nothing
  of this PC can build or run it, so the proof is the macOS job of the workflows). `python3 packaging/macos/build.py`
  builds one universal `RoseGarden.app` (arm64 and x86_64, Apple Clang, macOS 13 or newer, SDL3 static) into
  `build/macos/`. The bundle is CMake's (`MACOSX_BUNDLE`): `macos/Info.plist.in` with the version filled in,
  `RoseGarden.icns` drawn at build time by `macos/icon.py` with the Linux icon's drawing (`linux/package.py`), and
  the program's own files (assets, lang, legal, achievements) in `Contents/Resources`, where SDL's base path points.
  The build then runs `make_release.cmake -DSYSTEM=macos`: it stages the app, `recomplauncher.json`,
  `macos/README.txt` as `README.txt` and `licences/`, then for each architecture thins the app to it (`lipo -thin`),
  signs it ad hoc (`codesign --force --sign -`), verifies the signature and packs the folder with `ditto -c -k` (links,
  modes and the signature kept; the app and the manifest at the zip's top; no libvpx or libopus, which a universal
  app does not link: its clips use VideoToolbox) as `RoseGarden-<version>-macos-arm64.zip`
  and `RoseGarden-<version>-macos-x64.zip`, each with its `.sha256`, in `build/macos/package/`. Two zips, not one
  universal app in both: the launcher picks a release file by the words in its name (`arm64`, `x64`), so one app
  per zip is all it needs, and each zip is half the size. With `--selftest OUT` it runs the steps that need no ROM set
  through `selftest_noroms.py`, on the Mac's own display with the window hidden (GitHub's macOS runners have one;
  there is no run with no display: SDL's offscreen video needs EGL, which macOS lacks); with `--roms DIR` too, the
  whole self-test. The app is not notarized: `macos/README.txt` tells a player how to open it the first time.
  Findings: docs/notes/findings.md, "macOS".
- `selftest_noroms.py PROGRAM OUT`: the self-test's steps that need no ROM set (the screen asking for one, and the
  group `release`), as the CI workflow runs them on Windows; `linux/build.py` runs the same in its container and
  `macos/build.py` on the Mac.
- `recomp_check.py PROGRAM [--arch ARCH ...]`: the recompiler's proof on its own made-up programs
  (`ibara-recomp-check --written-over` and `--forms`, both CPU timings; no ROM set), as the CI workflow runs it after
  each build: on Windows directly, on Linux in the build container (`linux/build.py --recomp-check`), on the Mac
  natively (arm64) and the x86_64 half through Rosetta 2 (`--arch arm64 --arch x86_64`).
- `publish_release.py TAG VERSION FILE...`: attaches release files and their sums to the version's draft release,
  making it if there is none, and writes the notes: `docs/release-notes/<version>.md` when there is one, then every
  file it holds with its sum (the release workflow's publish jobs).

`recomplauncher.json` serves every release: `start.program` is `RoseGarden.exe` (the Windows zip, first), then
`RoseGarden.app` (the Mac zips; the launcher's guide puts the app before an AppImage), then
`RoseGarden-x86_64.AppImage` (the launcher finds the AppImage under any name and, unpacked, starts its `AppRun`), then
`RoseGarden` (the tarball); the launcher runs the first one in the release made for the player's system.

Workflows: `.github/workflows/release.yml` on a version tag builds the three systems and attaches the Windows zip, the
tarball, the AppImage, the two Mac zips and their sums to one draft release; `.github/workflows/ci.yml` (by hand, or a
push to a `ci/...` branch) builds all three and runs on each the recompiler's proof on its own programs
(`recomp_check.py`) and the self-test's steps that need no ROM set, with no release.

The program's version is `app/VERSION`, read by the build (the program reports it and the update check compares it
with the newest release's tag), by `make_release.cmake` (the zip's name) and by the release workflow (which refuses a
tag that differs).
