# RoseGarden.exe: the program the player runs (docs/spec/app.md). It links the machine the headless runner checks
# (runner/, target ibara-machine) and adds a window, sound, controls and files.
enable_language(C)
include(FetchContent)

# SDL3 (zlib licence), fetched at a pinned release and linked statically: window, drawing, input and sound.
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_Declare(SDL3
  URL https://github.com/libsdl-org/SDL/releases/download/release-3.4.22/SDL3-3.4.22.tar.gz
  URL_HASH SHA256=60311d7eb782ba4db8dcf29c01c25e04071973a464a31dd96016dcdbe3ec9427
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(SDL3)

# Recomp Achievements (github.com/elripalda/RecompAchievements; its own licence, free for any game, with rcheevos and
# cJSON under MIT), fetched at a pinned commit and built from source as a static library: the program's achievements
# and leaderboards, reported to RecompLauncher over its local pipe. Started outside the launcher it does nothing.
FetchContent_Declare(rl_achievements
  URL https://codeload.github.com/elripalda/RecompAchievements/tar.gz/3b95f14d195a56e24cc12608d52b408398bd561a
  URL_HASH SHA256=e0dc19f28b471d52bf45140b4b4bd7db144ed2dcc105351ece4d66e5cb181f4c
  DOWNLOAD_NAME RecompAchievements-3b95f14d.tar.gz
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  SOURCE_SUBDIR sdk
)
FetchContent_MakeAvailable(rl_achievements)
if(APPLE)
  # Its socket writes pass MSG_NOSIGNAL, which older macOS SDKs do not define. Where it is missing it is 0 here: the
  # program ignores SIGPIPE on macOS (main.cpp), so a write to a closed socket fails as on Linux instead.
  include(CheckSymbolExists)
  check_symbol_exists(MSG_NOSIGNAL "sys/socket.h" RG_HAVE_MSG_NOSIGNAL)
  if(NOT RG_HAVE_MSG_NOSIGNAL)
    target_compile_definitions(rl_achievements PRIVATE MSG_NOSIGNAL=0)
  endif()
endif()

# miniz 3.1.2 (MIT), vendored: reads the zipped ROM set, writes the PNGs (screenshots, replays' pictures, the
# self-test's) and compresses save states.
add_library(rg-miniz STATIC third_party/miniz/miniz.c)
target_include_directories(rg-miniz PUBLIC third_party/miniz)
target_compile_definitions(rg-miniz PUBLIC MINIZ_NO_ARCHIVE_WRITING_APIS)

# Every source in src/, found when the build is configured and again whenever a file there comes or goes: a file
# added needs no line here. Sorted, so the build is the same whatever order the system lists them in.
file(GLOB rg_sources CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp)
list(SORT rg_sources)
# Each of these is one system's (below).
list(FILTER rg_sources EXCLUDE REGEX "/clip_(win|apple|webm)\\.cpp$")
# WIN32: a Windows program with no console. MACOSX_BUNDLE: on a Mac the program is RoseGarden.app (below).
add_executable(RoseGarden WIN32 MACOSX_BUNDLE ${rg_sources})
if(MSVC)
  target_include_directories(RoseGarden PRIVATE src third_party/stb)
else()
  # The program's headers for #include "...", not <...>: its strings.h must not stand in for the system's <strings.h>,
  # which the C library's <string.h> includes.
  target_include_directories(RoseGarden PRIVATE third_party/stb)
  target_compile_options(RoseGarden PRIVATE -iquote ${CMAKE_CURRENT_SOURCE_DIR}/src)
endif()
# ibara-recomp: the recompiler, which runs the board's CPU where the system gives it executable memory
# (runner/recomp/machine_engine.h).
target_link_libraries(RoseGarden PRIVATE ibara-machine ibara-recomp SDL3::SDL3-static rg-miniz rl_achievements)
# The program's version, from its one place, app/VERSION: the update check compares it with the newest release's tag,
# About shows it, and the release zip is named by it (packaging/make_release.cmake reads the same file).
file(STRINGS ${CMAKE_CURRENT_SOURCE_DIR}/VERSION ROSEGARDEN_VERSION LIMIT_COUNT 1)
string(STRIP "${ROSEGARDEN_VERSION}" ROSEGARDEN_VERSION)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/VERSION)
target_compile_definitions(RoseGarden PRIVATE ROSEGARDEN_VERSION="${ROSEGARDEN_VERSION}")
# Clips (app/src/clip.h; docs/notes/findings.md, "Clips"): the system's own H.264 and AAC encoders where it has them,
# written into the program's own MP4. On Windows Media Foundation's, loaded at run time (an N edition of Windows has
# none until the Media Feature Pack is added, and the program must start there all the same): only its GUIDs are
# linked (mfuuid, a static library) and COM (ole32). On a Mac VideoToolbox's and AudioToolbox's, and AVFoundation
# reads a clip back for the self-test: all of them the system's frameworks.
if(WIN32)
  target_sources(RoseGarden PRIVATE src/clip_win.cpp)
  target_link_libraries(RoseGarden PRIVATE mfuuid ole32)
