# The machine: the CV1000 board as the runner models it. The headless runner and the program the player runs
# (app/, RoseGarden.exe) both link this one library, so they compute the same thing; both link the recompiler too
# (recomp/, ibara-recomp), which runs the machine's CPU when asked (recomp/machine_engine.h).
add_library(ibara-machine STATIC
  machine.cpp
  machine_state.cpp
  run_ahead.cpp
  state.cpp
  game.cpp
  roms.cpp
  power_on_clock.cpp
  trace.cpp
  crc32.cpp
  cv1k_bus.cpp
  sh3.cpp
  sh7709s_onchip.cpp
  sh7709s_cache.cpp
  sh_drc_code.cpp
  rtc9701.cpp
  cv1k_blitter.cpp
  nand_flash.cpp
  png.cpp
  ymz770.cpp
  mpeg_audio.cpp
  wav.cpp
)
target_include_directories(ibara-machine PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
if(MSVC)
  # /fp:precise (MSVC's default, made explicit): the sound decoder (mpeg_audio.cpp) must do its double arithmetic
  # in source order, without contraction into fused multiply-adds, to give MAME's samples.
  target_compile_options(ibara-machine PRIVATE /W4 /utf-8 /fp:precise)
else()
  # GCC and Clang: the same, said their way (no contraction into fused multiply-adds, which GCC allows by default).
  target_compile_options(ibara-machine PRIVATE -Wall -Wextra -ffp-contract=off)
endif()
# The blitter's fast path (cv1k_blit_simd.h: SSE2 on x86-64, NEON on arm64, each proven by `ibara-blit prove`); OFF
# draws with the plain loop alone, everywhere.
option(IBARA_BLIT_SIMD "Draw with the blitter's SSE2 or NEON fast path" ON)
if(NOT IBARA_BLIT_SIMD)
  target_compile_definitions(ibara-machine PUBLIC IBARA_BLIT_NO_SIMD=1)
endif()

# ibara-headless: runs the game without a window and writes a trace (docs/spec/trace-format.md).
add_executable(ibara-headless main.cpp)
target_link_libraries(ibara-headless PRIVATE ibara-machine)
if(MSVC)
  target_compile_options(ibara-headless PRIVATE /W4 /utf-8 /fp:precise)
else()
  target_compile_options(ibara-headless PRIVATE -Wall -Wextra -ffp-contract=off)
endif()

add_subdirectory(recomp)  # the recompiler and its proof (recomp/README.md)
# ibara-headless --engine recomp runs the machine's CPU on the recompiler (recomp/machine_engine.h).
target_link_libraries(ibara-headless PRIVATE ibara-recomp)

# ibara-blit: the blitter's developer tool (blit_tool.cpp): proves the fast draw path against the plain one, and
# measures where the blitter's time goes in a scenario.
add_executable(ibara-blit blit_tool.cpp)
target_link_libraries(ibara-blit PRIVATE ibara-machine ibara-recomp)
if(MSVC)
  target_compile_options(ibara-blit PRIVATE /W4 /utf-8 /fp:precise)
else()
  target_compile_options(ibara-blit PRIVATE -Wall -Wextra -ffp-contract=off)
endif()

add_subdirectory(whole_game)  # the whole games' bot (whole_game/README.md)
