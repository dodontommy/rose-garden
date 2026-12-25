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
  PNG pictures (screenshots, replays' last pictures, the self-test's), compresses save states, and packs and unpacks
  the replays of shared runs (zlib streams). Vendored in `app/third_party/miniz/` (`miniz.c`, `miniz.h` from the release's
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
- **Recomp Achievements** (https://github.com/elripalda/RecompAchievements, commit
  3b95f14d195a56e24cc12608d52b408398bd561a), its own "Recomp Achievements License 1.0": free to use in any game,
  with its notice kept. Reports the program's achievements and leaderboards to RecompLauncher; started outside the
  launcher it does nothing. Not stored in the repository: CMake fetches the commit's archive (SHA-256 pinned in
  `app/CMakeLists.txt`), builds its `sdk/` as a static library and links it into RoseGarden.exe. It bundles, and the
  program so contains:
  - **rcheevos** (https://github.com/RetroAchievements/rcheevos, in its `sdk/third_party/rcheevos`), MIT licence;
  - **cJSON** (https://github.com/DaveGamble/cJSON, in its `sdk/third_party/cjson`), MIT licence.
- **WinHTTP** (part of Windows; nothing of it is in the repository or the program). The program's requests on
  Windows: the update check's, and the replay board's when the player opens Shared runs or shares a run.
- **Microsoft Visual C++ runtime** (`msvcp140*.dll`, `vcruntime140*.dll`, `concrt140.dll`), Microsoft's
  redistributable files, which Visual Studio's licence allows a program to ship beside it. Not in the repository:
  `packaging/make_release.cmake` copies them from the compiler's redistributable folder into the release zip, so the
  program starts on a Windows that has never had the runtime installed.

- **libcurl** (part of the player's Linux system, and of macOS as `/usr/lib/libcurl.4.dylib`; nothing of it is in
  the repository or the program). The same requests on Linux and macOS, loaded at run time.
- **GCC's runtime libraries** on Linux: the C++ standard library **libstdc++** and the support library **libgcc**, from
  the GCC that builds the program (GCC 12 of Ubuntu 22.04, `packaging/linux/Dockerfile`), linked statically into the
  Linux program (`-static-libstdc++ -static-libgcc`, `app/CMakeLists.txt`) so it needs nothing but glibc. They are
  under the GNU GPL version 3 with the **GCC Runtime Library Exception** 3.1
  (https://www.gnu.org/licenses/gcc-exception-3.1.html), which lets a program compiled with GCC and combined with them
  be distributed under terms of its own choice; nothing of the GPL's terms then reaches Rose Garden. The Linux release
  carries `licences/GCC-runtime.txt`: that, and the build system's own copy of GCC's licence terms (Ubuntu's copyright
  file for GCC, which holds the exception's text). The Windows program links Microsoft's runtime instead (above) and the
  Mac program macOS's own.
- On macOS the program links only the system's own libraries and frameworks (`/usr/lib/`, `/System/Library/`: the C
  and C++ libraries, and the frameworks SDL draws, plays sound and reads pads with, such as Metal, CoreAudio,
  AppKit and GameController); the Mac zips' self-test step checks this with `otool -L`. Nothing of them is in the
  repository or the release.

### The clips' encoders (`app/src/clip*`)

A clip (a stretch of a credit written out as a video file) is encoded by the system's own encoders where it has them,
and elsewhere by two free libraries built from source (`docs/notes/findings.md`, "Clips", says what else was weighed
and why each was left):

- **Media Foundation** on Windows: its H.264 Video Encoder and AAC Encoder (and, for the self-test, its Source Reader
  and AAC decoder). Part of Windows, whose licence covers their patents; nothing of them is in the repository or the
  program, which loads `mfplat.dll` and `mfreadwrite.dll` at run time (an N edition has them once the Media Feature
  Pack is added) and links only Microsoft's static GUID library `mfuuid.lib` from the Windows SDK.
- **VideoToolbox** (H.264) and **AudioToolbox** (AAC) on macOS, and **AVFoundation** for the self-test's reading;
  macOS's own frameworks, linked like the others above.
- **libvpx 1.17.0** (https://chromium.googlesource.com/webm/libvpx, GitHub mirror `webmproject/libvpx`, the release's
  commit 6df3ec34557879fff673706f4a1d9fbd0f3a6f0e), BSD-3-Clause, with Google's royalty-free patent grant in its
  `PATENTS` (both below). The VP8 encoder, and decoder for the self-test, on Linux and in a Mac program built for one
  processor alone (a Mac program for both uses VideoToolbox). Not stored in the repository: `app/clip_free.cmake`
  fetches the commit's archive (SHA-256 `073bd6202e4c55c8cb759abbb123aecd4cc8d99f52ba27af790178cfb1108423`), builds
  VP8 alone with libvpx's own configure script and links it statically into the program.
- **libopus 1.5.2** (https://opus-codec.org, `opus-1.5.2.tar.gz` from https://github.com/xiph/opus/releases), BSD-3-Clause,
  under the royalty-free patent licences its `COPYING` names (below). The Opus encoder and decoder beside libvpx, on
  the same systems. Not stored in the repository: `app/clip_free.cmake` fetches the release archive (SHA-256
  `65c1d2f78b9f2fb20082c38cbe47c951ad5839345876e46941612ee87f9a7ce1`) and builds it with its own CMake build, linked
  statically.

The Linux release, and a Mac release built for one processor, carry their texts as `licences/libvpx.txt` (`LICENSE`
then `PATENTS`) and `licences/libopus.txt` (`COPYING`), copied from the sources the build fetched.

#### libvpx's licence

Copyright (c) 2010, The WebM Project authors. All rights reserved.

Redistribution and use in source and binary forms, with or without modification, are permitted provided that the
following conditions are met:

  * Redistributions of source code must retain the above copyright notice, this list of conditions and the following
    disclaimer.

  * Redistributions in binary form must reproduce the above copyright notice, this list of conditions and the
    following disclaimer in the documentation and/or other materials provided with the distribution.

  * Neither the name of Google, nor the WebM Project, nor the names of its contributors may be used to endorse or
    promote products derived from this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES,
INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

#### libvpx's patent grant (`PATENTS`)

Additional IP Rights Grant (Patents)

"These implementations" means the copyrightable works that implement the WebM codecs distributed by Google as part of
the WebM Project.

Google hereby grants to you a perpetual, worldwide, non-exclusive, no-charge, royalty-free, irrevocable (except as
stated in this section) patent license to make, have made, use, offer to sell, sell, import, transfer, and otherwise
run, modify and propagate the contents of these implementations of WebM, where such license applies only to those
patent claims, both currently owned by Google and acquired in the future, licensable by Google that are necessarily
infringed by these implementations of WebM. This grant does not include claims that would be infringed only as a
consequence of further modification of these implementations. If you or your agent or exclusive licensee institute or
order or agree to the institution of patent litigation or any other patent enforcement activity against any entity
(including a cross-claim or counterclaim in a lawsuit) alleging that any of these implementations of WebM or any code
incorporated within any of these implementations of WebM constitute direct or contributory patent infringement, or
inducement of patent infringement, then any patent rights granted to you under this License for these implementations
of WebM shall terminate as of the date such litigation is filed.

#### libopus's licence (`COPYING`)

Copyright 2001-2023 Xiph.Org, Skype Limited, Octasic, Jean-Marc Valin, Timothy B. Terriberry, CSIRO, Gregory Maxwell,
Mark Borgerding, Erik de Castro Lopo, Mozilla, Amazon

Redistribution and use in source and binary forms, with or without modification, are permitted provided that the
following conditions are met:

- Redistributions of source code must retain the above copyright notice, this list of conditions and the following
disclaimer.

- Redistributions in binary form must reproduce the above copyright notice, this list of conditions and the following
disclaimer in the documentation and/or other materials provided with the distribution.

- Neither the name of Internet Society, IETF or IETF Trust, nor the names of specific contributors, may be used to
endorse or promote products derived from this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS ``AS IS'' AND ANY EXPRESS OR IMPLIED WARRANTIES,
INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

Opus is subject to the royalty-free patent licenses which are specified at:

Xiph.Org Foundation: https://datatracker.ietf.org/ipr/1524/

Microsoft Corporation: https://datatracker.ietf.org/ipr/1914/

Broadcom Corporation: https://datatracker.ietf.org/ipr/1526/

### Licence texts in the releases

Every release carries each licence text of what its program is built from in `licences/`, beside this file
(`THIRD_PARTY.md`): Rose Garden's (`RoseGarden.txt`), MAME's BSD-3-Clause with the copyright holders of each adapted
file (`MAME.txt`), `SDL3.txt`, `miniz.txt`, `stb_truetype.txt`, the fonts' OFL (`Noto-fonts-OFL.txt`),
`RecompAchievements.txt`, `rcheevos.txt`, `cJSON.txt` and `SLJIT.txt`:

- the Windows zip: those alone (its clips use Media Foundation, part of Windows; the Visual C++ runtime beside the
  program is Microsoft's, above);
- the Linux tarball and AppImage: those, `libvpx.txt` and `libopus.txt` (the clips' encoders, linked into the
  program), `GCC-runtime.txt` (GCC's libstdc++ and libgcc, above) and `licences/AppImage-runtime.txt` (below);
- the two Mac zips, beside `RoseGarden.app`: those alone. They are cut from one universal app, which does not link
  libvpx or libopus (its clips use VideoToolbox and AudioToolbox); a Mac release built for one processor alone links
  both and carries their two texts as well.

The self-test's `release-zip-contents` step looks for every one of these files in each release it unpacks, holds
each to words of its own text (its project's name or copyright holders and a clause of its licence), and checks that
this file names every library the program links or the release ships on that system.

## The Mac app's icon

- `RoseGarden.icns` in `RoseGarden.app/Contents/Resources` is drawn when the app is built by `packaging/macos/icon.py`
  with the same drawing as the AppImage's icon (`packaging/linux/package.py`, below), set inside Apple's icon margin;
  nothing of the games'. It is not stored in the repository.

## The Linux AppImage's runtime (part of the AppImage file, not of the program)

- **AppImage type-2 runtime** (https://github.com/AppImage/type2-runtime, release `20251108`, `runtime-x86_64`,
  SHA-256 `2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d`), MIT licence, copyright probonopd.
  The start of `RoseGarden-<version>-linux-x86_64.AppImage`: the part that mounts or unpacks the rest of the file
  (`--appimage-extract`). Not stored in the repository: `packaging/linux/build.py` fetches it at that release and
  checks its SHA-256, and appimagetool puts it in front of the AppImage's SquashFS. The tarball and the program do not
  contain it. As its licence says, it contains, linked statically:
  - **musl libc** 1.2.5 (https://musl.libc.org), MIT licence;
  - **libfuse** 3.15.0 (https://github.com/libfuse/libfuse), **GNU LGPL 2.1**: with GCC's runtime libraries in the Linux
    program (GPL-3.0 with the GCC Runtime Library Exception, above), the only part of any release under the GPL
    family, and only inside the AppImage file's runtime. Its source, and the runtime's (whose build scripts
    at that release fetch libfuse 3.15.0 and apply one patch, `patches/libfuse/mount.c.diff`), are at those
    addresses; its licence text is in `licences/AppImage-runtime.txt`;
  - **squashfuse** 0.5.2 (https://github.com/vasi/squashfuse), BSD-2-Clause;
  - **Zstandard** 1.5.6 (https://github.com/facebook/zstd), BSD licence;
  - **zlib** 1.3.1 (https://zlib.net), zlib licence.

  `licences/AppImage-runtime.txt` holds each of these texts, fetched by `build.py` at the versions above, each
  checked by its SHA-256 (musl's `COPYRIGHT` from a GitHub mirror of its repository, `kraj/musl` at `v1.2.5`).
- **appimagetool** 1.9.1 (https://github.com/AppImage/appimagetool), MIT licence. Makes the AppImage; nothing of it
  is in any release. Fetched by `build.py` at that release (`appimagetool-x86_64.AppImage`, SHA-256
  `ed4ce84f0d9caff66f50bcca6ff6f35aae54ce8135408b3fa33abfc3cb384eb0`).
- The AppImage's icon, `rose-garden.png`, is drawn by `packaging/linux/package.py` (a rose curve in the menus'
  colours); nothing of the games'.

The achievement list (`packaging/achievements/ibara.json`, its titles, descriptions and choices) is this project's
own, written for it; it is not taken from RetroAchievements or any other set.

## The recompiler (`runner/recomp/`)

- **SLJIT** (https://github.com/zherczeg/sljit, commit b1729af059a71966d9a40a2d145276ef27919d8c) by Zoltan Herczeg,
  BSD-2-Clause licence (below). Makes the SH-3 blocks into x86-64 or arm64 machine code in memory, as the game plays.
  Not stored in the repository: CMake fetches the commit's archive (SHA-256 pinned in `runner/recomp/CMakeLists.txt`)
  and builds `sljit_src/sljitLir.c` as a static library, linked into RoseGarden.exe, `ibara-headless` and the
  developer's check `ibara-recomp-check`.
- `runner/recomp/drc_ops.cpp`, `stepper.cpp` and `translator.cpp` repeat parts of `runner/sh3.cpp` (the last as
  machine code), which is adapted from MAME's BSD-3-Clause SH-3 sources; they keep that header and its copyright
  holders.

### SLJIT's licence

Stack-less Just-In-Time compiler. Copyright Zoltan Herczeg (hzmester@freemail.hu). All rights reserved.

Redistribution and use in source and binary forms, with or without modification, are permitted provided that the
following conditions are met:

1. Redistributions of source code must retain the above copyright notice, this list of conditions and the following
   disclaimer.
2. Redistributions in binary form must reproduce the above copyright notice, this list of conditions and the following
   disclaimer in the documentation and/or other materials provided with the distribution.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDER(S) AND CONTRIBUTORS ``AS IS'' AND ANY EXPRESS OR IMPLIED WARRANTIES,
INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER(S) OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

## Used to check the release, not part of it

- **RecompLauncher's schema** for `recomplauncher.json` (https://github.com/elripalda/RecompLauncher,
  `docs/recomplauncher.schema.json`), GPL-3.0 like the rest of that repository. Not stored here: the build fetches it
  at the commit and SHA-256 `packaging/schema.pin` names, into the build folder, and the self-test checks the
  release's manifest against it. Nothing of it is in the program or the release.

The menus' pictures (the logo, the Rose sisters, the roses, the frames and the sky) are not in the program: it cuts
them at run time from the player's own ROM set (`docs/notes/findings.md`, "The menu's art") and keeps them only in
the player's data folder.