elseif(APPLE)
  # The reader is Objective-C++, compiled as C++ by Apple Clang told so (the tree's languages are set at its top).
  set_source_files_properties(src/clip_apple_read.mm PROPERTIES LANGUAGE CXX COMPILE_OPTIONS "-xobjective-c++")
  target_sources(RoseGarden PRIVATE src/clip_apple.cpp src/clip_apple_read.mm)
  target_link_libraries(RoseGarden PRIVATE "-framework VideoToolbox" "-framework AudioToolbox" "-framework CoreMedia"
                        "-framework CoreVideo" "-framework AVFoundation" "-framework Foundation")
endif()
# Where the system has no encoder of its own (Linux), the free one: libvpx's VP8 and libopus, in a WebM file the program
# writes (clip_webm.cpp). Both BSD-3-Clause with royalty-free patent grants, fetched at pinned releases and built from
# source, linked statically. A Mac build for one processor has it too, beside VideoToolbox, so the self-test checks it
# there as well (a build for both processors would need libvpx built twice; it does without).
list(LENGTH CMAKE_OSX_ARCHITECTURES rg_osx_archs)
if(UNIX AND (NOT APPLE OR rg_osx_archs LESS 2))
  include(${CMAKE_CURRENT_SOURCE_DIR}/clip_free.cmake)
  target_sources(RoseGarden PRIVATE src/clip_webm.cpp)
  target_link_libraries(RoseGarden PRIVATE rg-vpx opus)
  target_compile_definitions(RoseGarden PRIVATE RG_CLIP_WEBM=1)
endif()
if(WIN32)
  target_link_libraries(RoseGarden PRIVATE winhttp)  # the update check's one request (a Windows system library)
  target_link_libraries(RoseGarden PRIVATE dwmapi)  # the compositor's refresh clock (pacing.cpp)
  target_link_libraries(RoseGarden PRIVATE advapi32)  # the self-test's read-only folder (release_check.cpp)
  target_link_libraries(RoseGarden PRIVATE bcrypt)  # the self-test's SHA-256 of the release zip (release_check.cpp)
