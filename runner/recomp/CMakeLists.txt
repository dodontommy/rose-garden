# The recompiler (README.md): SH-3 blocks turned into machine code in memory, from the player's own ROM set, as the
# game runs. Nothing made from a ROM is stored. SLJIT makes the machine code for x86-64 and arm64.
enable_language(C)
include(FetchContent)

# SLJIT (BSD-2-Clause), fetched at a pinned commit and built from source as a static library.
FetchContent_Declare(sljit
  URL https://codeload.github.com/zherczeg/sljit/tar.gz/b1729af059a71966d9a40a2d145276ef27919d8c
  URL_HASH SHA256=dca93e8215fd97d839bf71299e9ddc758b5ae23ab1b51403656dd50e36120936
  DOWNLOAD_NAME sljit-b1729af0.tar.gz
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  # Only the sources are wanted, not SLJIT's own CMake project (its tests and examples): a folder with no
  # CMakeLists.txt in it.
  SOURCE_SUBDIR sljit_src
)
FetchContent_MakeAvailable(sljit)

add_library(ibara-sljit STATIC ${sljit_SOURCE_DIR}/sljit_src/sljitLir.c)
target_include_directories(ibara-sljit PUBLIC ${sljit_SOURCE_DIR}/sljit_src ${CMAKE_CURRENT_SOURCE_DIR}/sljit_config)
# sljit_config/sljitConfigPre.h: no executable allocator of SLJIT's own (exec_memory.h hands it the memory), no
# debug checks or verbose output in the build players get.
target_compile_definitions(ibara-sljit PUBLIC SLJIT_CONFIG_AUTO=1 SLJIT_HAVE_CONFIG_PRE=1)

add_library(ibara-recomp STATIC
  drc_ops.cpp
  exec_memory.cpp
  stepper.cpp
  cache_layout.cpp
  translator.cpp
  engine.cpp
  machine_engine.cpp
)
target_include_directories(ibara-recomp PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ibara-recomp PUBLIC ibara-machine ibara-sljit)
if(MSVC)
  target_compile_options(ibara-recomp PRIVATE /W4 /utf-8 /fp:precise)
endif()

# ibara-recomp-check: plays a scenario on the interpreter and proves every block reached against it (README.md).
add_executable(ibara-recomp-check check_main.cpp play_machine.cpp probe_bus.cpp block_check.cpp profiler.cpp
                                  written_over.cpp every_form.cpp)
target_link_libraries(ibara-recomp-check PRIVATE ibara-recomp)
if(MSVC)
  target_compile_options(ibara-recomp-check PRIVATE /W4 /utf-8 /fp:precise)
  # --profile names functions from the debug symbols: a PDB beside the program, the code as optimised as without.
  # The machine's own functions (blitter, sound, bus) are named only when ibara-machine is compiled with /Z7 too
  # (runner/CMakeLists.txt, for a measurement); otherwise their time shows as "other".
  target_compile_options(ibara-recomp-check PRIVATE /Z7)
  target_compile_options(ibara-recomp PRIVATE /Z7)
  target_compile_options(ibara-sljit PRIVATE /Z7)
  target_link_options(ibara-recomp-check PRIVATE /DEBUG /OPT:REF /OPT:ICF)
endif()
if(WIN32)
  target_link_libraries(ibara-recomp-check PRIVATE dbghelp winmm)
endif()
