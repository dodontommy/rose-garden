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
  manifest against it; the release workflow checks it again with Python's `jsonschema`.

- `linux/build.py`: the Linux x86_64 build, in a Docker Desktop container of Ubuntu 22.04 (`linux/Dockerfile`), so it
  needs no glibc newer than 2.35: `uv run python packaging/linux/build.py [--compiler gcc|clang]` builds into
  `build/linux/<compiler>/`; with `--selftest OUT --roms DIR` it runs the program's self-test there as `ibara smoke`
  does, with no display, every step but the two about the Windows zip. `linux/compare.py WINDOWS_DIR LINUX_DIR` sets
  its results beside a Windows run's. Findings: docs/notes/findings.md, "Linux".

The program's version is `app/VERSION`, read by the build (the program reports it and the update check compares it
with the newest release's tag), by `make_release.cmake` (the zip's name) and by the release workflow (which refuses a
tag that differs).