endif()
# The calls to SDL's renderer counted where they are made (src/render_count.h, the light-frame task): that header
# before every C++ source of the program, so no call goes uncounted.
set(RG_RENDER_COUNT ${CMAKE_CURRENT_SOURCE_DIR}/src/render_count.h)
if(MSVC)
  target_compile_options(RoseGarden PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:/FI${RG_RENDER_COUNT}>")
else()
  target_compile_options(RoseGarden PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:SHELL:-include ${RG_RENDER_COUNT}>")
endif()
if(MSVC)
  target_compile_options(RoseGarden PRIVATE /W4 /utf-8)
else()
  # GCC and Clang read the sources as UTF-8 already.
  target_compile_options(RoseGarden PRIVATE -Wall -Wextra -Wno-missing-field-initializers)
endif()
if(UNIX AND NOT APPLE)
  # The C++ runtime inside the program, as on Windows (the release has its own beside it): it then needs only what
  # every Linux has, glibc (packaging/linux/build.py builds against Ubuntu 22.04's). SDL loads its back ends (X11,
  # Wayland, PipeWire, PulseAudio, ALSA...) itself at run time; the update check loads libcurl (update.cpp).
  target_link_options(RoseGarden PRIVATE -static-libstdc++ -static-libgcc)
  target_link_libraries(RoseGarden PRIVATE ${CMAKE_DL_LIBS})
endif()
# bullet-survey: a research tool, not shipped (tools/bullet_survey.cpp): the enemy bullets the game's memory holds against
# the draws taken for them over a long stretch of play, with the program's own module (src/bullets.*).
add_executable(bullet-survey tools/bullet_survey.cpp src/bullets.cpp src/bullets_tally.cpp)
target_link_libraries(bullet-survey PRIVATE ibara-machine ibara-recomp)
if(MSVC)
  target_include_directories(bullet-survey PRIVATE src)
  target_compile_options(bullet-survey PRIVATE /W4 /utf-8)
else()
  # As for RoseGarden: src/strings.h must not stand in for the system's <strings.h>.
  target_compile_options(bullet-survey PRIVATE -iquote ${CMAKE_CURRENT_SOURCE_DIR}/src -Wall -Wextra)
endif()
# Where the program's own files go: beside it; in a Mac app, in its Contents/Resources (where SDL_GetBasePath points).
set(RG_FILES_DIR $<TARGET_FILE_DIR:RoseGarden>)
if(APPLE)
  # RoseGarden.app (Apple's Bundle Programming Guide): Contents/MacOS/RoseGarden, Contents/Info.plist
  # (packaging/macos/Info.plist.in, the version from app/VERSION) and in Contents/Resources the icon, the assets and
  # lang. macOS 13 or newer, Apple Clang; arm64 and x86_64 when CMAKE_OSX_ARCHITECTURES names both (packaging/README.md).
  # SDL draws with Metal through its renderer and plays through CoreAudio; its CMake target brings the frameworks.
  # The update check loads libcurl, macOS's own, at run time (update.cpp); nothing else is linked but the system's.
  set(RG_FILES_DIR $<TARGET_BUNDLE_CONTENT_DIR:RoseGarden>/Resources)
  # main.cpp sets the program's own preferences (no windows restored after a start that ended badly).
  target_link_libraries(RoseGarden PRIVATE "-framework CoreFoundation")
  configure_file(${PROJECT_SOURCE_DIR}/packaging/macos/Info.plist.in ${CMAKE_CURRENT_BINARY_DIR}/Info.plist @ONLY)
  set_target_properties(RoseGarden PROPERTIES MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_BINARY_DIR}/Info.plist)
  # The icon: the program's own rose (packaging/linux/package.py draws it for the AppImage), as an .icns.
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  set(RG_ICNS ${CMAKE_CURRENT_BINARY_DIR}/RoseGarden.icns)
  add_custom_command(OUTPUT ${RG_ICNS}
    COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/packaging/macos/icon.py ${RG_ICNS}
    DEPENDS ${PROJECT_SOURCE_DIR}/packaging/macos/icon.py ${PROJECT_SOURCE_DIR}/packaging/linux/package.py
    VERBATIM
  )
  target_sources(RoseGarden PRIVATE ${RG_ICNS})
  set_source_files_properties(${RG_ICNS} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
  if(NOT CMAKE_OSX_DEPLOYMENT_TARGET OR CMAKE_OSX_DEPLOYMENT_TARGET VERSION_GREATER 13.0)
    message(WARNING "CMAKE_OSX_DEPLOYMENT_TARGET is `${CMAKE_OSX_DEPLOYMENT_TARGET}`: the release is for macOS 13.0 "
                    "and newer (Info.plist says so); configure with -DCMAKE_OSX_DEPLOYMENT_TARGET=13.0")
  endif()
endif()

# The fonts go beside the program, where it looks for them (assets/fonts), the language files (lang: every string
# the program shows, one file a language) and the licence texts its About page shows (assets/legal: THIRD_PARTY.md
# and LICENSE from the top of the repository).
add_custom_command(TARGET RoseGarden POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/assets ${RG_FILES_DIR}/assets
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/lang ${RG_FILES_DIR}/lang
  COMMAND ${CMAKE_COMMAND} -E make_directory ${RG_FILES_DIR}/assets/legal
  COMMAND ${CMAKE_COMMAND} -E copy ${PROJECT_SOURCE_DIR}/THIRD_PARTY.md ${PROJECT_SOURCE_DIR}/LICENSE
          ${RG_FILES_DIR}/assets/legal/
  VERBATIM
)
# Each game's achievement list (packaging/achievements: the document pasted into RecompLauncher's developer hub) goes
# beside the program too, in assets/achievements, where the Records page reads its titles.
add_custom_command(TARGET RoseGarden POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${PROJECT_SOURCE_DIR}/packaging/achievements
          ${RG_FILES_DIR}/assets/achievements
  VERBATIM
)

# The release (packaging/README.md). RecompLauncher's schema for recomplauncher.json, fetched once at its pinned
# commit (packaging/schema.pin) beside the program's package folder: the self-test's manifest-valid step reads it. It
# is not kept in the repository (RecompLauncher is under GPL-3.0). Offline, the build goes on and that step says so.
set(RG_PACKAGE_DIR ${CMAKE_BINARY_DIR}/package)
file(STRINGS ${PROJECT_SOURCE_DIR}/packaging/schema.pin RG_SCHEMA_PIN)
set(RG_SCHEMA_URL "")
set(RG_SCHEMA_SHA256 "")
foreach(line IN LISTS RG_SCHEMA_PIN)
  if(line MATCHES "^url = (.+)$")
    set(RG_SCHEMA_URL ${CMAKE_MATCH_1})
  elseif(line MATCHES "^sha256 = ([0-9a-f]+)$")
    set(RG_SCHEMA_SHA256 ${CMAKE_MATCH_1})
  endif()
endforeach()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/packaging/schema.pin)
set(RG_SCHEMA ${RG_PACKAGE_DIR}/recomplauncher.schema.json)
set(rg_schema_hash "")
if(EXISTS ${RG_SCHEMA})
  file(SHA256 ${RG_SCHEMA} rg_schema_hash)
endif()
if(NOT rg_schema_hash STREQUAL RG_SCHEMA_SHA256)
  file(DOWNLOAD ${RG_SCHEMA_URL} ${RG_SCHEMA} STATUS rg_schema_status TLS_VERIFY ON)
  set(rg_schema_hash "")
  if(EXISTS ${RG_SCHEMA})
    file(SHA256 ${RG_SCHEMA} rg_schema_hash)
  endif()
  if(NOT rg_schema_hash STREQUAL RG_SCHEMA_SHA256)
    message(WARNING "RecompLauncher's schema could not be fetched as pinned (${rg_schema_status}): "
                    "the self-test's manifest-valid step will fail")
    file(REMOVE ${RG_SCHEMA})
  endif()
endif()
string(REPLACE ";" "\n" rg_pin_text "${RG_SCHEMA_PIN}")
file(WRITE ${RG_PACKAGE_DIR}/recomplauncher.schema.source "${rg_pin_text}\n")
# The launcher's manifest beside the schema on every system (the Windows zip carries it too, but the self-test's group
# `launcher-settings` reads it here). configure_file runs CMake again whenever the manifest changes, so the copy is
# current with no release zip made as well (a Windows build without the Visual C++ runtime makes none).
configure_file(${PROJECT_SOURCE_DIR}/recomplauncher.json ${RG_PACKAGE_DIR}/recomplauncher.json COPYONLY)

# SLJIT's source, as runner/recomp fetched it: its licence goes into the release's licences/.
FetchContent_GetProperties(sljit SOURCE_DIR rg_sljit_src)
# The release zip, remade whenever the program or anything packed with it changes (target rosegarden-zip), with the
# Visual C++ runtime the program is linked against beside it.
set(RG_RUNTIME_DIR "")
if(MSVC AND DEFINED ENV{VCToolsRedistDir})
  file(GLOB rg_crt LIST_DIRECTORIES true "$ENV{VCToolsRedistDir}/x64/Microsoft.VC*.CRT")
  if(rg_crt)
    list(SORT rg_crt)
    list(REVERSE rg_crt)
    list(GET rg_crt 0 RG_RUNTIME_DIR)
  endif()
endif()
if(RG_RUNTIME_DIR)
  set(RG_ZIP ${RG_PACKAGE_DIR}/RoseGarden-${ROSEGARDEN_VERSION}-windows-x64.zip)
  file(GLOB_RECURSE rg_packed CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/assets/* ${CMAKE_CURRENT_SOURCE_DIR}/lang/*)
  file(GLOB rg_lists CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/packaging/achievements/*.json)
  add_custom_command(OUTPUT ${RG_ZIP}
    # What the program reads beside it, as the build put it there, current: the self-test compares the two.
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/assets $<TARGET_FILE_DIR:RoseGarden>/assets
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/lang $<TARGET_FILE_DIR:RoseGarden>/lang
    COMMAND ${CMAKE_COMMAND} -E copy ${PROJECT_SOURCE_DIR}/THIRD_PARTY.md ${PROJECT_SOURCE_DIR}/LICENSE
            $<TARGET_FILE_DIR:RoseGarden>/assets/legal/
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${PROJECT_SOURCE_DIR}/packaging/achievements
            $<TARGET_FILE_DIR:RoseGarden>/assets/achievements
    COMMAND ${CMAKE_COMMAND} -DBUILD_DIR=$<TARGET_FILE_DIR:RoseGarden> -DOUT_DIR=${RG_PACKAGE_DIR}
            -DRUNTIME_DIR=${RG_RUNTIME_DIR} -DSDL_LICENSE=${sdl3_SOURCE_DIR}/LICENSE.txt
            -DRL_ACH_DIR=${rl_achievements_SOURCE_DIR} -DSLJIT_LICENSE=${rg_sljit_src}/LICENSE
            -P ${PROJECT_SOURCE_DIR}/packaging/make_release.cmake
    DEPENDS RoseGarden ${rg_packed} ${rg_lists} ${CMAKE_CURRENT_SOURCE_DIR}/VERSION
            ${PROJECT_SOURCE_DIR}/recomplauncher.json
            ${PROJECT_SOURCE_DIR}/packaging/make_release.cmake ${PROJECT_SOURCE_DIR}/packaging/README.txt
            ${PROJECT_SOURCE_DIR}/LICENSE ${PROJECT_SOURCE_DIR}/THIRD_PARTY.md
    VERBATIM
  )
  add_custom_target(rosegarden-zip ALL DEPENDS ${RG_ZIP})
elseif(WIN32)
  message(WARNING "the Visual C++ runtime was not found (VCToolsRedistDir): no release zip is made")
elseif(APPLE)
  # The Mac release, remade whenever the app or anything packed with it changes: a zip for each architecture the
  # program holds (packaging/make_release.cmake -DSYSTEM=macos thins, signs ad hoc and packs with ditto), and the
  # launcher's manifest in the package folder, from which the self-test reads the command line the launcher gives
  # (selftest_select.cpp).
  file(GLOB_RECURSE rg_packed CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/assets/* ${CMAKE_CURRENT_SOURCE_DIR}/lang/*)
  file(GLOB rg_lists CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/packaging/achievements/*.json)
  set(RG_MAC_STAMP ${RG_PACKAGE_DIR}/macos.stamp)
  add_custom_command(OUTPUT ${RG_MAC_STAMP}
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/assets ${RG_FILES_DIR}/assets
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/lang ${RG_FILES_DIR}/lang
    COMMAND ${CMAKE_COMMAND} -E make_directory ${RG_FILES_DIR}/assets/legal
    COMMAND ${CMAKE_COMMAND} -E copy ${PROJECT_SOURCE_DIR}/THIRD_PARTY.md ${PROJECT_SOURCE_DIR}/LICENSE
            ${RG_FILES_DIR}/assets/legal/
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${PROJECT_SOURCE_DIR}/packaging/achievements
            ${RG_FILES_DIR}/assets/achievements
    COMMAND ${CMAKE_COMMAND} -E copy ${PROJECT_SOURCE_DIR}/recomplauncher.json ${RG_PACKAGE_DIR}/recomplauncher.json
    COMMAND ${CMAKE_COMMAND} -DSYSTEM=macos -DBUILD_DIR=$<TARGET_BUNDLE_DIR:RoseGarden>/.. -DOUT_DIR=${RG_PACKAGE_DIR}
            -DSDL_LICENSE=${sdl3_SOURCE_DIR}/LICENSE.txt -DRL_ACH_DIR=${rl_achievements_SOURCE_DIR}
            -DSLJIT_LICENSE=${rg_sljit_src}/LICENSE
            -P ${PROJECT_SOURCE_DIR}/packaging/make_release.cmake
    COMMAND ${CMAKE_COMMAND} -E touch ${RG_MAC_STAMP}
    DEPENDS RoseGarden ${rg_packed} ${rg_lists} ${CMAKE_CURRENT_SOURCE_DIR}/VERSION
            ${PROJECT_SOURCE_DIR}/recomplauncher.json
            ${PROJECT_SOURCE_DIR}/packaging/make_release.cmake ${PROJECT_SOURCE_DIR}/packaging/macos/README.txt
            ${PROJECT_SOURCE_DIR}/LICENSE ${PROJECT_SOURCE_DIR}/THIRD_PARTY.md
    VERBATIM
  )
  add_custom_target(rosegarden-zip ALL DEPENDS ${RG_MAC_STAMP})
else()
  # No release zip on this system (it is the Windows release). What the zip's rule keeps current is kept current here
  # by a rule of its own, remade whenever the program or any of those files changes (not only when the program is
  # linked): the files the program reads beside it, and the launcher's manifest in the package folder, from which the
  # self-test reads the command line the launcher would give (selftest_select.cpp).
  file(GLOB_RECURSE rg_packed CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/assets/* ${CMAKE_CURRENT_SOURCE_DIR}/lang/*)
  file(GLOB rg_lists CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/packaging/achievements/*.json)
  set(RG_FILES_STAMP ${RG_PACKAGE_DIR}/files.stamp)
  add_custom_command(OUTPUT ${RG_FILES_STAMP}
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/assets $<TARGET_FILE_DIR:RoseGarden>/assets
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/lang $<TARGET_FILE_DIR:RoseGarden>/lang
    COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:RoseGarden>/assets/legal
    COMMAND ${CMAKE_COMMAND} -E copy ${PROJECT_SOURCE_DIR}/THIRD_PARTY.md ${PROJECT_SOURCE_DIR}/LICENSE
            $<TARGET_FILE_DIR:RoseGarden>/assets/legal/
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${PROJECT_SOURCE_DIR}/packaging/achievements
            $<TARGET_FILE_DIR:RoseGarden>/assets/achievements
    COMMAND ${CMAKE_COMMAND} -E copy ${PROJECT_SOURCE_DIR}/recomplauncher.json ${RG_PACKAGE_DIR}/recomplauncher.json
    COMMAND ${CMAKE_COMMAND} -E touch ${RG_FILES_STAMP}
    DEPENDS RoseGarden ${rg_packed} ${rg_lists} ${PROJECT_SOURCE_DIR}/recomplauncher.json
            ${PROJECT_SOURCE_DIR}/LICENSE ${PROJECT_SOURCE_DIR}/THIRD_PARTY.md
    VERBATIM
  )
  add_custom_target(rosegarden-files ALL DEPENDS ${RG_FILES_STAMP})
endif()
