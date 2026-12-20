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

# miniz 3.1.2 (MIT), vendored: reads the zipped ROM set, writes the PNGs (screenshots, replays' pictures, the
# self-test's) and compresses save states.
add_library(rg-miniz STATIC third_party/miniz/miniz.c)
target_include_directories(rg-miniz PUBLIC third_party/miniz)
target_compile_definitions(rg-miniz PUBLIC MINIZ_NO_ARCHIVE_WRITING_APIS)

add_executable(RoseGarden WIN32
  src/main.cpp
  src/app.cpp
  src/app_launcher.cpp
  src/app_records.cpp
  src/app_selftest.cpp
  src/art.cpp
  src/audio.cpp
  src/controls.cpp
  src/cpu_time.cpp
  src/data_dir.cpp
  src/draw.cpp
  src/game_type.cpp
  src/games.cpp
  src/hud.cpp
  src/input.cpp
  src/replay.cpp
  src/romset.cpp
  src/screen.cpp
  src/screens.cpp
  src/settings.cpp
  src/side_art.cpp
  src/states.cpp
  src/strings.cpp
  src/text.cpp
  src/ui.cpp
  src/update.cpp
)
target_include_directories(RoseGarden PRIVATE src third_party/stb)
target_link_libraries(RoseGarden PRIVATE ibara-machine SDL3::SDL3-static rg-miniz)
# The program's version: the update check compares it with the newest release's tag, and About shows it.
set(ROSEGARDEN_VERSION "0.1.0")
target_compile_definitions(RoseGarden PRIVATE ROSEGARDEN_VERSION="${ROSEGARDEN_VERSION}")
if(WIN32)
  target_link_libraries(RoseGarden PRIVATE winhttp)  # the update check's one request (a Windows system library)
endif()
if(MSVC)
  target_compile_options(RoseGarden PRIVATE /W4 /utf-8)
endif()

# The fonts go beside the program, where it looks for them (assets/fonts), the language files (lang: every string
# the program shows, one file a language) and the licence texts its About page shows (assets/legal: THIRD_PARTY.md
# and LICENSE from the top of the repository).
add_custom_command(TARGET RoseGarden POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/assets $<TARGET_FILE_DIR:RoseGarden>/assets
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/lang $<TARGET_FILE_DIR:RoseGarden>/lang
  COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:RoseGarden>/assets/legal
  COMMAND ${CMAKE_COMMAND} -E copy ${PROJECT_SOURCE_DIR}/THIRD_PARTY.md ${PROJECT_SOURCE_DIR}/LICENSE
          $<TARGET_FILE_DIR:RoseGarden>/assets/legal/
  VERBATIM
)
