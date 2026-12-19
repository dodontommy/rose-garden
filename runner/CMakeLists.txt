# ibara-headless: runs the game without a window and writes a trace (docs/spec/trace-format.md).
add_executable(ibara-headless
  main.cpp
  machine.cpp
  roms.cpp
  trace.cpp
  crc32.cpp
)
if(MSVC)
  target_compile_options(ibara-headless PRIVATE /W4 /utf-8)
endif()
