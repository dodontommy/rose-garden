# ibara-headless: runs the game without a window and writes a trace (docs/spec/trace-format.md).
add_executable(ibara-headless
  main.cpp
  machine.cpp
  roms.cpp
  trace.cpp
  crc32.cpp
  cv1k_bus.cpp
  sh3.cpp
  sh7709s_onchip.cpp
  rtc9701.cpp
  cv1k_blitter.cpp
  nand_flash.cpp
  png.cpp
  ymz770.cpp
  mpeg_audio.cpp
  wav.cpp
)
if(MSVC)
  # /fp:precise (MSVC's default, made explicit): the sound decoder (mpeg_audio.cpp) must do its double arithmetic
  # in source order, without contraction into fused multiply-adds, to give MAME's samples.
  target_compile_options(ibara-headless PRIVATE /W4 /utf-8 /fp:precise)
endif()
