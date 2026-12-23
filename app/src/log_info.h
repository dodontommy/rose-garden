// What the log says of the computer the program runs on (run_log.h): the program's own version and build, the system
// (and Wine or Proton under a Windows build), the processor and memory; and, once SDL has started, its version and
// video driver, the displays, the renderer and the graphics card, the sound driver and format.
#pragma once
#include <SDL3/SDL.h>

#include <string>
#include <vector>

namespace rg::runlog {

// The lines that begin each log: the version and build, the system, the processor and its threads, the memory.
std::vector<std::string> system_lines();

// SDL's version and video driver (after SDL_Init).
void log_sdl();
// Each display: its name, size, refresh rate and scale.
void log_displays();
// The renderer and its name, and the graphics card where the system tells it.
void log_renderer(SDL_Renderer *r);
// The sound: SDL's audio driver and the device's format (never the device's name, which a player may have given it).
void log_audio(SDL_AudioDeviceID device);

}  // namespace rg::runlog
