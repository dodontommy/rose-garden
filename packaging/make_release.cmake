# Builds the release zip from a release build (docs/spec/launcher.md, "The release"):
#
#   cmake -DBUILD_DIR=build/release [-DOUT_DIR=DIR] [-DRUNTIME_DIR=DIR] [-DSDL_LICENSE=FILE] [-DRL_ACH_DIR=DIR]
#         -P packaging/make_release.cmake
#
# With -DSYSTEM=linux it makes OUT_DIR/stage alone, the Linux release's folder (no zip): the program RoseGarden in
# place of RoseGarden.exe and the Microsoft runtime, packaging/linux/README.txt as README.txt, the rest the same;
# packaging/linux/package.py packs that one folder as the tarball and the AppImage (packaging/linux/build.py --package).
#
# Writes OUT_DIR/RoseGarden-<version>-windows-x64.zip and its .sha256 (OUT_DIR: BUILD_DIR/package). The zip holds, at
# its top, what a player needs and nothing else:
#
#   RoseGarden.exe            the program (from BUILD_DIR)
#   recomplauncher.json       RecompLauncher's manifest, beside the program (the repository's own)
#   README.txt                for players (packaging/README.txt)
#   assets/                   the fonts, the licence texts the program's About page shows (assets/legal) and each
#                             game's achievement list (assets/achievements, from packaging/achievements)
#   lang/                     the program's words, one file a language
#   licences/                 every licence of what the program is built from
#   msvcp140*.dll ...         the Microsoft Visual C++ runtime the program is linked against (RUNTIME_DIR: the
#                             Microsoft.VC*.CRT folder; found under VCToolsRedistDir, as a Developer prompt sets it)
#
# No headless runner, no tools, no game data. The version is app/VERSION's, the one the program itself reports and
# the update check compares. Run by the build (app/CMakeLists.txt, target rosegarden-zip) and by the release workflow.
cmake_minimum_required(VERSION 3.25)

