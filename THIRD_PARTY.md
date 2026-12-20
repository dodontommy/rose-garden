# Third-party code

Rose Garden contains no game data and no code from the game.

- **MAME** (https://github.com/mamedev/mame, version 0.289). Files of the runner that say "adapted from" in their
  header are adapted from MAME source files under the BSD-3-Clause licence; each keeps its licence line and its
  copyright holders. MAME as a whole is GPL-2.0-or-later; only its BSD-3-Clause files are used.
- The blitter's timing follows "CV1000 Blitter Research" by buffi, through MAME's implementation of it.

## Libraries of the program (`app/`)

- **SDL 3.4.22** (https://github.com/libsdl-org/SDL), zlib licence. Window, drawing, input and sound. Not stored in
  the repository: CMake fetches the release archive `SDL3-3.4.22.tar.gz` (SHA-256 pinned in `app/CMakeLists.txt`)
  and links it statically into RoseGarden.exe.
- **miniz 3.1.2** (https://github.com/richgel999/miniz), MIT licence. Reads the zipped ROM set, writes the
  PNG pictures (screenshots, replays' last pictures, the self-test's) and compresses save states. Vendored in `app/third_party/miniz/` (`miniz.c`, `miniz.h` from the release's
  amalgamation), with its `LICENSE`.
- **stb_truetype.h** (https://github.com/nothings/stb, commit 9f755b604db3492df2cbeb39bf84b81e3e3932e3) by Sean
  Barrett, MIT licence or public domain (the choice is the user's; the text is at the end of the file). Draws the
  type. Vendored in `app/third_party/stb/`.
- **Noto Sans JP** Regular and Bold (https://github.com/notofonts/noto-cjk, commit
  165c01b46ea533872e002e0785ff17e44f6d97d8, `Sans/SubsetOTF/JP`), copyright 2014-2021 Adobe; Noto is a trademark of
  Google Inc. SIL Open Font Licence 1.1. The program's type, Latin and Japanese. In `app/assets/fonts/` with the
  licence as `OFL.txt`.
- **Noto Serif JP** SemiBold (https://github.com/notofonts/noto-cjk, the same commit, `Serif/NotoSerifJP-SemiBold.otf`),
  copyright 2014-2021 Adobe (the repository's one licence covers both families); Noto is a trademark of Google Inc. SIL Open Font Licence 1.1 (the same `OFL.txt`). The
  menus' titles. In `app/assets/fonts/`.
- **WinHTTP** (part of Windows; nothing of it is in the repository or the program). The update check's one request.

The menus' pictures (the logo, the Rose sisters, the roses, the frames and the sky) are not in the program: it cuts
them at run time from the player's own ROM set (`docs/notes/findings.md`, "The menu's art") and keeps them only in
the player's data folder.
