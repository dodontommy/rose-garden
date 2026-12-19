cmake_minimum_required(VERSION 3.25)
project(ibara LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
# The player's unpacked ROM set, for build steps that read it (the translator). Never copied into the repository.
set(IBARA_ROM_DIR "" CACHE PATH "unpacked ibara ROM set")
add_subdirectory(runner)
# The program the player runs (RoseGarden.exe), once it exists.
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/app/CMakeLists.txt)
  add_subdirectory(app)
endif()