get_filename_component(ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
if(NOT BUILD_DIR)
  message(FATAL_ERROR "give the release build's folder: -DBUILD_DIR=build/release")
endif()
get_filename_component(BUILD_DIR "${BUILD_DIR}" ABSOLUTE)
if(NOT OUT_DIR)
  set(OUT_DIR "${BUILD_DIR}/package")
endif()
get_filename_component(OUT_DIR "${OUT_DIR}" ABSOLUTE)
if(NOT SYSTEM)
  set(SYSTEM windows)
endif()
if(SYSTEM STREQUAL "windows")
  set(PROGRAM RoseGarden.exe)
  set(README_IN "${CMAKE_CURRENT_LIST_DIR}/README.txt")
  set(README_NEWLINES CRLF)
elseif(SYSTEM STREQUAL "linux")
  set(PROGRAM RoseGarden)
  set(README_IN "${CMAKE_CURRENT_LIST_DIR}/linux/README.txt")
  set(README_NEWLINES UNIX)
else()
  message(FATAL_ERROR "SYSTEM is windows or linux, not `${SYSTEM}`")
endif()
if(NOT EXISTS "${BUILD_DIR}/${PROGRAM}")
  message(FATAL_ERROR "${BUILD_DIR}/${PROGRAM} is not there: build the release first")
endif()

file(STRINGS "${ROOT}/app/VERSION" VERSION LIMIT_COUNT 1)
string(STRIP "${VERSION}" VERSION)
if(NOT VERSION MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+")
  message(FATAL_ERROR "app/VERSION holds `${VERSION}`, not a version")
endif()
set(NAME "RoseGarden-${VERSION}-windows-x64.zip")

# The Visual C++ runtime the program needs beside it (a fresh Windows has none). Linux needs none: the program links
# its C++ runtime in and needs glibc alone.
set(RUNTIME_DLLS "")
if(SYSTEM STREQUAL "windows" AND NOT RUNTIME_DIR AND DEFINED ENV{VCToolsRedistDir})
  file(GLOB _crt LIST_DIRECTORIES true "$ENV{VCToolsRedistDir}/x64/Microsoft.VC*.CRT")
  list(SORT _crt)
  list(REVERSE _crt)
  list(GET _crt 0 RUNTIME_DIR)
endif()
if(SYSTEM STREQUAL "windows")
  if(NOT RUNTIME_DIR OR NOT EXISTS "${RUNTIME_DIR}/vcruntime140.dll")
    message(FATAL_ERROR "the Visual C++ runtime was not found (`${RUNTIME_DIR}`): run from a Developer prompt "
                        "(vcvars64), or give its Microsoft.VC*.CRT folder as -DRUNTIME_DIR")
  endif()
  # The C++ runtime proper (not vccorlib, which is for C++/CX): the self-test checks every DLL the program imports is
  # Windows' own or one of these.
  file(GLOB RUNTIME_DLLS "${RUNTIME_DIR}/msvcp140*.dll" "${RUNTIME_DIR}/vcruntime140*.dll"
       "${RUNTIME_DIR}/concrt140.dll")
endif()

if(NOT SDL_LICENSE)
  set(SDL_LICENSE "${BUILD_DIR}/_deps/sdl3-src/LICENSE.txt")
endif()
if(NOT EXISTS "${SDL_LICENSE}")
  message(FATAL_ERROR "SDL's licence is not at ${SDL_LICENSE}: give it as -DSDL_LICENSE")
endif()
# Recomp Achievements' source as the build fetched it: its licence and those of the two parts it bundles.
if(NOT RL_ACH_DIR)
  set(RL_ACH_DIR "${BUILD_DIR}/_deps/rl_achievements-src")
endif()
foreach(_f LICENSE sdk/third_party/rcheevos/LICENSE sdk/third_party/cjson/LICENSE)
  if(NOT EXISTS "${RL_ACH_DIR}/${_f}")
    message(FATAL_ERROR "Recomp Achievements' ${_f} is not in ${RL_ACH_DIR}: give its source as -DRL_ACH_DIR")
  endif()
endforeach()

# The folder as it goes into the zip, made afresh.
set(STAGE "${OUT_DIR}/stage")
file(REMOVE_RECURSE "${STAGE}")
file(MAKE_DIRECTORY "${STAGE}/assets/legal" "${STAGE}/lang" "${STAGE}/licences")

file(COPY "${BUILD_DIR}/${PROGRAM}" DESTINATION "${STAGE}")
file(COPY "${ROOT}/recomplauncher.json" DESTINATION "${STAGE}")
configure_file("${README_IN}" "${STAGE}/README.txt" @ONLY NEWLINE_STYLE ${README_NEWLINES})
file(COPY "${ROOT}/app/assets/" DESTINATION "${STAGE}/assets")
file(COPY "${ROOT}/THIRD_PARTY.md" "${ROOT}/LICENSE" DESTINATION "${STAGE}/assets/legal")
file(COPY "${ROOT}/packaging/achievements/" DESTINATION "${STAGE}/assets/achievements")
file(GLOB LANGS "${ROOT}/app/lang/*.toml")
file(COPY ${LANGS} DESTINATION "${STAGE}/lang")
if(RUNTIME_DLLS)
  file(COPY ${RUNTIME_DLLS} DESTINATION "${STAGE}")
endif()

# licences/: each licence as its own file.
configure_file("${ROOT}/LICENSE" "${STAGE}/licences/RoseGarden.txt" COPYONLY)
configure_file("${ROOT}/THIRD_PARTY.md" "${STAGE}/licences/THIRD_PARTY.md" COPYONLY)
configure_file("${SDL_LICENSE}" "${STAGE}/licences/SDL3.txt" COPYONLY)
configure_file("${ROOT}/app/third_party/miniz/LICENSE" "${STAGE}/licences/miniz.txt" COPYONLY)
configure_file("${ROOT}/app/assets/fonts/OFL.txt" "${STAGE}/licences/Noto-fonts-OFL.txt" COPYONLY)
configure_file("${RL_ACH_DIR}/LICENSE" "${STAGE}/licences/RecompAchievements.txt" COPYONLY)
configure_file("${RL_ACH_DIR}/sdk/third_party/rcheevos/LICENSE" "${STAGE}/licences/rcheevos.txt" COPYONLY)
configure_file("${RL_ACH_DIR}/sdk/third_party/cjson/LICENSE" "${STAGE}/licences/cJSON.txt" COPYONLY)
# stb_truetype keeps its licence at the end of the header.
file(READ "${ROOT}/app/third_party/stb/stb_truetype.h" _stb)
string(FIND "${_stb}" "This software is available under 2 licenses" _from)
string(FIND "${_stb}" "*/" _to REVERSE)
if(_from LESS 0 OR _to LESS _from)
  message(FATAL_ERROR "the licence at the end of stb_truetype.h was not found")
endif()
math(EXPR _len "${_to} - ${_from}")
string(SUBSTRING "${_stb}" ${_from} ${_len} _stb)
file(WRITE "${STAGE}/licences/stb_truetype.txt"
     "stb_truetype.h (https://github.com/nothings/stb) by Sean Barrett, as its end says:\n\n${_stb}")
# The machine's files adapted from MAME: their copyright holders, as each file's header names them, and the
# BSD-3-Clause licence they are under.
file(GLOB _runner "${ROOT}/runner/*.cpp" "${ROOT}/runner/*.h")
list(SORT _runner)
set(_mame "")
foreach(_f IN LISTS _runner)
  file(STRINGS "${_f}" _head LIMIT_COUNT 2)
  list(LENGTH _head _n)
  if(_n LESS 2)
    continue()
  endif()
  list(GET _head 0 _lic)
  list(GET _head 1 _who)
  if(_lic MATCHES "license:BSD-3-Clause" AND _who MATCHES "copyright-holders:(.*)")
    string(STRIP "${CMAKE_MATCH_1}" _who)
    get_filename_component(_base "${_f}" NAME)
    string(APPEND _mame "  ${_base}: copyright ${_who}\n")
  endif()
endforeach()
if(_mame STREQUAL "")
  message(FATAL_ERROR "no file of runner/ names its MAME copyright holders")
endif()
file(WRITE "${STAGE}/licences/MAME.txt"
"Rose Garden's machine (the arcade board the games run on) is adapted from source files of MAME 0.289
(https://github.com/mamedev/mame) that are under the BSD-3-Clause licence. MAME as a whole is under the GPL;
only its BSD-3-Clause files are used. The files, and the copyright holders each names:

${_mame}
BSD 3-Clause License

Copyright (c) the copyright holders named above
All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:

1. Redistributions of source code must retain the above copyright notice, this
   list of conditions and the following disclaimer.

2. Redistributions in binary form must reproduce the above copyright notice,
   this list of conditions and the following disclaimer in the documentation
   and/or other materials provided with the distribution.

3. Neither the name of the copyright holder nor the names of its
   contributors may be used to endorse or promote products derived from
   this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS \"AS IS\"
AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE
FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
")

if(SYSTEM STREQUAL "linux")
  message(STATUS "${STAGE}: the Linux release's folder (packaging/linux/package.py packs it)")
  return()
endif()

# The zip: the stage's top-level entries, stored with paths from the stage (so the manifest is at the top).
file(GLOB _top RELATIVE "${STAGE}" "${STAGE}/*")
list(SORT _top)
file(REMOVE "${OUT_DIR}/${NAME}" "${OUT_DIR}/${NAME}.sha256")
execute_process(COMMAND "${CMAKE_COMMAND}" -E tar cf "${OUT_DIR}/${NAME}" --format=zip -- ${_top}
                WORKING_DIRECTORY "${STAGE}" RESULT_VARIABLE _rc)
if(NOT _rc EQUAL 0)
  message(FATAL_ERROR "the zip could not be made (${_rc})")
endif()
file(SHA256 "${OUT_DIR}/${NAME}" _sha)
# One line, `<sum>  <name>`, ended by a line feed alone: `sha256sum -c` on Linux and macOS reads a carriage return as
# part of the file's name (file(WRITE) writes in text mode, which on Windows turns "\n" into CR LF).
string(TOLOWER "${_sha}" _sha)
file(CONFIGURE OUTPUT "${OUT_DIR}/${NAME}.sha256" CONTENT "${_sha}  ${NAME}\n" @ONLY NEWLINE_STYLE UNIX)
message(STATUS "${OUT_DIR}/${NAME}")
message(STATUS "sha256 ${_sha}")
